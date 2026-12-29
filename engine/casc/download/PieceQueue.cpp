#include "engine/casc/download/PieceQueue.h"

namespace Casc {

/// So many pieces of a group are let in at once, when less than half of them are left.
static constexpr uint32_t MOST_ADMITTED = 1024;

bool PieceQueue::ByPlace::operator()(const Entry& a, const Entry& b) const {
    const auto place = [](const Entry& entry) { return std::tie(entry.piece->id.kind, entry.piece->archive, entry.piece->offset, entry.piece->id, entry.group->m_order); };
    return place(a) < place(b);
}

PieceQueue::Turn PieceQueue::TurnOf(const FileGroup& group) {
    return { group.m_rank, !group.m_isAwaited, group.m_order };
}

bool PieceQueue::IsBefore(const FileGroup& a, const FileGroup& b) {
    return TurnOf(a) < TurnOf(b);
}

void PieceQueue::Add(FileGroup& group) {
    group.m_order = ++this->m_order;
    group.m_rank = group.m_priority;
    this->Admit(group);
    this->TakeTurn(group);
}

void PieceQueue::Remove(FileGroup& group) {
    this->LeaveTurn(group);

    for (; group.m_first < group.m_next; group.m_first++) {
        this->m_places.erase({ &group.m_missing[group.m_first], &group });
    }

    // Nothing of it comes in any more.
    group.m_first = group.m_next = group.m_missing.size();
    group.m_waiting = 0;
}

void PieceQueue::Rank(FileGroup& group) {
    if (group.m_waiting) {
        this->LeaveTurn(group);
        group.m_rank = group.m_priority;
        this->TakeTurn(group);
    }
}

void PieceQueue::Clear() {
    this->m_places.clear();
    this->m_turns = {};
}

FileGroup* PieceQueue::GetFirst(bool isLarge) const {
    const std::map<Turn, FileGroup*>& turns = this->m_turns[isLarge];
    return turns.empty() ? nullptr : turns.begin()->second;
}

PieceQueue::Places::const_iterator PieceQueue::Find(FileGroup& group) const {
    return this->m_places.find({ &group.m_missing[group.m_first], &group });
}

void PieceQueue::Take(const Entry& entry) {
    FileGroup& group = *entry.group;
    this->LeaveTurn(group);
    this->m_places.erase(entry);
    group.m_waiting--;
    this->Admit(group);

    while (group.m_first < group.m_next && !this->m_places.contains({ &group.m_missing[group.m_first], &group })) {
        group.m_first++;
    }

    this->TakeTurn(group);
}

void PieceQueue::Admit(FileGroup& group) {
    if (group.m_waiting >= MOST_ADMITTED / 2) {
        return;
    }

    for (; group.m_waiting < MOST_ADMITTED && group.m_next < group.m_missing.size(); group.m_next++) {
        this->m_places.insert({ &group.m_missing[group.m_next], &group });
        group.m_waiting++;
    }
}

void PieceQueue::LeaveTurn(FileGroup& group) {
    if (group.m_waiting) {
        this->m_turns[group.m_isLarge].erase(TurnOf(group));
    }
}

void PieceQueue::TakeTurn(FileGroup& group) {
    if (group.m_waiting) {
        const uint32_t size = group.m_missing[group.m_first].size;
        group.m_isLarge = !size || size > SMALL;
        this->m_turns[group.m_isLarge].emplace(TurnOf(group), &group);
    }
}

} // namespace Casc
