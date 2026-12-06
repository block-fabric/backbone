// Copyright (c) 2026 The Chains developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <drivechain/miner.h>

#include <consensus/consensus.h>
#include <logging.h>
#include <primitives/block.h>
#include <random.h>
#include <streams.h>
#include <util/fs_helpers.h>

#include <algorithm>
#include <iterator>
#include <limits>

namespace drivechain {

namespace {
//! Version of the file the state is kept in.
constexpr uint32_t MINER_STATE_VERSION{8};
} // namespace

VoteSettings DefaultVoteSettings(ChainType chain)
{
    if (chain == ChainType::ECASH) return {MinerState::UpvoteMode::HANDED, MinerState::AckPolicy::NEW_SLOTS};
    return {MinerState::UpvoteMode::LEADING, MinerState::AckPolicy::ALL};
}

void MinerState::SetChainDefaults(UpvoteMode mode, AckPolicy policy)
{
    LOCK(m_mutex);
    m_chain_upvote_mode = m_upvote_mode = mode;
    m_chain_ack_policy = m_ack_policy = policy;
}

bool MinerState::Load(const fs::path& path)
{
    LOCK(m_mutex);
    m_path = path;
    AutoFile file{fsbridge::fopen(path, "rb")};
    if (file.IsNull()) return true; // nothing saved yet
    try {
        uint32_t version;
        file >> version;
        if (version != MINER_STATE_VERSION && version != 7 && version != 6 && version != 5 && version != 4 && version != 3) throw std::ios_base::failure("unknown version");
        std::vector<std::pair<std::pair<SidechainId, uint256>, CMutableTransaction>> bundles;
        uint64_t bundle_count;
        uint8_t default_vote;
        uint8_t upvote_mode{0};
        bool follow{false};
        if (version == 3) {
            // Acks were by proposal hash alone, in any slot: they are not carried over, since that
            // is the very thing that changed. Proposals of this node are acked again below.
            std::set<uint256> old_acks;
            file >> m_proposals >> old_acks >> m_votes >> default_vote >> follow >> bundle_count;
            m_acks.clear();
            for (const Sidechain& sidechain : m_proposals) m_acks.emplace(sidechain.slot, sidechain.GetHash());
            if (!old_acks.empty()) LogWarning("Acks of sidechain proposals are now by slot: %u acks were dropped, see acksidechain", old_acks.size());
        } else if (version < 7) {
            file >> m_proposals >> m_acks >> m_votes >> default_vote >> follow >> m_latest_bundle >> bundle_count;
        } else {
            file >> m_proposals >> m_acks >> m_votes >> default_vote >> upvote_mode >> m_latest_bundle >> bundle_count;
        }
        if (version < 7) upvote_mode = static_cast<uint8_t>(follow ? UpvoteMode::FOLLOW : UpvoteMode::HANDED);
        m_upvote_mode = upvote_mode <= static_cast<uint8_t>(UpvoteMode::LEADING) ? static_cast<UpvoteMode>(upvote_mode) : UpvoteMode::HANDED;
        m_default_vote = default_vote <= static_cast<uint8_t>(Vote::Type::UPVOTE) ? static_cast<Vote::Type>(default_vote) : Vote::Type::ABSTAIN;
        m_bundles.clear();
        for (uint64_t i{0}; i < bundle_count; ++i) {
            SidechainId slot;
            CMutableTransaction tx;
            // A blind withdrawal has no inputs, and so no witness.
            file >> slot >> TX_NO_WITNESS(tx);
            m_bundles.emplace(std::make_pair(slot, tx.GetHash().ToUint256()), std::move(tx));
        }
        m_bundle_info.clear();
        // (Before version 5 nothing was kept of them: the next Prune finds it out from the chain.)
        if (version >= 5) file >> m_bundle_info;
        m_ack_policy = AckPolicy::NONE;
        if (version >= 6) {
            uint8_t policy;
            file >> policy;
            m_ack_policy = policy <= static_cast<uint8_t>(AckPolicy::ALL) ? static_cast<AckPolicy>(policy) : AckPolicy::NONE;
        }
        m_nacks.clear();
        m_slot_acks.clear();
        if (version >= 7) file >> m_nacks >> m_slot_acks;
        if (version >= 8) {
            // Whether the operator chose them (an RPC, an option): what nobody chose is the network's default.
            file >> m_upvote_mode_chosen >> m_ack_policy_chosen;
        } else {
            // Before version 8 a default was saved as if chosen: the defaults of the time (before
            // version 7, upvote with HANDED and no ack policy; version 7, LEADING and ALL), which nobody
            // could tell from a choice, are taken for defaults, anything else for a choice.
            const bool old_defaults{version < 7 ? m_default_vote == Vote::Type::UPVOTE && m_upvote_mode == UpvoteMode::HANDED && m_ack_policy == AckPolicy::NONE
                                                : m_upvote_mode == UpvoteMode::LEADING || m_ack_policy == AckPolicy::ALL};
            if (version < 7) {
                m_upvote_mode_chosen = m_ack_policy_chosen = !old_defaults;
            } else {
                m_upvote_mode_chosen = m_upvote_mode != UpvoteMode::LEADING;
                m_ack_policy_chosen = m_ack_policy != AckPolicy::ALL;
            }
            if (old_defaults) LogInfo("Drivechain votes: the defaults saved by an older version become those of this network; see getvotepolicy, setdefaultwithdrawalvote and setsidechainackpolicy");
        }
        if (!m_upvote_mode_chosen) m_upvote_mode = m_chain_upvote_mode;
        if (!m_ack_policy_chosen) m_ack_policy = m_chain_ack_policy;
    } catch (const std::exception& e) {
        LogError("Failed to read the drivechain miner state from %s: %s", fs::PathToString(path), e.what());
        m_proposals.clear();
        m_acks.clear();
        m_votes.clear();
        m_bundles.clear();
        m_latest_bundle.clear();
        m_bundle_info.clear();
        m_default_vote = Vote::Type::ABSTAIN;
        m_upvote_mode = UpvoteMode::HANDED;
        m_ack_policy = AckPolicy::NONE;
        // Kept as chosen: the safe settings of a reset, not a network's defaults.
        m_upvote_mode_chosen = m_ack_policy_chosen = true;
        m_nacks.clear();
        m_slot_acks.clear();
        return false;
    }
    return true;
}

void MinerState::Save() const
{
    AssertLockHeld(m_mutex);
    if (m_path.empty()) return;
    const fs::path tmp_path{m_path + ".new"};
    AutoFile file{fsbridge::fopen(tmp_path, "wb")};
    if (file.IsNull()) {
        LogError("Failed to open %s to save the drivechain miner state", fs::PathToString(tmp_path));
        return;
    }
    try {
        file << MINER_STATE_VERSION << m_proposals << m_acks << m_votes << static_cast<uint8_t>(m_default_vote) << static_cast<uint8_t>(m_upvote_mode) << m_latest_bundle << uint64_t{m_bundles.size()};
        for (const auto& [key, tx] : m_bundles) {
            file << key.first << TX_NO_WITNESS(tx);
        }
        file << m_bundle_info << static_cast<uint8_t>(m_ack_policy) << m_nacks << m_slot_acks << m_upvote_mode_chosen << m_ack_policy_chosen;
        if (!file.Commit()) throw std::runtime_error("commit failed");
        if (file.fclose() != 0) throw std::runtime_error("close failed");
        if (!RenameOver(tmp_path, m_path)) throw std::runtime_error("rename failed");
    } catch (const std::exception& e) {
        LogError("Failed to save the drivechain miner state to %s: %s", fs::PathToString(m_path), e.what());
        (void)file.fclose();
    }
}

std::vector<std::pair<SidechainId, uint256>> MinerState::GetAcks() const
{
    LOCK(m_mutex);
    return {m_acks.begin(), m_acks.end()};
}

void MinerState::SetAckPolicy(AckPolicy policy)
{
    LOCK(m_mutex);
    if (m_ack_policy == policy && m_ack_policy_chosen) return;
    m_ack_policy = policy;
    m_ack_policy_chosen = true;
    Save();
}

MinerState::AckPolicy MinerState::GetAckPolicy() const
{
    LOCK(m_mutex);
    return m_ack_policy;
}

void MinerState::SetNack(SidechainId slot, const uint256& proposal_hash, bool nack)
{
    LOCK(m_mutex);
    if (nack) {
        m_nacks.emplace(slot, proposal_hash);
        m_acks.erase({slot, proposal_hash});
    } else {
        m_nacks.erase({slot, proposal_hash});
    }
    Save();
}

std::vector<std::pair<SidechainId, uint256>> MinerState::GetNacks() const
{
    LOCK(m_mutex);
    return {m_nacks.begin(), m_nacks.end()};
}

void MinerState::SetSlotAck(SidechainId slot, std::optional<bool> ack)
{
    LOCK(m_mutex);
    if (ack) {
        m_slot_acks[slot] = *ack;
    } else {
        m_slot_acks.erase(slot);
    }
    Save();
}

std::map<SidechainId, bool> MinerState::GetSlotAcks() const
{
    LOCK(m_mutex);
    return m_slot_acks;
}

bool MinerState::WantsAck(SidechainId slot, const uint256& proposal_hash, bool slot_active) const
{
    LOCK(m_mutex);
    if (m_nacks.contains({slot, proposal_hash})) return false;
    if (m_acks.contains({slot, proposal_hash})) return true;
    if (const auto it{m_slot_acks.find(slot)}; it != m_slot_acks.end()) return it->second;
    return m_ack_policy == AckPolicy::ALL || (m_ack_policy == AckPolicy::NEW_SLOTS && !slot_active);
}

std::map<SidechainId, Vote> MinerState::GetVotes() const
{
    LOCK(m_mutex);
    return m_votes;
}

void MinerState::AddProposal(const Sidechain& sidechain)
{
    LOCK(m_mutex);
    if (std::find(m_proposals.begin(), m_proposals.end(), sidechain) == m_proposals.end()) m_proposals.push_back(sidechain);
    // Whoever proposes a sidechain wants it activated.
    m_acks.emplace(sidechain.slot, sidechain.GetHash());
    Save();
}

bool MinerState::RemoveProposal(const uint256& hash)
{
    LOCK(m_mutex);
    const bool removed{std::erase_if(m_proposals, [&](const Sidechain& s) { return s.GetHash() == hash; }) > 0};
    if (removed) Save();
    return removed;
}

std::vector<Sidechain> MinerState::GetProposals() const
{
    LOCK(m_mutex);
    return m_proposals;
}

void MinerState::SetAck(SidechainId slot, const uint256& proposal_hash, bool ack)
{
    LOCK(m_mutex);
    if (ack) {
        m_acks.emplace(slot, proposal_hash);
        m_nacks.erase({slot, proposal_hash});
    } else {
        m_acks.erase({slot, proposal_hash});
    }
    Save();
}

void MinerState::ClearAcks(const uint256& proposal_hash)
{
    LOCK(m_mutex);
    if (std::erase_if(m_acks, [&](const auto& ack) { return ack.second == proposal_hash; }) > 0) Save();
}

bool MinerState::IsAcked(SidechainId slot, const uint256& proposal_hash) const
{
    LOCK(m_mutex);
    return m_acks.contains({slot, proposal_hash});
}

bool MinerState::Vouch(SidechainId slot, const std::optional<uint256>& hash)
{
    LOCK(m_mutex);
    // A bundle this node was not handed is still the word of the sidechain node: the bundle vouched for before is one
    // its chain gave up. The word is taken (no other bundle is upvoted or proposed; this node abstains until the
    // bundle is handed), and refused, so that the caller hands the bundle.
    const bool handed{!hash || m_bundles.contains({slot, *hash})};
    m_latest_bundle[slot] = hash.value_or(uint256{});
    Save();
    return handed;
}

std::optional<uint256> MinerState::Vouched(SidechainId slot) const
{
    LOCK(m_mutex);
    const auto it{m_latest_bundle.find(slot)};
    if (it == m_latest_bundle.end()) return std::nullopt;
    return it->second;
}

std::optional<uint256> MinerState::AddBundle(SidechainId slot, const CMutableTransaction& blind_tx, std::string& error)
{
    if (!IsBlindWithdrawal(CTransaction{blind_tx})) {
        error = "a withdrawal bundle must be the blind form of a withdrawal: no inputs, output 0 OP_RETURN with the fee (8 bytes, big endian) and no value, then the payouts";
        return std::nullopt;
    }
    const uint256 hash{blind_tx.GetHash().ToUint256()};
    LOCK(m_mutex);
    m_bundles.emplace(std::make_pair(slot, hash), blind_tx);
    m_latest_bundle[slot] = hash;
    Save();
    return hash;
}

std::optional<CMutableTransaction> MinerState::GetBundle(SidechainId slot, const uint256& hash) const
{
    LOCK(m_mutex);
    const auto it{m_bundles.find({slot, hash})};
    if (it == m_bundles.end()) return std::nullopt;
    return it->second;
}

std::vector<std::pair<SidechainId, uint256>> MinerState::GetBundles() const
{
    LOCK(m_mutex);
    std::vector<std::pair<SidechainId, uint256>> bundles;
    for (const auto& [key, tx] : m_bundles) bundles.push_back(key);
    return bundles;
}

void MinerState::SetVote(SidechainId slot, const Vote& vote)
{
    LOCK(m_mutex);
    m_votes[slot] = vote;
    Save();
}

void MinerState::ClearVote(SidechainId slot)
{
    LOCK(m_mutex);
    if (m_votes.erase(slot) > 0) Save();
}

const Bundle* MinerState::LeadingBundle(const std::vector<Bundle>& pending, const std::function<bool(const Bundle&)>& skip)
{
    const Bundle* leader{nullptr};
    for (const Bundle& bundle : pending) {
        if (skip && skip(bundle)) continue;
        // Ties: the lowest hash as shown (hex, most significant byte first).
        const auto lower_hash{[&] {
            return std::lexicographical_compare(std::make_reverse_iterator(bundle.hash.end()), std::make_reverse_iterator(bundle.hash.begin()),
                                                std::make_reverse_iterator(leader->hash.end()), std::make_reverse_iterator(leader->hash.begin()));
        }};
        if (!leader || bundle.score > leader->score || (bundle.score == leader->score && lower_hash())) leader = &bundle;
    }
    return leader;
}

Vote MinerState::ResolveVote(SidechainId slot, const std::vector<Bundle>& pending, VoteReason* reason) const
{
    LOCK(m_mutex);
    VoteReason dummy;
    VoteReason& why{reason ? *reason : dummy};
    const auto is_pending{[&](const uint256& hash) { return std::any_of(pending.begin(), pending.end(), [&](const Bundle& b) { return b.hash == hash; }); }};
    const auto closed{[&](const Bundle& b) EXCLUSIVE_LOCKS_REQUIRED(m_mutex) { return WasClosedLocked(slot, b.hash); }};
    const auto it{m_votes.find(slot)};
    if (it != m_votes.end()) {
        why = VoteReason::OVERRIDE;
        if (it->second.type == Vote::Type::UPVOTE && it->second.bundle.IsNull()) {
            // Upvote the leading bundle of the slot, whatever a sidechain node says.
            Vote vote;
            vote.type = Vote::Type::ABSTAIN;
            if (const Bundle* leader{LeadingBundle(pending, closed)}) {
                vote.type = Vote::Type::UPVOTE;
                vote.bundle = leader->hash;
            }
            return vote;
        }
        // An upvote of a bundle that is not pending (not proposed yet, or no longer pending) is no
        // vote at all: the block abstains. Said so here, so that what listwithdrawalbundles shows is
        // what the blocks cast.
        if (it->second.type == Vote::Type::UPVOTE && !is_pending(it->second.bundle)) {
            Vote abstain;
            abstain.type = Vote::Type::ABSTAIN;
            return abstain;
        }
        return it->second;
    }
    Vote vote;
    vote.type = m_default_vote;
    why = VoteReason::DEFAULT;
    if (m_default_vote != Vote::Type::UPVOTE) return vote;
    // A sidechain node only hands over the bundle its own chain commits to, so
    // having it is the word of a node the operator runs that the bundle is right.
    // Only the last one handed: one handed before is a bundle its chain gave up
    // (after a reorg of the sidechain, say), and votes for it would count
    // against the bundle that replaced it.
    if (const auto latest{m_latest_bundle.find(slot)}; latest != m_latest_bundle.end()) {
        // The sidechain node says its chain has no bundle: whatever is pending for it is a bundle
        // its chain gave up, or one nobody made -- down, so that it fails (idle_expiry_blocks).
        if (latest->second.IsNull()) {
            vote.type = pending.empty() ? Vote::Type::ABSTAIN : Vote::Type::DOWNVOTE;
            why = pending.empty() ? VoteReason::NONE_PENDING : VoteReason::NO_BUNDLE;
            return vote;
        }
        // A bundle the sidechain node vouched for without handing it (Vouch): none is upvoted until it is handed.
        if (!m_bundles.contains({slot, latest->second})) {
            vote.type = Vote::Type::ABSTAIN;
            why = pending.empty() ? VoteReason::NONE_PENDING : VoteReason::MISMATCH;
            return vote;
        }
        // A bundle the chain closed once is not upvoted again, should it be proposed again (once
        // the chain forgot that it failed): the sidechain refunded its withdrawals.
        const bool closed_once{WasClosedLocked(slot, latest->second)};
        if (!closed_once && is_pending(latest->second)) {
            vote.bundle = latest->second;
            why = VoteReason::VERIFIED;
            return vote;
        }
        // Handed but not pending yet (it is proposed in the next block), or no longer pending: the
        // bundles pending are not the one the sidechain node vouches for.
        if (m_bundles.contains({slot, latest->second}) && (!closed_once || m_upvote_mode == UpvoteMode::LEADING)) {
            vote.type = Vote::Type::ABSTAIN;
            why = pending.empty() ? VoteReason::NONE_PENDING : VoteReason::MISMATCH;
            return vote;
        }
    }
    if (m_upvote_mode == UpvoteMode::HANDED) {
        vote.type = Vote::Type::ABSTAIN;
        return vote;
    }
    if (m_upvote_mode == UpvoteMode::LEADING) {
        // No sidechain node spoke for the slot: upvote the leading bundle (Backbone's default),
        // unchecked. One vote per slot per block (M4).
        if (const Bundle* leader{LeadingBundle(pending, closed)}) {
            vote.bundle = leader->hash;
            why = VoteReason::LEADING;
        } else {
            vote.type = Vote::Type::ABSTAIN;
            why = VoteReason::NONE_PENDING;
        }
        return vote;
    }
    // A bundle no sidechain node vouched for to this node, and the operator
    // chose to follow the miners who check it (BIP300 M4 "leading by 50"):
    // upvote the one that leads the next by LEADING_BY_50_MARGIN, so a miner
    // that does not run every sidechain still helps the withdrawals the others back.
    const Bundle* leader{nullptr};
    uint32_t second{0};
    for (const Bundle& bundle : pending) {
        if (!leader || bundle.score > leader->score) {
            if (leader) second = std::max(second, leader->score);
            leader = &bundle;
        } else {
            second = std::max(second, bundle.score);
        }
    }
    if (leader && leader->score >= second + LEADING_BY_50_MARGIN) {
        vote.bundle = leader->hash;
        why = VoteReason::FOLLOW;
    } else {
        vote.type = Vote::Type::ABSTAIN;
        why = VoteReason::NONE_PENDING;
    }
    return vote;
}

void MinerState::SetDefaultVote(Vote::Type type)
{
    LOCK(m_mutex);
    m_default_vote = type;
    Save();
}

void MinerState::SetFollow(bool follow)
{
    SetUpvoteMode(follow ? UpvoteMode::FOLLOW : UpvoteMode::HANDED);
}

bool MinerState::GetFollow() const
{
    LOCK(m_mutex);
    return m_upvote_mode == UpvoteMode::FOLLOW;
}

void MinerState::SetUpvoteMode(UpvoteMode mode)
{
    LOCK(m_mutex);
    m_upvote_mode = mode;
    m_upvote_mode_chosen = true;
    Save();
}

MinerState::UpvoteMode MinerState::GetUpvoteMode() const
{
    LOCK(m_mutex);
    return m_upvote_mode;
}

Vote::Type MinerState::GetDefaultVote() const
{
    LOCK(m_mutex);
    return m_default_vote;
}

void MinerState::Prune(const SidechainDB& scdb, int height, const ClosureLookup& history)
{
    LOCK(m_mutex);
    bool changed{false};
    // A sidechain that activated needs neither proposing nor acking any more; proposed again in its
    // slot it would replace itself, and fail the bundles pending there.
    const auto active{[&](SidechainId slot, const uint256& hash) {
        const Slot* state{scdb.GetSlot(slot)};
        return state && state->sidechain.GetHash() == hash;
    }};
    changed |= std::erase_if(m_proposals, [&](const Sidechain& s) { return active(s.slot, s.GetHash()); }) > 0;
    changed |= std::erase_if(m_acks, [&](const auto& ack) { return active(ack.first, ack.second); }) > 0;
    changed |= std::erase_if(m_nacks, [&](const auto& nack) { return active(nack.first, nack.second); }) > 0;
    // What the chain did with each handed bundle: proposed it, closed it (and when).
    for (const auto& [key, tx] : m_bundles) {
        const auto& [slot, hash]{key};
        BundleInfo info{m_bundle_info[key]};
        if (info.handed < 0) info.handed = height;
        const Slot* state{scdb.GetSlot(slot)};
        const Bundle* pending{nullptr};
        if (state) {
            for (const Bundle& bundle : state->bundles) {
                if (bundle.hash == hash) pending = &bundle;
            }
        }
        // Closed, as the sidechain database remembers it or, once it forgot a failed bundle, as
        // the blocks of the active chain say: those are the record whatever reorg came before.
        std::optional<int> closed;
        if (const auto remembered{scdb.GetClosed(slot, hash)}) {
            closed = remembered->height;
        } else if (history) {
            closed = history(slot, hash);
        }
        if (pending || closed) info.proposed = true;
        // Pending again after it was closed: proposed anew once it was forgotten if the proposal is
        // the later, still closed for this node; otherwise a reorg took the closure back.
        if (pending && closed && pending->height <= *closed) closed.reset();
        info.closed = closed.value_or(-1);
        if (!(info == m_bundle_info[key])) {
            m_bundle_info[key] = info;
            changed = true;
        }
    }
    const auto vouched{[&](SidechainId slot, const uint256& hash) EXCLUSIVE_LOCKS_REQUIRED(m_mutex) {
        const auto latest{m_latest_bundle.find(slot)};
        return latest != m_latest_bundle.end() && latest->second == hash;
    }};
    changed |= std::erase_if(m_bundles, [&](const auto& entry) EXCLUSIVE_LOCKS_REQUIRED(m_mutex) {
        const BundleInfo& info{m_bundle_info.at(entry.first)};
        // Closed deep enough that a reorg is unlikely to reopen it.
        if (info.closed >= 0) return height - info.closed >= PRUNE_DEPTH;
        // Handed long ago, never proposed, and the sidechain node moved on to another one.
        return !info.proposed && height - info.handed >= UNPROPOSED_EXPIRY && !vouched(entry.first.first, entry.first.second);
    }) > 0;
    std::erase_if(m_bundle_info, [&](const auto& entry) EXCLUSIVE_LOCKS_REQUIRED(m_mutex) { return !m_bundles.contains(entry.first); });
    // The word of the sidechain node stays until the chain closed its bundle PRUNE_DEPTH blocks ago: a handed bundle is
    // dropped above then, and one it vouched for without handing it (Vouch) is never in m_bundles. (A null bundle is the
    // word that the sidechain has none: it stays.)
    changed |= std::erase_if(m_latest_bundle, [&](const auto& entry) EXCLUSIVE_LOCKS_REQUIRED(m_mutex) {
        const auto& [slot, hash]{entry};
        if (hash.IsNull() || m_bundles.contains({slot, hash})) return false;
        std::optional<int> closed;
        if (const auto remembered{scdb.GetClosed(slot, hash)}) {
            closed = remembered->height;
        } else if (history) {
            closed = history(slot, hash);
        }
        return closed && height - *closed >= PRUNE_DEPTH;
    }) > 0;
    if (changed) Save();
}

bool MinerState::WasClosedLocked(SidechainId slot, const uint256& hash) const
{
    AssertLockHeld(m_mutex);
    const auto it{m_bundle_info.find({slot, hash})};
    return it != m_bundle_info.end() && it->second.closed >= 0;
}

bool MinerState::WasClosed(SidechainId slot, const uint256& hash) const
{
    LOCK(m_mutex);
    return WasClosedLocked(slot, hash);
}

BlockAdditions MinerState::CreateBlockAdditions(const SidechainDB& scdb, const Consensus::DrivechainParams& params,
                                                const uint256& prev_block_hash, const std::vector<CTransactionRef>& txs,
                                                int height) const
{
    BlockAdditions additions;
    const auto add_message = [&](const CScript& script) { additions.coinbase_outputs.emplace_back(0, script); };
    // Below the activation height there are no drivechain rules, and nothing to add.
    if (height >= 0 && height < params.activation_height) return additions;
    const bool enforcer{params.EnforcerRules()};
    // The height whose rules apply (those with an activation height); unknown (negative), the latest ones.
    const int rules_height{height >= 0 ? height : std::numeric_limits<int>::max()};
    const bool safety_active{params.SafetyActive(rules_height)};
    // Enforcer's rules: a bundle paid out before (proposed again since), or one pending when another bundle
    // of its sidechain was paid out (a copy a reorg of the sidechain left behind, with the same withdrawals),
    // is one consensus would still pay; this node never helps it (Chains' single payout and closed bundle
    // memory, as policy).
    const auto dead{[&](SidechainId slot, const Bundle& bundle) {
        if (!enforcer) return false;
        if (scdb.WasPaid(slot, bundle.hash) == true) return true;
        const auto last_payout{scdb.LastPayoutHeight(slot)};
        return last_payout && bundle.height <= *last_payout;
    }};

    // M1: one proposal per block.
    for (const Sidechain& sidechain : GetProposals()) {
        if (!sidechain.IsValid(params.max_sidechains)) continue;
        if (scdb.GetProposal(sidechain.slot, sidechain.GetHash())) continue;
        if (const Slot* slot{scdb.GetSlot(sidechain.slot)}; slot && slot->sidechain == sidechain) continue;
        add_message(ProposalScript(sidechain));
        break;
    }

    // M2: one ack per slot.
    std::set<SidechainId> acked_slots;
    for (const Proposal& proposal : scdb.GetProposals()) {
        const uint256& hash{proposal.hash};
        if (!WantsAck(proposal.sidechain.slot, hash, scdb.IsActive(proposal.sidechain.slot))) continue;
        // Never ack the sidechain a slot already has: it would replace itself.
        if (const Slot* slot{scdb.GetSlot(proposal.sidechain.slot)}; slot && slot->sidechain.GetHash() == hash) continue;
        if (!acked_slots.insert(proposal.sidechain.slot).second) continue;
        add_message(AckScript(proposal.sidechain.slot, hash));
    }

    // M4: votes, one entry per active sidechain.
    std::vector<uint16_t> votes;
    bool any_vote{false};
    std::map<SidechainId, Vote> block_votes;
    for (const auto& [slot, bundles] : scdb.GetPendingBundles()) {
        Vote vote{ResolveVote(slot, bundles)};
        if (vote.type == Vote::Type::UPVOTE) {
            const auto target{std::find_if(bundles.begin(), bundles.end(), [&](const Bundle& b) { return b.hash == vote.bundle; })};
            if (target != bundles.end() && (dead(slot, *target) || (enforcer && target->score >= SidechainDB::ENFORCER_MAX_SCORE))) vote.type = Vote::Type::ABSTAIN;
        }
        uint16_t entry{VOTE_ABSTAIN};
        if (vote.type == Vote::Type::DOWNVOTE) {
            entry = VOTE_DOWNVOTE;
        } else if (vote.type == Vote::Type::UPVOTE) {
            for (size_t i{0}; i < bundles.size(); ++i) {
                if (bundles[i].hash == vote.bundle) entry = static_cast<uint16_t>(i);
            }
        }
        votes.push_back(entry);
        if (entry != VOTE_ABSTAIN) {
            any_vote = true;
            block_votes[slot] = vote;
        }
    }
    // A block without a vote message abstains on every sidechain.
    std::optional<CScript> vote_script;
    if (any_vote) vote_script = VoteScript(MakeVoteMessage(votes));

    // M3: bundles this node knows about and the chain does not; from single_m1_m3_height, one in all.
    const auto proposable{[&](SidechainId slot, const uint256& hash) {
        const Slot* state{scdb.GetSlot(slot)};
        if (!state) return false;
        // Only the bundle the sidechain node vouches for, if it said: one handed before is one its
        // chain gave up.
        if (const auto vouched{Vouched(slot)}; vouched && *vouched != hash) return false;
        if (scdb.IsClosed(slot, hash) || WasClosed(slot, hash)) return false;
        if (std::any_of(state->bundles.begin(), state->bundles.end(), [&](const Bundle& b) { return b.hash == hash; })) return false;
        // Enforcer's rules: no queue cap in consensus, nor a bundle pushed out; as policy, no bundle to a full queue.
        if (enforcer && state->bundles.size() >= params.max_pending_bundles) return false;
        if (state->bundles.size() >= params.max_pending_bundles) {
            // The block's votes count before its new bundles: the queue makes room only if its
            // weakest bundle is still weak enough after this node's own vote.
            std::vector<Bundle> after_votes{state->bundles};
            if (const auto vote{block_votes.find(slot)}; vote != block_votes.end() && vote->second.type != Vote::Type::ABSTAIN) {
                for (Bundle& bundle : after_votes) {
                    if (vote->second.type == Vote::Type::UPVOTE && bundle.hash == vote->second.bundle) {
                        ++bundle.score;
                    } else if (bundle.score > 0) {
                        --bundle.score;
                    }
                }
            }
            const auto weakest{SidechainDB::WeakestBundle(after_votes)};
            if (weakest == after_votes.end() || weakest->score > NEW_BUNDLE_SCORE) return false;
        }
        return true;
    }};
    const std::vector<std::pair<SidechainId, uint256>> handed{GetBundles()};
    if (!params.SingleM1M3(rules_height)) {
        // One per slot.
        std::set<SidechainId> proposed_slots;
        for (const auto& [slot, hash] : handed) {
            if (proposed_slots.contains(slot) || !proposable(slot, hash)) continue;
            add_message(BundleScript(slot, hash));
            proposed_slots.insert(slot);
        }
    } else {
        // One in all, as the enforcer's block producer chooses it (select_bundle_proposal, b0fe8f9): of the sidechain
        // that has waited longest for a new proposal, since the proposal of its latest pending bundle of those
        // handed to this node or, with none pending, since its activation; between those that waited as long, at
        // random (no slot is preferred). Within a slot, the bundle the sidechain node vouches for (the newest it
        // handed), as before.
        std::map<SidechainId, uint256> first;
        for (const auto& [slot, hash] : handed) {
            if (!first.contains(slot) && proposable(slot, hash)) first.emplace(slot, hash);
        }
        std::vector<std::pair<SidechainId, uint256>> longest;
        int32_t longest_since{std::numeric_limits<int32_t>::max()};
        for (const auto& [slot, hash] : first) {
            const Slot* state{scdb.GetSlot(slot)};
            int32_t since{-1};
            for (const Bundle& bundle : state->bundles) {
                if (std::find(handed.begin(), handed.end(), std::make_pair(slot, bundle.hash)) != handed.end()) since = std::max(since, bundle.height);
            }
            if (since < 0) since = std::max(state->activation_height, 0);
            if (since < longest_since) {
                longest_since = since;
                longest.clear();
            }
            if (since == longest_since) longest.emplace_back(slot, hash);
        }
        if (!longest.empty()) {
            const auto& [slot, hash]{longest.size() == 1 ? longest.front() : longest[FastRandomContext{}.randrange(longest.size())]};
            add_message(BundleScript(slot, hash));
        }
    }
    if (vote_script) {
        if (enforcer) {
            // First: the enforcer reads the messages in order, and the votes refer to the bundles before the block.
            additions.coinbase_outputs.emplace(additions.coinbase_outputs.begin(), 0, *vote_script);
        } else {
            add_message(*vote_script);
        }
    }

    // Follow the escrow outputs through the transactions of the block: a
    // withdrawal spends the escrow output as the deposits of the block leave it.
    // From the sidechains as the coinbase leaves them, as consensus reads the block: its votes count (a bundle they
    // give the score is paid in this block), and bundles out of time have failed. Only the sidechains (not the
    // proposals and closed bundles, which withdrawals do not touch).
    const SidechainDB coinbase_state{height >= 0 ? StateAfterCoinbase(scdb, params, additions.coinbase_outputs, height) : scdb};
    std::set<SidechainId> slots;
    for (const auto& [slot, state] : coinbase_state.GetSlots()) slots.insert(slot);
    SidechainDB after{coinbase_state.Subset(slots)};
    SidechainDB::EscrowOutputs escrow_outputs{after.GetEscrowOutputs()};
    BlockUndo undo;
    std::string reject_reason;
    std::set<SidechainId> bmm_accepted;
    // The sidechains the transactions already pay a bundle of (a withdrawal from the mempool).
    std::set<SidechainId> paid_slots;
    for (const CTransactionRef& tx : txs) {
        // M7: accept the BMM requests in the block.
        for (const BmmRequest& request : GetBmmRequests(*tx)) {
            if (request.slot >= params.max_sidechains || request.prev_main_block_hash != prev_block_hash) continue;
            if (!bmm_accepted.insert(request.slot).second) continue;
            add_message(BmmAcceptScript(request.slot, request.side_block_hash));
        }
        // The mempool only holds transactions that pass this, withdrawals of bundles with the work score included.
        std::optional<Deposit> change;
        if (after.ConnectTx(*tx, params, escrow_outputs, undo, &change, reject_reason, rules_height) && change && !change->bundle.IsNull()) {
            paid_slots.insert(change->slot);
        }
    }

    // M6: pay out the bundles that have the work score.
    for (const auto& [slot, state] : scdb.GetSlots()) {
        // One bundle per sidechain per block (the policy of a single payout, which consensus on the eCash networks
        // does not have before the safety rules): none of its own where the block pays one from the mempool.
        bool paid{paid_slots.contains(slot)};
        for (const Bundle& bundle : state.bundles) {
            if (enforcer) {
                // The votes of the block count before its transactions, and bundles out of time fail before them.
                uint32_t score{bundle.score};
                if (const auto vote{block_votes.find(slot)}; vote != block_votes.end()) {
                    if (vote->second.type == Vote::Type::UPVOTE && vote->second.bundle == bundle.hash) {
                        ++score;
                    } else if (score > 0) {
                        --score;
                    }
                }
                if (score <= static_cast<uint32_t>(params.bundle_threshold)) continue;
                if (height >= 0 && height - bundle.height > params.bundle_max_age) continue;
                if (dead(slot, bundle)) continue;
                // With the safety rules, a bundle this block does not upvote and that went too long
                // without an upvote fails before the block's transactions (upvote expiry).
                if (safety_active && height >= 0) {
                    const auto vote{block_votes.find(slot)};
                    const bool upvoted{vote != block_votes.end() && vote->second.type == Vote::Type::UPVOTE && vote->second.bundle == bundle.hash};
                    if (!upvoted && height - bundle.height >= params.upvote_expiry_blocks &&
                        int64_t{height} - bundle.last_upvote >= params.upvote_expiry_blocks) continue;
                }
            } else if (bundle.score < static_cast<uint32_t>(params.withdrawal_min_score)) continue;
            additions.payable_bundles[slot].insert(bundle.hash);
            // One withdrawal per sidechain per block: the next one needs the new escrow output.
            if (paid) continue;
            const auto blind_tx{GetBundle(slot, bundle.hash)};
            if (!blind_tx) continue;
            const Slot* current{after.GetSlot(slot)};
            if (!current || !current->has_ctip) continue;

            CAmount fee{0};
            auto mtx{CompleteWithdrawal(CTransaction{*blind_tx}, slot, current->ctip, &fee)};
            if (!mtx) continue;
            const CTransactionRef tx{MakeTransactionRef(std::move(*mtx))};
            // A withdrawal the block already has from the mempool fails here, the bundle being paid.
            if (!after.ConnectTx(*tx, params, escrow_outputs, undo, nullptr, reject_reason, rules_height)) continue;
            additions.withdrawals.push_back(tx);
            additions.withdrawal_fees.push_back(fee);
            paid = true;
        }
    }

    return additions;
}

SidechainDB StateAfterCoinbase(const SidechainDB& scdb, const Consensus::DrivechainParams& params,
                               const std::vector<CTxOut>& coinbase_outputs, int height)
{
    SidechainDB after{scdb};
    if (height < params.activation_height) return after;
    // A block of the coinbase alone, which the drivechain rules read as any other.
    CMutableTransaction coinbase;
    coinbase.vin.resize(1);
    coinbase.vin[0].prevout.SetNull();
    coinbase.vout.emplace_back(0, CScript() << OP_TRUE);
    coinbase.vout.insert(coinbase.vout.end(), coinbase_outputs.begin(), coinbase_outputs.end());
    CBlock block;
    block.hashPrevBlock = scdb.GetBlockHash();
    block.vtx.push_back(MakeTransactionRef(std::move(coinbase)));
    BlockUndo undo;
    std::string reject_reason;
    if (!after.ConnectBlock(block, height, params, undo, nullptr, reject_reason)) {
        LogWarning("The coinbase messages of the block template do not pass the drivechain rules (%s)", reject_reason);
        return scdb;
    }
    return after;
}

std::vector<CTransactionRef> BlockConsolidations(const SidechainDB& scdb, const Consensus::DrivechainParams& params,
                                                 const std::vector<CTransactionRef>& txs, int height)
{
    std::vector<CTransactionRef> consolidations;
    if (!params.AggregatedDeposits(height)) return consolidations;
    std::set<SidechainId> slots;
    for (const auto& [slot, state] : scdb.GetSlots()) slots.insert(slot);
    SidechainDB after{scdb.Subset(slots)};
    SidechainDB::EscrowOutputs escrow_outputs{after.GetEscrowOutputs()};
    BlockUndo undo;
    std::string reject_reason;
    // The treasury outputs as the block leaves them.
    for (const CTransactionRef& tx : txs) (void)after.ConnectTx(*tx, params, escrow_outputs, undo, nullptr, reject_reason, height);
    if (escrow_outputs.unconsolidated.empty()) return consolidations;
    std::vector<PendingTreasury> pending;
    for (const auto& [slot, state] : after.GetSlots()) {
        std::vector<Ctip> unconsolidated{escrow_outputs.Unconsolidated(slot)};
        // A deposit is left unconsolidated only where there is a Ctip.
        if (unconsolidated.empty() || !state.has_ctip) continue;
        pending.push_back({slot, state.ctip, std::move(unconsolidated)});
    }
    // One treasury output per transaction under the message limits.
    std::vector<std::vector<PendingTreasury>> batches;
    if (params.LimitsActive(height)) {
        for (PendingTreasury& treasury : pending) batches.push_back({std::move(treasury)});
    } else {
        batches.push_back(std::move(pending));
    }
    for (const std::vector<PendingTreasury>& batch : batches) {
        const CTransactionRef tx{MakeTransactionRef(ConsolidationTx(batch))};
        if (!after.ConnectTx(*tx, params, escrow_outputs, undo, nullptr, reject_reason, height)) {
            LogWarning("The consolidation of the deposits of the block does not pass the drivechain rules (%s)", reject_reason);
            return {};
        }
        consolidations.push_back(tx);
    }
    return consolidations;
}

int64_t ConsolidationWeight(size_t n_treasuries)
{
    // Version and lock time; the input and output counts, with room for more than one byte; per treasury two inputs
    // (outpoint, empty script, sequence) and an output (value, script length, OP_DRIVECHAIN <slot> OP_TRUE). No witness.
    constexpr int64_t VERSION_AND_LOCKTIME{4 + 4};
    constexpr int64_t COUNTS{2 * (1 + 4)};
    constexpr int64_t INPUT{36 + 1 + 4};
    constexpr int64_t TREASURY_OUTPUT{8 + 1 + 4};
    return (VERSION_AND_LOCKTIME + COUNTS + static_cast<int64_t>(n_treasuries) * (2 * INPUT + TREASURY_OUTPUT)) * WITNESS_SCALE_FACTOR;
}

} // namespace drivechain
