#include "engine/casc/download/PieceTable.h"

namespace Casc {

namespace {

/// A power of two.
constexpr size_t FIRST_SLOTS = 1024;

} // namespace

PieceTable::PieceTable() {
    this->m_all.push_back(std::make_unique<Slots>(FIRST_SLOTS));
    this->m_slots.store(this->m_all.back().get(), std::memory_order_release);
}

const Piece* PieceTable::Find(const PieceId& id) const {
    const Slots& slots = *this->m_slots.load(std::memory_order_acquire);

    // At least a quarter of the slots is empty: this ends.
    for (size_t at = PieceIdHash()(id) & slots.mask;; at = (at + 1) & slots.mask) {
        const Piece* const piece = slots.pieces[at].load(std::memory_order_acquire);

        if (!piece) {
            return nullptr;
        }

        if (piece->id == id) {
            return piece->isDropped.load(std::memory_order_acquire) ? nullptr : piece;
        }
    }
}

void PieceTable::PutIn(Slots& slots, const Piece& piece, size_t& count) {
    size_t at = PieceIdHash()(piece.id) & slots.mask;

    for (const Piece* there = nullptr; (there = slots.pieces[at].load(std::memory_order_relaxed)) && there->id != piece.id;) {
        at = (at + 1) & slots.mask;
    }

    count += !slots.pieces[at].load(std::memory_order_relaxed);
    slots.pieces[at].store(&piece, std::memory_order_release);
}

void PieceTable::Grow() {
    const Slots& old = *this->m_all.back();
    auto grown = std::make_unique<Slots>(old.pieces.size() * 2);
    this->m_count = 0;

    for (const std::atomic<const Piece*>& slot : old.pieces) {
        if (const Piece* const piece = slot.load(std::memory_order_relaxed); piece && !piece->isDropped) {
            PutIn(*grown, *piece, this->m_count);
        }
    }

    this->m_all.push_back(std::move(grown));
    this->m_slots.store(this->m_all.back().get(), std::memory_order_release);
}

void PieceTable::Put(const Piece& piece) {
    if ((this->m_count + 1) * 4 > this->m_all.back()->pieces.size() * 3) {
        this->Grow();
    }

    PutIn(*this->m_all.back(), piece, this->m_count);
}

} // namespace Casc
