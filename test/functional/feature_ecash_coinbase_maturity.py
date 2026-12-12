#!/usr/bin/env python3
# Copyright (c) 2026 The Backbone developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""eCash's coinbase maturity on regtest: 4032 blocks for the coinbases of blocks from a height set by
-testecashcoinbasematurity, 100 for earlier ones, as on eCash's main network from block 987,840
(ecash-com/bitcoin PR #7, eCash 1.4.0). The coinbase's own height decides, not the spending height.

- A coinbase from just before the activation is spent at 100 confirmations (not at 99), after the activation.
- A coinbase from the activation height is refused at 100 and at 4031 confirmations, by the mempool and in a block
  (bad-txns-premature-spend-of-coinbase), and accepted at 4032. A node without the rule takes the block at 100: the
  rule only tightens (a soft fork).
- The wallet: immature balance (getbalances), listunspent and listtransactions follow the coinbase's maturity
  (4033 confirmations for the wallet, which counts one more, as with 100/101).
- A block disconnected under the mempool takes out a spend that is no longer mature, and keeps a spend of an
  earlier coinbase; a reorg back across the activation height and forward again reconnects the boundary spends.
- -testecashcoinbasematurity needs -testecash and a height of 1 or more.
"""
from decimal import Decimal
import re

from test_framework.blocktools import add_witness_commitment, create_block, create_coinbase
from test_framework.test_framework import BitcoinTestFramework
from test_framework.test_node import ErrorMatch
from test_framework.util import assert_equal, assert_raises_rpc_error
from test_framework.wallet import MiniWallet

ACTIVATION = 200
ECASH_COINBASE_MATURITY = 4032
COINBASE_MATURITY = 100
PREMATURE = "bad-txns-premature-spend-of-coinbase"
GBT_RULES = {"rules": ["segwit", "bip300301"]}


class EcashCoinbaseMaturityTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 3
        self.setup_clean_chain = True
        self.rpc_timeout *= 4
        self.ecash_args = ["-testecash", f"-testecashcoinbasematurity={ACTIVATION}", "-checkblockindex=0"]
        # Node 2 does not have the rule: it shows what the rule refuses that the old rules take.
        self.extra_args = [self.ecash_args, self.ecash_args, ["-testecash", "-checkblockindex=0"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def setup_network(self):
        self.setup_nodes()
        self.connect_nodes(0, 1)
        self.connect_nodes(0, 2)

    def sync_pair(self):
        self.sync_blocks(self.nodes[:2])

    def mine_to(self, height, address=None):
        node = self.nodes[0]
        while node.getblockcount() < height:
            self.generatetoaddress(node, min(1000, height - node.getblockcount()), address or self.mw.get_address(), sync_fun=self.sync_pair)
        assert_equal(node.getblockcount(), height)

    def coinbase_utxo(self, height):
        """The MiniWallet output of the coinbase at this height."""
        block = self.nodes[0].getblock(self.nodes[0].getblockhash(height), 2)
        coinbase = block["tx"][0]
        vout = next(o for o in coinbase["vout"] if o["scriptPubKey"]["hex"] == self.mw.get_output_script().hex())
        return {"txid": coinbase["txid"], "vout": vout["n"], "value": vout["value"], "height": height, "coinbase": True, "confirmations": 1}

    def spend(self, utxo):
        return self.mw.create_self_transfer(utxo_to_spend=utxo)

    def confirmations(self, height):
        return self.nodes[0].getblockcount() - height + 1

    def assert_mempool_refuses(self, tx, depth):
        node = self.nodes[0]
        res = node.testmempoolaccept([tx["hex"]])[0]
        assert_equal(res["allowed"], False)
        assert_equal(res["reject-reason"], PREMATURE)
        assert_raises_rpc_error(-26, f"{PREMATURE}, tried to spend coinbase at depth {depth}", node.sendrawtransaction, tx["hex"])

    def block_with(self, node, tx):
        tmpl = node.getblocktemplate(GBT_RULES)
        block = create_block(tmpl=tmpl, coinbase=create_coinbase(tmpl["height"]), txlist=[tx["tx"]])
        add_witness_commitment(block)
        block.solve()
        return block

    def coinbase_value(self, height):
        node = self.nodes[0]
        coinbase = node.getblock(node.getblockhash(height), 2)["tx"][0]
        return sum(Decimal(str(o["value"])) for o in coinbase["vout"])

    def check_wallet(self, mature, immature):
        """Node 0's wallet: these coinbases (txids) mature, those immature."""
        w = self.nodes[0]
        balances = w.getbalances()["mine"]
        assert_equal(balances["immature"], sum((self.wallet_coinbases[t] for t in immature), Decimal(0)))
        assert_equal(balances["trusted"], sum((self.wallet_coinbases[t] for t in mature), Decimal(0)))
        assert_equal(w.getbalance(), balances["trusted"])
        assert_equal(sorted(u["txid"] for u in w.listunspent()), sorted(mature))
        assert_equal(sorted(u["txid"] for u in w.listunspent(0, 9999999, [], True, {"include_immature_coinbase": True})), sorted(mature + immature))
        categories = {t["txid"]: t["category"] for t in w.listtransactions("*", 1000)}
        for t in mature:
            assert_equal(categories[t], "generate")
        for t in immature:
            assert_equal(categories[t], "immature")

    def run_test(self):
        node, peer, old_rules = self.nodes
        self.mw = MiniWallet(node)
        wallet_address = node.getnewaddress()

        self.log.info("Coinbases on both sides of the activation height")
        self.mine_to(ACTIVATION - 3)  # height ACTIVATION - 3: pre2, for MiniWallet
        self.mine_to(ACTIVATION - 2, wallet_address)  # wallet_pre
        self.mine_to(ACTIVATION)  # ACTIVATION - 1: pre, ACTIVATION: post, for MiniWallet
        self.mine_to(ACTIVATION + 1, wallet_address)  # wallet_post
        self.sync_blocks()
        pre2, pre, post = (self.coinbase_utxo(h) for h in (ACTIVATION - 3, ACTIVATION - 1, ACTIVATION))
        wallet_pre = node.getblock(node.getblockhash(ACTIVATION - 2))["tx"][0]
        wallet_post = node.getblock(node.getblockhash(ACTIVATION + 1))["tx"][0]
        self.wallet_coinbases = {wallet_pre: self.coinbase_value(ACTIVATION - 2), wallet_post: self.coinbase_value(ACTIVATION + 1)}
        assert all(v > 0 for v in self.wallet_coinbases.values())

        self.log.info("A coinbase from before the activation matures after 100 blocks")
        self.mine_to(ACTIVATION - 1 + COINBASE_MATURITY - 2)
        assert_equal(self.confirmations(pre["height"]), COINBASE_MATURITY - 1)
        pre_spend = self.spend(pre)
        self.assert_mempool_refuses(pre_spend, COINBASE_MATURITY - 1)
        self.mine_to(node.getblockcount() + 1)
        assert_equal(self.confirmations(pre["height"]), COINBASE_MATURITY)
        assert node.getblockcount() + 1 > ACTIVATION  # spent after the activation
        node.sendrawtransaction(pre_spend["hex"])
        block_hash = self.generatetoaddress(node, 1, self.mw.get_address(), sync_fun=self.no_op)[0]
        assert pre_spend["txid"] in node.getblock(block_hash)["tx"]
        self.sync_blocks()

        self.log.info("The wallet: the coinbase from before is mature at 101 confirmations, the one after is not")
        assert self.confirmations(ACTIVATION - 2) > COINBASE_MATURITY
        self.check_wallet(mature=[wallet_pre], immature=[wallet_post])

        self.log.info("A coinbase from the activation height is refused at 100 confirmations: mempool and block")
        self.mine_to(ACTIVATION + COINBASE_MATURITY - 1)
        assert_equal(self.confirmations(post["height"]), COINBASE_MATURITY)
        post_spend = self.spend(post)
        self.assert_mempool_refuses(post_spend, COINBASE_MATURITY)
        self.sync_blocks()
        self.disconnect_nodes(0, 2)
        block = self.block_with(node, post_spend)
        tip = node.getbestblockhash()
        assert_equal(node.submitblock(block.serialize().hex()), PREMATURE)
        assert_equal(node.getbestblockhash(), tip)
        # The old rules take it: the rule is a soft fork, and a node without it follows such a chain.
        assert_equal(old_rules.submitblock(block.serialize().hex()), None)
        assert_equal(old_rules.getbestblockhash(), block.hash_hex)
        self.check_wallet(mature=[wallet_pre], immature=[wallet_post])

        self.log.info("... and at 4031 confirmations")
        self.mine_to(ACTIVATION + ECASH_COINBASE_MATURITY - 2)
        assert_equal(self.confirmations(post["height"]), ECASH_COINBASE_MATURITY - 1)
        self.assert_mempool_refuses(post_spend, ECASH_COINBASE_MATURITY - 1)
        block = self.block_with(node, post_spend)
        assert_equal(node.submitblock(block.serialize().hex()), PREMATURE)
        assert_equal(node.getbestblockhash(), node.getblockhash(ACTIVATION + ECASH_COINBASE_MATURITY - 2))
        self.check_wallet(mature=[wallet_pre], immature=[wallet_post])

        self.log.info("... and accepted at 4032")
        self.mine_to(node.getblockcount() + 1)
        assert_equal(self.confirmations(post["height"]), ECASH_COINBASE_MATURITY)
        assert_equal(node.testmempoolaccept([post_spend["hex"]])[0]["allowed"], True)
        node.sendrawtransaction(post_spend["hex"])
        pre2_spend = self.spend(pre2)
        node.sendrawtransaction(pre2_spend["hex"])

        self.log.info("A block disconnected under the mempool takes out the spend no longer mature, keeps the other")
        tip = node.getbestblockhash()
        node.invalidateblock(tip)
        mempool = node.getrawmempool()
        assert post_spend["txid"] not in mempool
        assert pre2_spend["txid"] in mempool
        node.reconsiderblock(tip)
        assert_equal(node.getbestblockhash(), tip)
        node.sendrawtransaction(post_spend["hex"])
        block_hash = self.generatetoaddress(node, 1, self.mw.get_address(), sync_fun=self.sync_pair)[0]
        assert {post_spend["txid"], pre2_spend["txid"]} <= set(node.getblock(block_hash)["tx"])
        assert_equal(peer.getbestblockhash(), block_hash)

        self.log.info("The wallet's coinbase from after the activation: immature at 4032 confirmations, mature at 4033")
        assert_equal(self.confirmations(ACTIVATION + 1), ECASH_COINBASE_MATURITY)
        self.check_wallet(mature=[wallet_pre], immature=[wallet_post])
        tx = node.gettransaction(wallet_post)
        assert_equal(tx["category"] if "category" in tx else tx["details"][0]["category"], "immature")
        self.mine_to(node.getblockcount() + 1)
        assert_equal(self.confirmations(ACTIVATION + 1), ECASH_COINBASE_MATURITY + 1)
        self.check_wallet(mature=[wallet_pre, wallet_post], immature=[])
        sent = node.sendall([peer.getnewaddress()], inputs=[{"txid": wallet_post, "vout": 0}])
        assert sent["complete"]
        block_hash = self.generatetoaddress(node, 1, self.mw.get_address(), sync_fun=self.sync_pair)[0]
        assert sent["txid"] in node.getblock(block_hash)["tx"]

        self.log.info("A reorg back across the activation height, and forward again through the boundary spends")
        tip = node.getbestblockhash()
        height = node.getblockcount()
        balances = node.getbalances()["mine"]
        first = node.getblockhash(ACTIVATION)
        node.invalidateblock(first)
        assert_equal(node.getblockcount(), ACTIVATION - 1)
        # Everything spent from the disconnected coinbases is gone, and the spend of the pre-activation coinbase
        # (100 confirmations at block ACTIVATION + 99) is no longer mature either.
        mempool = node.getrawmempool()
        for t in (pre_spend, post_spend, pre2_spend):
            assert t["txid"] not in mempool
        assert sent["txid"] not in mempool
        node.reconsiderblock(first)
        assert_equal(node.getbestblockhash(), tip)
        assert_equal(node.getblockcount(), height)
        assert_equal(node.getbalances()["mine"], balances)
        self.sync_pair()

        self.log.info("-testecashcoinbasematurity needs -testecash and a height of 1 or more")
        self.stop_node(2)
        old_rules.assert_start_raises_init_error([f"-testecashcoinbasematurity={ACTIVATION}"],
                                                 re.escape("-testecashcoinbasematurity, -testreplaylocktime, -testrepurposetx and -testecashmagic need -testecash"),
                                                 match=ErrorMatch.PARTIAL_REGEX)
        for bad in ["0", "-1", "x"]:
            old_rules.assert_start_raises_init_error(["-testecash", f"-testecashcoinbasematurity={bad}"],
                                                     re.escape(f"Invalid value ({bad}) for -testecashcoinbasematurity=<height> (1 or more)."),
                                                     match=ErrorMatch.PARTIAL_REGEX)


if __name__ == '__main__':
    EcashCoinbaseMaturityTest(__file__).main()
