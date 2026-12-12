# Backbone on the eCash networks

Backbone (this repository, formerly "Chains") is a full node, wallet and app for **eCash** (ECX), the drivechain fork of
Bitcoin made by ecash-com/bitcoin, with BIP300/301 enforced in the node as the
[bip300301_enforcer](https://github.com/LayerTwo-Labs/bip300301_enforcer) enforces them. The Chains (CHN)
networks are still here, for the sidechains, the test hub and the releases that use them; they will go in a
later step (see the end).

The product name is one constant, `CLIENT_NAME` in `CMakeLists.txt` ("Backbone"). The executables
(`backboned`, `backbone-cli`, `backbone-app`, `backbone-tx`, `backbone-util`, `backbone-wallet`), the data
directory, the configuration file and the user agent are derived from it. The user agent is `/Backbone:0.2.0/`,
and `/eCash Backbone:0.2.0/` under the rules of eCash's main-network release (`-chain=ecash`, `-chain=ecashtest`,
`-ecashregtest=ecash`), as eCash's own client there (`/eCash Satoshi:31.1.0/`): the bip300301_enforcer takes a
node for eCash when its user agent starts with `/eCash` (`Fork::detect`), and then refuses any other `--fork`.
Betanet (`-chain=ecashbeta`, `-ecashregtest=betanet`) keeps `/Backbone:0.2.0/`, as eCash's betanet client says
`/Satoshi:…/`: the enforcer needs `--fork=ecash-betanet` there, which it would refuse against `/eCash`.

## The networks

| `-chain=` | What | Message start | P2P / RPC | Fork height, bits | Replay locktime | Data (default datadir) |
|---|---|---|---|---|---|---|
| `ecash` (default) | eCash's main network (ecash-com/bitcoin tag `ecash-v1.2.0-core32.1`, branch `master`) | `eca5dcb7` | 8533 / 8532 | 973,728 (2016 × 483), `0x1901a6e1` | 499,999,998 | the root |
| `ecashbeta` | betanet, eCash's rehearsal (branch `betanet`), whose own client calls it main | `eca5b104` | 8533 / 8532 | 967,680 (2016 × 480), `0x19044b7e` | 499,999,999 | `betanet/` |
| `ecashtest` | eCash's test network: Bitcoin's testnet4 under eCash's rules (`CTestNet4Params` of ecash-com/bitcoin) | `eca5b124` | 48533 / 48532 | none (its chain is testnet4's) | 499,999,998 | `testnet4/` |
| `main`, `test`, `signet`, `regtest` | the Chains (CHN) networks, unchanged | as before | as before | — | — | Chains' datadir |

All eCash networks have Bitcoin's genesis (testnet4's for `ecashtest`), buried deployments, addresses
(`bc1…`/`tb1…`, base58 0/5/128), 10-minute blocks with the 2016-block retarget (every 288 blocks, dampened, from the fork on `ecash`), 4 MWU blocks, coinbase
maturity 100, and Bitcoin Core v32's minimum chain work, assumevalid (block 966,143, before both forks) and
assumeutxo snapshots. Seeds: eCash's DNS seeds (`seed.ecash.*` for main, `seed.beta.*` for betanet; no
fixed seeds, as eCash).

**eCash's main network.** Its parameters are published (tag `ecash-v1.0.0-core31.1`, annotated tag `ee21d49bb3`,
2026-10-11, at commit `6e582335d1`; ecash.com gives the fork for about 2026-10-31, at height 973,728). The
current release is **`ecash-v1.2.0-core32.1`** (tag `75611817d5`, 2026-10-29, commit `c8474e0b4f`): eCash's
patches on Bitcoin Core v32.1, which eCash asks every node to run before the fork, with the consensus of
`ecash-v1.1.0-core31.1` (tag `c0413da023`, 2026-10-26, commit `5bd8690fab`). v1.1.0 added one consensus change to
v1.0.0, **a dampened
retarget every 288 blocks from the fork block**: new target = (6 × old + measured) / 7, the measured time
from the last block of the previous window (never before the fork block) to the last of this one, clamped
to 4× either way of 288 × 10 minutes. Backbone has it on `ecash` (`consensus.ecash_retarget_interval`,
`src/pow.cpp`); betanet and `ecashtest` keep Bitcoin's 2016-block retarget, as eCash's betanet client. Its five
DNS seeds resolve (checked 2026-10-26): `seed.ecash.ninja` to 65.109.148.184 (and an IPv6 address), and
`seed.ecash.drivecha.in`, `seed.ecash.zuexeuz.net`, `seed.ecash.eu.com` and `seed.bip300.xyz` all to one
address, 67.68.165.91, which did not answer on 8533 then. 65.109.148.184:8533 answered as
`/eCash Satoshi:31.1.0/` (at Bitcoin's height 973,326). With so few distinct nodes, a node that finds no
peers can be given one: `-addnode=65.109.148.184:8533`. The drivechain rules of `ecash` are those of the
**bip300301_enforcer's master as of `a2ce3fe`** (2026-10-28; `Fork::Ecash`, merged from `2026-10-12-mainnet`
as `12834a5`; its validation unchanged through `da0f124`, 2026-11-24, whose deposit numbering, bid locking and block
producer choices Backbone 0.2.8 follows): the fork height as activation height, OP_NOP8, the replay locktime 499,999,998, and eCash's own
thresholds (`Thresholds::ECX_MAINNET`, `46d3ad9`): an unused slot activates with more than 1,815 acks in 2,016
blocks; a bundle is paid with more than **6,048** votes and fails older than **12,096** blocks; a proposal
that replaces the sidechain of a used slot is held to the same pair (more than 6,048 acks within 12,096
blocks; the enforcer dropped its separate used-slot thresholds). And, from the fork, **aggregated deposits**
(`64256fc`) and **one M1 and one M3 per block** (`fa78089`, `ce4bd6b`); see below.

