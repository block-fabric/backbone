#!/usr/bin/env python3
# Copyright (c) 2026 The Backbone developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""eCash's ASERT difficulty (aserti3-2d, 600 s spacing, two-day half-life) on regtest, from a height set by
-testecashasert, as on eCash's main network from block 987,840 (ecash-com/bitcoin PR #6).

- getblockchaininfo's ecx_asert_height.
- Mining through the activation: getblocktemplate's bits and every block's bits against an independent Python
  computation of aserti3-2d, anchored at the block before the activation height (its bits, its parent's time).
- A block with other bits is refused (bad-diffbits); one built here with the computed bits is accepted.
- A reorg across the activation, onto a branch with another anchor, followed by a peer.
- A node with a minimum chain work above its own syncs the chain through the activation by headers presync and
  redownload (HeadersSyncState's own ASERT check).
"""
import time

from test_framework.blocktools import add_witness_commitment, create_block, create_coinbase
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal

ASERT_HEIGHT = 200
LIMIT = (1 << 255) - 1  # regtest's powLimit
SPACING = 600
HALF_LIFE = 2 * 24 * 60 * 60
LEGACY_BITS = 0x207fffff  # regtest without retargeting
GBT_RULES = {"rules": ["segwit", "bip300301"]}


def bits_to_target(bits):
    size, word = bits >> 24, bits & 0x007fffff
    return word >> (8 * (3 - size)) if size <= 3 else word << (8 * (size - 3))


def target_to_bits(target):
    size = (target.bit_length() + 7) // 8
    compact = target << (8 * (3 - size)) if size <= 3 else target >> (8 * (size - 3))
    if compact & 0x00800000:
        compact >>= 8
        size += 1
    return compact | (size << 24)


def aserti3_2d(anchor_bits, time_diff, height_diff):
    """aserti3-2d (https://reference.cash/protocol/forks/2020-11-15-asert), in Python's integers: the target of the
    block after the one height_diff blocks above the anchor, time_diff seconds after the anchor's parent."""
    numerator = (time_diff - SPACING * (height_diff + 1)) * 65536
    exponent = abs(numerator) // HALF_LIFE * (1 if numerator >= 0 else -1)  # truncated towards zero, as in C
    shifts = exponent >> 16  # floor
    frac = exponent & 0xffff
    factor = 65536 + ((195766423245049 * frac + 971821376 * frac**2 + 5127 * frac**3 + 2**47) >> 48)
    target = bits_to_target(anchor_bits) * factor
    shifts -= 16
    target = target << shifts if shifts >= 0 else target >> -shifts
    return target_to_bits(max(1, min(target, LIMIT)))


class EcashAsertTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 3
        self.setup_clean_chain = True
        self.rpc_timeout *= 4
        self.ecash_args = ["-testecash", f"-testecashasert={ASERT_HEIGHT}", "-checkblockindex=0"]
        self.extra_args = [self.ecash_args] * 3

    def setup_network(self):
        # Node 2 joins at the end, for headers sync.
        self.setup_nodes()
        self.connect_nodes(0, 1)

    def sync_pair(self):
        self.sync_blocks(self.nodes[:2])

    def set_time(self, t):
        self.clock = t
        for node in self.nodes:
            node.setmocktime(t)

    def header(self, node, block_hash):
        if block_hash not in self.headers:
            self.headers[block_hash] = node.getblockheader(block_hash)
        return self.headers[block_hash]

    def ancestor(self, node, block_hash, height):
        h = self.header(node, block_hash)
        while h["height"] > height:
            h = self.header(node, h["previousblockhash"])
        return h

    def expected_bits(self, node, parent_hash):
        """The bits of a child of parent_hash, computed here from the headers of its branch."""
        parent = self.header(node, parent_hash)
        if parent["height"] + 1 < ASERT_HEIGHT:
            return LEGACY_BITS
        anchor = self.ancestor(node, parent_hash, ASERT_HEIGHT - 1)
        anchor_parent = self.header(node, anchor["previousblockhash"])
        return aserti3_2d(int(anchor["bits"], 16), parent["time"] - anchor_parent["time"], parent["height"] - anchor["height"])

    def check_template(self, node):
        tmpl = node.getblocktemplate(GBT_RULES)
        assert_equal(int(tmpl["bits"], 16), self.expected_bits(node, tmpl["previousblockhash"]))
        return tmpl

    def mine_checked(self, node, steps, sync=True):
        """Mine one block per step after moving the clock by that many seconds, checking the template and the block."""
        for step in steps:
            self.set_time(self.clock + step)
            tmpl = self.check_template(node)
            block_hash = self.generate(node, 1, sync_fun=self.sync_pair if sync else self.no_op)[0]
            bits = int(self.header(node, block_hash)["bits"], 16)
            assert_equal(bits, int(tmpl["bits"], 16))
            assert_equal(bits, self.expected_bits(node, self.header(node, block_hash)["previousblockhash"]))

    def check_chain(self, node, first, last):
        """Check the bits of the active chain's blocks first..last."""
        prev = node.getblockhash(first - 1)
        for height in range(first, last + 1):
            block_hash = node.getblockhash(height)
            h = self.header(node, block_hash)
            assert_equal(h["previousblockhash"], prev)
            assert_equal(int(h["bits"], 16), self.expected_bits(node, prev))
            prev = block_hash

    def run_test(self):
        node, peer, syncer = self.nodes
        self.headers = {}
        self.set_time(int(time.time()) - 30 * 24 * 60 * 60)

        info = node.getblockchaininfo()
        assert_equal(info["ecx_asert_height"], ASERT_HEIGHT)

        self.log.info("Legacy bits up to the anchor")
        self.generate(node, ASERT_HEIGHT - 3, sync_fun=self.sync_pair)
        self.mine_checked(node, [600, 5000])  # the anchor's parent, then the anchor (height ASERT_HEIGHT - 1)
        assert_equal(node.getblockcount(), ASERT_HEIGHT - 1)
        assert_equal(int(node.getblockheader(node.getbestblockhash())["bits"], 16), LEGACY_BITS)

        self.log.info("Mining through the activation: getblocktemplate and every block against aserti3-2d")
        tmpl = self.check_template(node)
        assert_equal(tmpl["height"], ASERT_HEIGHT)
        # The anchor came late: the first ASERT blocks are at the limit. Fast blocks raise the difficulty, slow ones
        # lower it.
        self.mine_checked(node, [1, 1, 30, 600, 1, 2, 1, 1200, 1, 1] + [1] * 30 + [20000] + [1] * 10 + [7200, 1, 1])
        assert_equal(int(self.header(node, node.getblockhash(ASERT_HEIGHT))["bits"], 16), LEGACY_BITS)
        self.generate(node, 150, sync_fun=self.sync_pair)
        self.check_chain(node, ASERT_HEIGHT, node.getblockcount())
        bits = [int(self.header(node, node.getblockhash(h))["bits"], 16) for h in range(ASERT_HEIGHT, node.getblockcount() + 1)]
        assert len(set(bits)) > 150, "aserti3-2d changes the bits at almost every block"
        assert all(bits_to_target(b) < LIMIT for b in bits[-150:])
        assert_equal(node.getnetworkhashps(-1) > 0, True)

        self.log.info("A block with other bits is refused (bad-diffbits), one with the computed bits accepted")
        tmpl = self.check_template(node)
        expected = self.expected_bits(node, tmpl["previousblockhash"])
        for wrong in [expected - 1, LEGACY_BITS, target_to_bits(bits_to_target(expected) // 2)]:
            assert wrong != expected
            block = create_block(tmpl=tmpl, coinbase=create_coinbase(tmpl["height"]))
            block.nBits = wrong
            add_witness_commitment(block)
            block.solve()
            assert_equal(node.submitblock(block.serialize().hex()), "bad-diffbits")
        block = create_block(tmpl=tmpl, coinbase=create_coinbase(tmpl["height"]))
        block.nBits = expected
        add_witness_commitment(block)
        block.solve()
        assert_equal(node.submitblock(block.serialize().hex()), None)
        assert_equal(node.getbestblockhash(), block.hash_hex)
        self.sync_pair()

        self.log.info("A reorg across the activation onto a branch with another anchor; the peer follows")
        old_tip = node.getbestblockhash()
        old_height = node.getblockcount()
        old_first = node.getblockhash(ASERT_HEIGHT)
        node.invalidateblock(node.getblockhash(ASERT_HEIGHT - 2))  # the anchor's parent
        assert_equal(node.getblockcount(), ASERT_HEIGHT - 3)
        self.set_time(self.clock + 1000)
        # Another anchor parent time and anchor time, then faster blocks than the old branch's.
        self.mine_checked(node, [3000, 1, 1, 1, 2], sync=False)
        new_first = node.getblockhash(ASERT_HEIGHT)
        assert new_first != old_first
        assert self.header(node, new_first)["bits"] != self.header(node, old_first)["bits"]
        self.generate(node, old_height - node.getblockcount() + 20, sync_fun=self.no_op)
        self.check_chain(node, ASERT_HEIGHT, node.getblockcount())
        self.sync_blocks([node, peer])
        assert_equal(peer.getbestblockhash(), node.getbestblockhash())
        assert {"height": old_height, "hash": old_tip, "branchlen": old_height - ASERT_HEIGHT + 3, "status": "valid-fork"} in peer.getchaintips()
        node.reconsiderblock(old_tip)
        assert_equal(node.getbestblockhash(), peer.getbestblockhash())

        self.log.info("Headers sync through the activation (presync and redownload)")
        # More than one headers message (2000) of chain, so that the first falls short of the minimum work.
        while node.getblockcount() < 2400:
            self.set_time(self.clock + 60)
            self.generate(node, 200, sync_fun=self.sync_pair)
        self.check_chain(node, ASERT_HEIGHT, node.getblockcount())
        min_work = node.getblockheader(node.getblockhash(node.getblockcount() - 100))["chainwork"]
        self.restart_node(2, extra_args=self.ecash_args + ["-debug=net", f"-minimumchainwork=0x{min_work}"])
        syncer.setmocktime(self.clock)
        with syncer.assert_debug_log(expected_msgs=["Initial headers sync started with peer=",
                                                    "Initial headers sync transition with peer="],
                                     unexpected_msgs=["Initial headers sync aborted"], timeout=120):
            self.connect_nodes(2, 0)
            self.sync_blocks([node, syncer], timeout=240)
        assert_equal(syncer.getbestblockhash(), node.getbestblockhash())
        assert_equal(syncer.getblockchaininfo()["ecx_asert_height"], ASERT_HEIGHT)


if __name__ == '__main__':
    EcashAsertTest(__file__).main()