**eCash's test network.** eCash runs no test network of its own: ecash-com/bitcoin's testnet3/testnet4 keep
Bitcoin's DNS seeds, which list Bitcoin nodes (another message start), and eCash's FAQ names betanet as the
network to test on. The eCash seed hosts do not listen on 18533/48533. So `ecashtest` is offered on
testnet4 (the current Bitcoin test network; testnet3 is not offered). Its chain is Bitcoin testnet4's, which
eCash's rules accept unchanged. Its replay locktime is that of eCash's release (499,999,998 on every network
of that client). BIP300/301 starts at 161,280 (2016 × 80, above the testnet4 history, which nobody scanned)
with the enforcer's testnet thresholds (`Thresholds::SHORT`). The enforcer differs on this network: its
mainnet branch (`2026-10-12-mainnet`) and v1.0.1 (`--fork=ecash` on testnet4) activate BIP300/301 at 0, so
`ecashtest` is not compatible with them. Backbone will follow whatever the enforcer ships; until then `ecashtest` is for our own tests. To
run it with peers, see "Running the test network" below.

## Data directory and configuration

- The eCash networks: `~/.backbone` (Windows `%LOCALAPPDATA%\Backbone`, macOS
  `~/Library/Application Support/Backbone`), configuration `backbone.conf`; main at the root, betanet in
  `betanet/`, the test network in `testnet4/`, as eCash's own client lays them out.
- The Chains networks keep `~/.chains` and `chains.conf`.
- Which family is chosen from the command line (`-chain`, `-testnet`, `-signet`, `-regtest`; none: `ecash`).
  `chain=` in a configuration file then picks the network within that data directory.
- In any data directory the file read is the one it has: `backbone.conf`, else `chains.conf`, else
  `ecash.conf`. So an existing eCash datadir works as it is (`-datadir=~/.ecash`, its `ecash.conf` is read;
  main at its root, testnet4 in `testnet4/`). A betanet datadir of eCash's betanet client has betanet at its
  root: link it as `<datadir>/betanet` or use it with `-chain=ecashbeta -datadir=` on a parent that has it.
- The block files of eCash's client are readable as they are (same message start). One explicit `-datadir`
  shared by Chains' main and eCash's main is not supported (both use the root).
- The app (`backbone-app`) asks for the network at the first start (eCash Mainnet, Betanet, Testnet; the
  Chains networks with `-devnetworks`) and keeps the choice, unless the command line names one.

## What the RPC interface reports

`getblockchaininfo` and `getmininginfo` report as `chain` what eCash's node reports — `main` on `ecash` and
`ecashbeta`, `testnet4` on `ecashtest` — because the bip300301_enforcer, DATUM and the explorers key on it;
the new field `network` has our name (`ecash`, `ecashbeta`, `ecashtest`, or the Chains name). Amounts and fee
rates are in ECX on the eCash networks (`CURRENCY_UNIT`), in CHN on the Chains networks.

## The enforcer's gRPC interface

backboned serves the bip300301_enforcer's gRPC API (`cusf.mainchain.v1`, `cusf.crypto.v1`, health and reflection;
gRPC, gRPC-Web and Connect) on 127.0.0.1:50051 by default on the eCash networks (`-grpc`, `-grpcport`), from
its own state, so that sidechain software made for bitcoind + enforcer connects to it unchanged. Methods,
semantics against the enforcer's code, defaults and security: [ecash-grpc.md](ecash-grpc.md).

**The bip300301_enforcer against backboned.** The enforcer's mainnet branch (`2026-10-12-mainnet`) can also run
with backboned as its node. It reads the network from the user agent (above: eCash) and the difficulty from the
node (`getmininginfo`'s `next.target` for the templates it serves; it checks no proof of work itself), so the
dampened retarget of eCash (v1.1.0 on) comes from backboned. backboned reports Bitcoin Core 32 (`version`
320000): the enforcer's v1.0.1 and master (`a5205cf` on) accept 30 to 32; its mainnet branch and v1.0.0 accept 29 to 31
only, so start those with `--bitcoin-core-expected-version=32`. It follows the node
through ZMQ, so backboned must be built with ZMQ and started with `-zmqpubsequence=<address>` (and `-txindex` for
the enforcer's wallet). Tested against `a8b3dcd` on ecash, ecashbeta (`--fork=ecash-betanet`; without `--fork` it
runs as Bitcoin, as against eCash's betanet client) and `-regtest -ecashregtest=ecash` (it follows the blocks, its
GetChainInfo, GetSidechains and GetCtip equal backboned's, and its wallet's sends and deposits carry nLockTime
499,999,998 with a non-final input).

## The eCash rules (as ecash-com/bitcoin)

| Rule | Where |
|---|---|
| Difficulty reset: the retarget into the fork height gives the fork bits (before the limit); a fork block with other bits is `bad-diffbits-ecash-da`. The fork height must be a retarget boundary (asserted): elsewhere the retarget does not run and no block could be valid. Headers presync admits the reset. | `src/pow.cpp` (`CalculateNextWorkRequired`, `PermittedDifficultyTransition`), `src/validation.cpp` (`ContextualCheckBlockHeader`), `src/kernel/chainparams.cpp` |
| ASERT (ecash-com/bitcoin PR #6, `796e0a9345`, in v1.3.0; `ecash` only): from block 987,840 every block's bits are aserti3-2d's (600 s spacing, 172,800 s half-life), anchored at block 987,839 (its bits, its parent's time), on each block's own branch; other bits are `bad-diffbits`. `CalculateASERTTarget` is eCash's code verbatim (not the Chains networks' `CalculateASERT`, though the two agree bit for bit, as on Bitcoin Cash Node's vectors). Headers presync and redownload check ASERT bits exactly (`HeadersSyncState::CheckDifficulty`); `PermittedDifficultyTransition` refuses ASERT heights. `getblockchaininfo` has `ecx_asert_height`; `getnetworkhashps -1` looks at one block from it. Regtest: `-testecashasert=<height>` (with `-testecash`). | `src/pow.cpp` (`CalculateASERTTarget`, `GetNextWorkRequired`), `src/headerssync.cpp`, `src/kernel/chainparams.cpp` (`consensus.ecash_asert_height`), `src/rpc/blockchain.cpp`, `src/rpc/mining.cpp` |
| Coinbase maturity (ecash-com/bitcoin PR #7, `24e57e1ebc`, in v1.4.0; `ecash` only): a coinbase created at block 987,840 or later (with ASERT) needs 4032 blocks to mature, an earlier one 100; the coinbase's height decides, not the spending height, so nothing spendable becomes unspendable (a soft fork; v1.3.0 nodes accept a spend at 100, from block 987,940). Enforced in blocks and the mempool (`bad-txns-premature-spend-of-coinbase`), on reorgs (`MaybeUpdateMempoolForReorg`) and in `CTxMemPool::check`; the wallet (`GetTxBlocksToMaturity`: immature balance, `listunspent`, coin selection, `listtransactions`, the gRPC WalletService) and the web UI count it too. The Chains networks keep 360. Regtest: `-testecashcoinbasematurity=<height>` (with `-testecash`). | `src/consensus/params.h` (`CoinbaseMaturity`), `src/consensus/tx_verify.cpp` (`CheckTxInputs`), `src/validation.cpp`, `src/txmempool.cpp`, `src/kernel/chainparams.cpp` (`consensus.ecash_coinbase_maturity_height`), `src/wallet/wallet.cpp`, `src/webui/walletapi.cpp` |
| Replay protection: a transaction with the network's magic nLockTime is final at any height; it fails every `OP_CHECKLOCKTIMEVERIFY` (`SCRIPT_VERIFY_REPLAY_LOCKTIME`, `_BETANET`). Stock Bitcoin never confirms it (with an input that is not final). | `src/consensus/tx_verify.cpp`, `src/script/interpreter.cpp` |
| `OP_DRIVECHAIN` = `OP_NOP8` (0xb7): a script of four bytes starting with it succeeds with 0xDC on the stack, whatever its other bytes, as a scriptPubKey, redeem script, witness script or tapleaf, at every height (`SCRIPT_VERIFY_DRIVECHAIN_NOP8`, set for every block, the exception blocks too); `OP_NOP5` is a NOP. Such scripts are standard to create and spend. The treasury scripts are `OP_NOP8 0x01 <slot> OP_TRUE`. | `src/script/interpreter.cpp`, `src/validation.cpp` (`GetEcashScriptFlags`), `src/policy/policy.cpp`, `src/drivechain/sidechain.cpp` (`EscrowOpcode`) |
| Repurpose transactions: the 232 txids of each network (copied byte for byte from `src/repo_txns.h` of the `master` and `betanet` branches) are accepted, in blocks and in the mempool, without their input scripts being checked; everything else is checked. Each network has only its own list. | `src/kernel/ecash_repurpose.cpp`, `src/validation.cpp` |
| getblocktemplate: a request must acknowledge the `bip300301` rule (or use the `drivechain`/`coinbasetxn` capability, whose clients put this node's `drivechain_coinbase_outputs` in their coinbase), unless `-deprecatedrpc=getblocktemplate`; the reply has `!bip300301`. | `src/rpc/mining.cpp` |

## BIP300/301 on the eCash networks

`Consensus::DrivechainParams::rules` = `RULES_ENFORCER`: the node checks blocks as the bip300301_enforcer does
(commit `17eb2ce`, the one betanet runs, and `a2ce3fe` from the heights of its later rules;
`lib/validator/task/mod.rs connect_block`, `lib/messages.rs`, `lib/validator/dbs/diff.rs`), in
`SidechainDB::ConnectBlockEnforcer` (`src/drivechain/scdb.cpp`):

- No message, deposit or withdrawal is read below the activation height (the fork height).
- The coinbase messages are handled in output order, each seeing what the ones before it did. Two M1 of the
  same proposal, two M2 for a slot, two M4, two M7 for a slot make the block invalid; from
  `single_m1_m3_height`, two M1 or two M3 of any slots as well (`bad-dc-multiple-proposals`,
  `bad-dc-multiple-bundles`; the enforcer's `MultipleM1`, `MultipleM3`).
- M1: any description (version 0 or not); a proposal already collecting acks is not made again.
- M2: an ack of the proposing block does not count; the ack that takes a proposal over the threshold within
  the maximum age activates it (an unused slot: more than 1,815 acks within 2,016 blocks on `ecash`, 1,008 on
  betanet; a used one: more than 6,048 within 12,096 on `ecash`, 13,150 within 26,300 on betanet). The
  sidechain replaced keeps its treasury and bundles. A proposal fails older than the maximum age, or when it
  can no longer make the threshold.
- M3: for an active slot only (else the block is invalid), not a bundle already pending; several per slot
  (before `single_m1_m3_height`).
- M4: the one and two byte forms (two bytes only with a value above 253: an abstain or an alarm counts),
  `LeadingBy50`, `RepeatPrevious` (what the previous block did). Upvoting a bundle downvotes the others of
  its slot with votes; the alarm downvotes them all.
- Bundles fail older than 12,096 blocks (`ecash`; 26,300 on betanet); a withdrawal (M6) pays one with more than
  6,048 votes (13,150), counting the block's own votes; only that bundle leaves.
- M5: deposits to several sidechains in one transaction, any destination; a treasury output of an inactive
  slot, or one in a coinbase, is an ordinary output.
- M7 for any slot; an M8 needs its slot's M7 and the parent block, one per slot.

**Aggregated deposits** (`aggregated_deposits_height`: 0 on `ecash`, `ecashtest` and the eCash regtest, never on
betanet; the enforcer's `64256fc`, `fill_ctips`, `handle_m5_m6`, `finalize_connect_block`):

- A deposit need not spend the treasury output (the Ctip). One that does not, to a sidechain that has a Ctip,
  leaves an output of its own, an *unconsolidated Ctip*; the first deposit of a sidechain (no Ctip yet) makes
  the Ctip, as does a deposit that spends it.
- Per sidechain a transaction's treasury inputs are its Ctip and the unconsolidated Ctips of the block it
  spends; its new treasury output holds more (a deposit of the difference, with the destination after it), less
  (a withdrawal) or, spending unconsolidated Ctips, as much (a *consolidation*, no destination). Without the Ctip
  among its inputs the output is unconsolidated again.
- A withdrawal (M6) spends the Ctip and any of the unconsolidated Ctips of its sidechain, nothing else
  (`bad-dc-withdrawal-inputs`), and pays out of all of them; its M6 id drops every input.
- Spending an unconsolidated Ctip without a new treasury output is invalid (`bad-dc-escrow-spend`); a block that
  ends with an unconsolidated Ctip is invalid (`bad-dc-unconsolidated-deposit`).
- **The block template** (`drivechain::BlockConsolidations`, `src/node/miner.cpp`) appends, after its
  withdrawals, one transaction spending each sidechain's Ctip (as the withdrawals left it) and its
  unconsolidated Ctips into one treasury output (version 2, lock time 0, no fee; as the enforcer's block
  producer; one per sidechain under the message limits), and keeps room for it as it takes deposits
  (`ConsolidationWeight`, the enforcer's `consolidation_tx_weight`). Its own M6 spends the Ctip alone. A pool
  that builds blocks from getblocktemplate must keep that zero-fee transaction (it depends on the deposits),
  or leave the deposits out with it. `generateblock` consolidates the deposits it is given.
  In the block whose coinbase activates a sidechain (the acks of the template itself), what touches that
  sidechain's treasury script waits for the next block (`drivechain::StateAfterCoinbase`): before, the mempool
  took such outputs as ordinary ones, and the block would read them as deposits.
- **The mempool** takes deposits that do not spend the Ctip (they conflict with nothing, and stay across
  blocks without them), and refuses a transaction spending the output of such an unconfirmed deposit
  (`dc-escrow-unconsolidated`: how a block would read it depends on the block). **The wallet**
  (`createsidechaindeposit`, gRPC `CreateDepositTransaction`) makes them so: an escrow output of the amount.
- **What is reported**: each deposit with its own outpoint (the deposit transaction's treasury output) and
  the amount it added (getsidechainevents, listsidechaindeposits, gRPC `GetBlockInfo`/`SubscribeEvents`
  deposit events); `total` is what the escrow holds after it, the deposits waiting to be consolidated
  included. The consolidation is no event and is not listed (the explorer shows it); it makes the Ctip that
  getsidechain and gRPC `GetCtip` show. The gRPC sequence numbers are the enforcer's (master as of `47d8cb5`):
  for the Ctip and a withdrawal, the treasury UTXOs before it, which a deposit left unconsolidated does not count
  and a consolidation does (`Deposit::ctip` in the index); for a deposit, the deposits of its sidechain before it
  (the enforcer's deposit index; up to Backbone 0.2.7 a deposit had the treasury UTXO count, which two deposits of
  one block shared). Sidechains credit deposits as before: nothing changes for them.
- **Text of the chain** is any bytes: consensus takes any deposit destination, and any title and description in a
  proposal (M1). Over JSON-RPC, getsidechainevents and listsidechaindeposits give each destination in hex
  (`destinationhex`, exact) and as text (`destination`); a destination that is not valid UTF-8 is given with each
  byte that does not start a valid sequence replaced by U+FFFD, one per byte (as Flush reads text, from JSON-RPC
  and from gRPC's hex alike), and with `destinationutf8: false`. listsidechains, getsidechain and
  listsidechainproposals give `titlehex` and `descriptionhex`, and `title` and `description` only when they are
  valid UTF-8 (else `titleutf8: false`, `descriptionutf8: false`). Valid UTF-8 is given as before. gRPC gives the
  destination in hex, and leaves out a proposal whose title or description is not UTF-8.
  Each escrow change has a `kind`: `withdrawal` for one that paid out a bundle (with `bundle` and, in
  getsidechainevents, `payouts`), else `deposit`. A deposit may have the destination `D` that a withdrawal's change
  is given: the kind (or the bundle) tells them apart, not the destination.

Chains' own safety rules are **not consensus on eCash** (they would fork the node off the enforcer's chain),
until the enforcer adopts them at a height (the activation switch below, unset on every network).
They are kept as **policy of the block template** (`drivechain::MinerState::CreateBlockAdditions`): the vote
message is first in the coinbase; no bundle is upvoted or paid out that was paid out before, or that was
pending when another bundle of its slot was paid out (single payout, paid-bundle memory); no bundle is
proposed to a full queue (the pending cap); the vote message is in the canonical form. Idle and upvote expiry
have no policy form beyond never upvoting what the sidechain node does not vouch for.
Under one M1 and one M3 per block the template chooses as the enforcer's block producer (master as of `b0fe8f9`,
`1e174d3`): the sidechain proposal received first (the order `createsidechainproposal` queued them); the bundle of
the sidechain that has waited longest for a new proposal, since the proposal of its latest pending bundle of those
handed to this node or, with none pending, since its activation, at random between those that waited as long (up
to 0.2.7: the lowest slot first, which a sidechain handing a bundle every block could keep the others out with).
A withdrawal (M6) from the mempool goes into the template only if its bundle still has the score once the
block's own votes count and it is not out of time (`BlockAdditions::payable_bundles`; the enforcer's "keep
unpayable mempool M6s out of served templates", `e08aae4`): the mempool checks withdrawals against the chain
as it is, and the block's vote can take a bundle back to the threshold.

**The default votes on `ecash`** (the main network) are `-defaultwithdrawalvote=handed` (upvote only the
bundle a sidechain node handed this node, abstain elsewhere) and `-sidechainackpolicy=newslots` (no ack for a
proposal that would replace a sidechain in use). On `ecashbeta` and `ecashtest` they stay `upvote` (the
handed bundle, else the leading one) and `all`. A saved choice (`setdefaultwithdrawalvote`,
`setsidechainackpolicy`) and the options go over them.

### Our safety rules for the enforcer: the activation switch

Our two pull requests to the bip300301_enforcer (LayerTwo-Labs/bip300301_enforcer; local branches in
`~/skydoge/enforcer`: `withdrawal-bundle-safety` 2a47533, `resource-limits-canonical` e1ca423) make the
safety rules consensus from a per-network activation height. Backbone has the same switch, with the same
semantics, in its enforcer mode (`Consensus::DrivechainParams`, `src/consensus/params.h`):

| Parameter (enforcer) | Rules from that height (`src/drivechain/scdb.cpp`) | Reject reason |
|---|---|---|
| `safety_activation_height` (`WithdrawalBundleSafety`) | **Single payout**: a payout (M6) fails the slot's other pending bundles. **Paid-bundle memory**: an M3 of a bundle ever paid is invalid; an M6 of one is invalid (the mempool, which checks under the next block's rules, refuses it; in a block the failure step already failed it); a pending bundle ever paid fails. **Upvote expiry**: a bundle at least `upvote_expiry_blocks` old that none of the last `upvote_expiry_blocks` blocks, this one included, upvoted fails. **Idle expiry**: a bundle at least `idle_expiry_blocks` old with no vote fails. **At the activation block**: a bundle pending since (or proposed in) the block of its slot's latest payout fails. | `bad-dc-bundle-paid`, `bad-dc-withdrawal-paid` |
| `limits_activation_height` (`MessageLimits`) | **Pending cap**: a slot holds `max_pending_bundles` (64); an M3 into a full slot fails its weakest bundle (lowest score, oldest first) if that has at most a new bundle's score (1), else it is invalid. One M3 per slot per block. **Canonical votes**: a two byte M4 needs a bundle index above 253 (not only abstains and alarms). A deposit destination of at most 100 bytes. One treasury output per transaction. | `bad-dc-bundles-full`, `bad-dc-multiple-bundles`, `bad-dc-votes-noncanonical`, `bad-dc-deposit-destination`, `bad-dc-multiple-treasury-outputs` |

- **Unset on every network** (`DrivechainParams::NEVER`, -1): behaviour exactly as before, the rules being
  policy of the block template only. When the enforcer adopts the rules at a height on a network, that
  height goes into `src/kernel/chainparams.cpp` for it (`ecash`, `ecashbeta`, `ecashtest`), and they are
  consensus from that block. The Chains networks are not affected (their own rules, `RULES_CHAINS`).
- The values with them are the enforcer's: `upvote_expiry_blocks` 144, `idle_expiry_blocks` 1008 on `ecash` and
  `ecashbeta` (`WithdrawalBundleSafety::MAINNET`); 5 and 5 on `ecashtest` and the eCash regtest
  (`WithdrawalBundleSafety::SHORT`); `max_pending_bundles` 64, destinations of 100 bytes
  (`MessageLimits::DEFAULT`). The parameter fingerprint of the drivechain database changes only once a height is
  set (unset, it is the one it was).
- Regtest: `-testdrivechainparam=safety_activation_height@<h>` and `limits_activation_height@<h>` (with
  `-testecash`). The enforcer has them from genesis on its regtest; ours are unset unless given.
- `getdrivechaininfo` says `rules`, `bundlethreshold`, `bundlemaxage`, `idleexpiryblocks`,
  `safetyactivationheight` and `limitsactivationheight` (when set), and `singlepayout`: whether the next block
  pays one bundle per slot (always on the Chains networks; on eCash from the safety height). Sidechains read it
  to know whether the mainchain keeps single payout; until then they keep it on their side.
- The block template under the active rules: it never pays a bundle that the block's failure step would fail
  for its upvote expiry; it already never proposes into a full slot, proposes one bundle per slot, votes in the
  canonical form and never votes for, proposes or pays a bundle that is paid or was pending at a payout.
- Fixed with it: `sendwithdrawalbundle`, `listwithdrawalbundles` and `getwithdrawalbundle` judged a bundle
  payable by Chains' `withdrawal_min_score` (64,800) also on eCash, so a sidechain's withdrawal was never
  broadcast there; they use the enforcer's threshold now (`SidechainDB::Payable`: more votes than
  `bundle_threshold`; `blocksleft` counts to `bundle_max_age`). And `sendwithdrawalbundle` refuses a bundle
  paid before, or pending at a payout of its slot, as the template does.
- Tests: `ecash_tests/enforcer_safety_activation_block` (two chains of the same blocks, with and without the
  height: identical below it; at it, the bundles pending at the last payout and the paid one proposed again
  fail; without it the paid bundle is paid a second time; the mempool check of that second payout under the
  rules of 19 and 20), `enforcer_safety_rules` (each rule, active against never), `enforcer_message_limits`
  (each limit valid below the height, invalid from it; eviction and refusal of a full slot),
  `enforcer_miner_policy_under_safety_rules`; `test/functional/feature_ecash_safety_switch.py` (two nodes, one
  with the heights: a non-canonical vote message valid on both below, refused by the switched node from the
  height; `getdrivechaininfo`).

### Paid-bundle memory (security review, 2026-10-20)

Finding (commit `ec0b39d665`): a bundle closed again replaced its record, so a bundle paid out, proposed
again and then failing would have been remembered as *failed*: `WasPaid` false. The template's
single-payout policy and the sidechains (which refund a failed bundle's withdrawals) read that record, so a
paid bundle could have been voted for, paid or refunded again.

What consensus does, as the enforcer (17eb2ce): an M3 is refused only for a bundle that is *pending*
(`handle_m3_propose_bundle`, `BundleAlreadyPending`); a paid or failed M6ID can be proposed again, and an M6
needs only a pending bundle with the votes (`handle_m6`): a paid bundle can be paid again by majority vote.
Nothing in the enforcer remembers payouts. Our enforcer mode keeps that exactly: `m_closed` is consulted by
no consensus check there. On the Chains networks a closed bundle cannot be proposed again
(`bad-dc-bundle-closed`), and a paid one is never forgotten, so a paid record is never closed again there.

Resolution: once paid, always paid. `SidechainDB::CloseBundle` never turns a paid record into a failure
(a later payout of the same bundle moves its height; a failure after a failure, or a payout after a
failure, replaces the record), so `WasPaid`, `LastPayoutHeight` and the template's policy (no vote, no M6,
no M3 for a bundle ever paid, or pending at a payout of its slot) never forget a payout. The record before a
change is in the block's undo data; a reorg takes the closures back in reverse
(`ecash_tests/enforcer_paid_bundle_memory`: paid, proposed again, expired, proposed again and voted past
the threshold by others while the template abstains and pays nothing; a reorg to before the payout gives
the state before it exactly).

## The wallet

- **Seed and keys.** Bitcoin Core's: coin type 0' on `ecash` and `ecashbeta`, 1' on `ecashtest`
  (`IsTestChain`). A Bitcoin wallet's keys are eCash keys: pre-fork coins are spendable on eCash.
- **Replay protection, on by default** (`-walletreplayprotection`, `src/wallet/spend.cpp`
  `ApplyReplayProtection`): new transactions (sendtoaddress, send, sendall, fundrawtransaction and the PSBT
  calls with locktime 0) have the magic locktime in place of anti-fee-sniping, with inputs that are not final
  (the wallet's RBF sequence). Not when a locktime is asked for, when every input is final, or when an input
  spends a timelocked script (miniscript `after()`, `OP_CHECKLOCKTIMEVERIFY`), which the magic locktime would
  fail: then anti-fee-sniping, with a warning in the log. A fee bump keeps the locktime.
- **Replay is one way.** Nothing makes a Bitcoin transaction invalid on eCash: moving a coin that was never
  split on Bitcoin moves it on eCash too (eCash's `betanet-bridge` seed nodes replay them on purpose).
- **Recovery phrases (BIP39)** (`src/wallet/bip39.{h,cpp}`, `createwalletfrommnemonic`, `generatemnemonic`): a
  wallet of 12 to 24 English words and the optional BIP39 passphrase is a blank descriptor wallet with the
  descriptors of account 0 of BIP84 `wpkh`, BIP86 `tr`, BIP49 `sh(wpkh)` and BIP44 `pkh` (receiving and change,
  all active, of the master xprv of the BIP39 seed; coin type as above), rescanned from its birthday (0: the
  whole chain; `"now"`: none, a new phrase). The result says what the rescan found by address type: a Bitcoin
  phrase from before the fork (block 973,728) holds its coins of then on eCash too, in the types it used. It
  stays blank, so that `encryptwallet` later keeps its keys. A pruned node refuses a birthday before the blocks
  it has, before any wallet is made, and says the earliest it can rescan. Only ASCII BIP39 passphrases: NFKD
  is the identity on them and on the English words, and the node does no Unicode normalization. Nothing logs
  the phrase: the errors name a word by its place; the app's console keeps the call out of its history. The
  app makes a new wallet of a phrase by default (12 words, or 24), shown once with three words asked back;
  `wallets.createFromMnemonic` and gRPC `CreateWallet` (`mnemonic_words`) call the same RPC.

### Splitting coins (design)

A coin is *split* when an eCash transaction with the magic locktime spent it, or it descends from one, or it
was made after the fork; a split coin no longer exists on Bitcoin, so nothing replays. Today the split is
`sendall` to an address of the same wallet (it gets the magic locktime): `backbone-cli -rpcwallet=w sendall
'["'$(backbone-cli -rpcwallet=w getnewaddress)'"]'` (tested in `wallet_ecash_replay.py`). The helper to
build (follow-up 6):

1. `splitcoins [outpoints]`: one transaction per wallet (or per batch of inputs) to a fresh internal address,
   with the magic locktime; refuse (rather than fall back) if it cannot have it (timelocked coins are listed
   apart, to be split once their lock has passed, with an explicit locktime ≥ the lock and a protected child).
2. A split flag per coin in `listunspent`/the app (spent by a protected transaction, a descendant of one, or
   created above the fork height), and "unsplit" warnings on the overview.
3. Drivechain transactions (deposits M5, BMM requests M8) funded only from split coins: a replayed deposit
   puts real BTC into an anyone-can-spend output on Bitcoin.
4. The app: a one-time "Split my coins" step after the fork, and the claim of pre-fork coins by importing a
   Bitcoin wallet (descriptors, 0'), with a loud warning that those keys hold real BTC.

## Running the test network

eCash's test network has no eCash peers; its chain is Bitcoin testnet4's. A node fetches it from Bitcoin's
testnet4 nodes through a relay that rewrites the message start of every message
(`magicproxy.py LOCAL_PORT:HOST:48333 …`, eca5b124 ↔ 1c163f28, nothing else changed):

```
python3 magicproxy.py 49210:<testnet4 node>:48333 49211:<another>:48333 &
backboned -datadir=~/.chains-ecash -chain=ecashtest -connect=127.0.0.1:49210 -connect=127.0.0.1:49211 -listen=0 -rpcport=49202
```

(`seed.testnet4.wiz.biz` and `seed.testnet4.bitcoin.sprovoost.nl` list testnet4 nodes; take several
operators, the wiz.biz nodes lagged a few blocks.) Synced on 2026-10-20 from scratch to height 157,122 in
about 20 minutes (14 GB in `~/.chains-ecash`, whose `backbone.conf` has the commands), then followed the tip:
at 157,131 its tip `0000000003e3ca7f…a214` was the block mempool.space/testnet4 has at that height, and the
Bitcoin Core 28.99/29.1/30.2 testnet4 peers had the same block; no block was refused. On betanet a handshake
and a headers sync with eCash's four seeds reached 973,880, tip `00000000000000001f8d…06e4` and fork block
967,680 `00000000000000030101…4042` (bits `19044b7e`), the hashes of eCash's esplora.

## The interface (backbone-app)

The names it shows are never written into it (src/webui/app/src/lib/brand.svelte.ts):

- the product's: the host's `CLIENT_NAME` (`app.info.name`; before the host answers, the build's, read from
  CMakeLists.txt by scripts/product.mjs: `__CLIENT_NAME__`, `%CLIENT_NAME%` in the `<title>`): the window
  title, the sidebar's brand, About, Quit, the splash, the first steps, the settings, the console;
- the chain's and its coin's: the network's (`app.info.chainName`, `app.info.coin`; eCash and ECX on the
  eCash networks, Chains and CHN on the Chains networks of `-devnetworks`, which keep their names);
- the networks: eCash mainnet (no badge, the default), eCash betanet, eCash testnet; regtest.

Messages name them with `{product}`, `{chain}` and `{coin}`, which `t()` fills; the catalogs of the
translations are written so (scripts/i18n.mjs: "Bitcoin Core" is `{product}`, "Bitcoin" `{chain}`), and the
host's messages too (webui/i18n.cpp). The product has no logo: its mark is its initial on a tile (Brand.svelte,
and the icon of the window, the tray and the desktop entry, app/scripts/appicon.py). src/test/brand.test.ts
fails if "Chains" or "CHN" shows on an eCash network, or is written into what the sources show.

The Sidechains page has no Nodes tab (nor the Sidechain nodes page and command): managing the nodes of the
sidechains comes with the port of the unified wallet from Chains (user decision 2026-10-23). The host's
`sidechainNodes.*` methods stay for it.

## Tests

- `src/test/ecash_tests.cpp`: parameters, the reset at the retarget boundary and the first retarget after it,
  the magic locktime with CLTV for both values, OP_NOP8 against OP_NOP5 per network (bare, P2SH, P2WSH,
  tapleaf), the repurpose lists per network, the enforcer's rules and the template policy.
- `test/functional/feature_ecash_fork.py`: a node with Bitcoin's rules and one with eCash's (`-testecash
  -testecashfork=288@207fffff`, both `-testpowretarget`) split at the fork height; replay, magic locktime,
  repurpose (`-testrepurposetx`), OP_NOP8, a reorg across the fork, the bip300301 rule.
- `src/test/pow_tests.cpp` (`asert_*`, eCash's tests and Bitcoin Cash Node's aserti3-2d vectors in
  `src/test/data/asert_vectors.json`) and `src/test/headers_sync_chainwork_tests.cpp` (`ecx_asert_headersync`):
  eCash's ASERT. `test/functional/feature_ecash_asert.py` (`-testecash -testecashasert=200`): mining through the
  activation against a Python aserti3-2d, bad-diffbits, a reorg across it, headers presync through it.
- `src/test/transaction_tests.cpp` (`ecash_coinbase_maturity_test`, `ecash_coinbase_maturity_mainnet_params`): eCash's
  coinbase maturity tests. `test/functional/feature_ecash_coinbase_maturity.py` (`-testecash
  -testecashcoinbasematurity=200`): spends at 99/100 before and 100/4031/4032 after the activation, in the mempool
  and in blocks, a node without the rule taking the block it refuses, the wallet, reorgs across both boundaries.
- `test/functional/wallet_ecash_replay.py`: the wallet's defaults, a timelocked coin, the split.
- `src/wallet/test/bip39_tests.cpp` (Trezor's BIP39 vectors, BIP84/86/49/44 derivation vectors) and
  `test/functional/wallet_bip39.py`: recovery phrases.
- `-testecashmagic` (with `-testecash`): the message start and port of eCash's client on regtest (`eca5b134`,
  18644), so that backboned peers with ecash-com/bitcoin on regtest and reads its block files (the lab's
  differential tests against the enforcer; not the default, as `feature_ecash_fork.py` shares one regtest network).
  `-ecashregtest=<betanet|ecash>` implies it (and `-testecash`, eCash's `bcrt` prefix and the build's replay
  nLockTime): `feature_ecash_regtest.py`.
- `test/functional/feature_ecash_bmm_payout.py`: the block that pays a bundle also commits to the BMM request in the
  mempool, whether the template builds the M6 or takes it from the mempool.
- `test/functional/feature_ecash_safety_switch.py` and `ecash_tests/enforcer_safety_*`, `enforcer_message_limits`:
  the activation switch of our safety rules (above).

## The sidechains' eCash branches (2026-10-22)

Each sidechain of Backbone has one current eCash version, a public `block-fabric/backbone-<sidechain>`
repository; the older eCash branches of our repositories are superseded and kept as history only:

| Branch | Superseded by |
|---|---|
| `sidechain-template` `ecash` (83da63a786), `ecash-grpc` (a575f787c2) | `sidechain-template` `ecash-enforcer` (block-fabric/sidechain-template, branch `ecash-enforcer`): both merged into it; it is the eCash template, kept up to date with the template's main |
| `layers` `ecash` (96272d00ce), `ecash-enforcer` (530bd83d79; lab-fixes 2f396b1847) | Flush, block-fabric/backbone-flush (Layers on eCash, renamed Starbase, then Flush) |
| `thunder` `ecash` (a88d848e09, CHN Thunder on eCash) | block-fabric/backbone-thunder, the drop-in for thunder-rust |
| `fastblocks` `ecash-enforcer` | block-fabric/backbone-fastblocks (its `main` continues that branch) |
| BitNames | block-fabric/backbone-bitnames, the drop-in for plain-bitnames |

## Follow-ups

1. eCash main network: Backbone matches the enforcer's master as of `a2ce3fe` (eCash's thresholds 6,048/12,096,
   aggregated deposits, one M1 and one M3 per block), checked again against `da0f124` (2026-11-24: no consensus
   change), and eCash's `ecash-v1.2.0-core32.1` (its `master` unchanged as of 2026-12-06), on Bitcoin Core v32.1
   with the 32.x backports to `68ecd2cd29` (2026-12-01); watch them for later consensus changes. The fork-day
   runbook is in the v0.2.0 release notes.
2. eCash's open pull requests: BIP94 on mainnet from the fork height (PR 4), ASERT (PR 2), a snapshot at
   967,000 (PR 3): follow them if merged.
3. Live validation of the enforcer rules: a shadow run beside the bip300301_enforcer on a server (not this
   PC) on betanet from 967,680, comparing sidechains, CTIPs and bundle votes at every block; the
   differential test against the enforcer on an eCash regtest.
4. Sidechains on eCash: slots that do not collide with LayerTwo Labs' (2 BitNames, 4 BitAssets, 9 zSide);
   their mainchain wiring for `-chain=ecash…` (they look for `chainsd`/`chains-cli` and the Chains ports);
   deposits and BMM against backboned on eCash; the template without the single-payout assumption and with
   constants retuned for 10-minute blocks (audit 2026-10-19 §3); the app's sidechain supervisor (no network
   arguments for the eCash networks yet).
5. Policy constants still Chains' on eCash: `MAX_STANDARD_TX_WEIGHT` (392,000 against Bitcoin's 400,000)
   and `DEFAULT_CLUSTER_SIZE_LIMIT_KVB` (99 against 101). They are compile-time constants (static asserts,
   the cluster limits, the wallet's and the miner's checks), so per-network values are not a small change;
   until then a transaction between 392,000 and 400,000 weight, standard on eCash's node, is not relayed by
   ours (no consensus effect).
6. The split-coins helper above; the `chains:` URI scheme (eCash's Electrum uses `ecx:`); the identifiers that
   keep the old name (the settings file `chains-app.json` in its `Chains` folder, the desktop entry's file and
   window class `chains-app`, the Windows startup link `Chains.lnk`).
7. Renames outside this repository: the GitHub repositories (block-fabric/backbone, block-fabric/backbone-<sidechain>),
   the unified-app supervisor, `~/skydoge/tools/build.sh` users, the release scripts (`chainsd.exe`…), the
   testnet tooling (`chainsd -testnet`), the explorer, the sidechains' mainchain client.
8. The gRPC interface: the live differential tests against the enforcer and the LayerTwo sidechains
   ([ecash-grpc.md](ecash-grpc.md) §10), once running their code is approved.
9. Removal of the Chains networks once nothing uses them: the sidechains' CHN mainchain, the test hub
   (`~/skydoge/testnet`), the CHN releases, the explorer of the CHN test network, Chains' chainparams,
   aserti3, the 800k/400k weights, maturity 360, the Chains drivechain rules (`RULES_CHAINS`) and their tests.
