#include "game/spells/AnimKits.h"

#include <algorithm>
#include <tuple>
#include <vector>
#include "game/data/Tables.h"
#include "game/data/db2/AnimationRows.h"

AnimKits::Segments AnimKits::Of(uint32_t animKitId) {
    static std::vector<const AnimKitSegmentRow*> s_segments;
    static const AnimKitSegmentRow* s_madeFor = nullptr;
    const std::span<const AnimKitSegmentRow> rows = g_table<AnimKitSegmentRow>.Rows();

    if (s_madeFor != rows.data()) {
        s_madeFor = rows.data();
        s_segments.clear();
        s_segments.reserve(rows.size());

        for (const AnimKitSegmentRow& row : rows) {
            s_segments.push_back(&row);
        }

        std::sort(s_segments.begin(), s_segments.end(),
            [](const AnimKitSegmentRow* left, const AnimKitSegmentRow* right) { return std::tie(left->kitId, left->orderIndex, left->id) < std::tie(right->kitId, right->orderIndex, right->id); });
    }

    if (!animKitId) {
        return {};
    }

    const auto first = std::lower_bound(s_segments.begin(), s_segments.end(), animKitId, [](const AnimKitSegmentRow* row, uint32_t id) { return row->kitId < id; });
    const auto last = std::find_if(first, s_segments.end(), [&](const AnimKitSegmentRow* row) { return row->kitId != animKitId; });
    return { s_segments.data() + (first - s_segments.begin()), static_cast<size_t>(last - first) };
}

const AnimKitSegmentRow* AnimKits::After(const AnimKitSegmentRow& segment, Segments segments) {
    for (const AnimKitSegmentRow* next : segments) {
        if (next->orderIndex > segment.orderIndex && next->startCondition == AnimKitSegmentRow::START_AFTER_SEGMENT && next->startConditionParam == segment.orderIndex) {
            return next;
        }
    }

    return nullptr;
}

const AnimKitSegmentRow* AnimKits::LoopOf(const AnimKitSegmentRow& segment, Segments segments) {
    const auto loop = std::find_if(segments.begin(), segments.end(), [&](const AnimKitSegmentRow* row) { return static_cast<int32_t>(row->orderIndex) == segment.loopToSegment; });
    return segment.loopToSegment != AnimKitSegmentRow::NO_SEGMENT && loop != segments.end() ? *loop : nullptr;
}

bool AnimKits::Rests(const AnimKitSegmentRow& segment, Segments segments) {
    const bool ends = segment.endCondition != AnimKitSegmentRow::END_WITH_KIT && segment.endCondition <= AnimKitSegmentRow::END_AFTER_START_OF;
    return !ends || (!After(segment, segments) && LoopOf(segment, segments) == &segment);
}

AnimKits::Path AnimKits::PathOf(Segments segments) {
    Path path;

    // Each comes later in the order than the one before: the way has an end.
    for (const AnimKitSegmentRow* next = segments.empty() ? nullptr : segments[0]; next; next = path.rests ? nullptr : After(*next, segments)) {
        path.last = next;
        path.count++;
        path.rests = Rests(*next, segments);
    }

    const AnimKitSegmentRow* const after = path.rests ? After(*path.last, segments) : nullptr;
    path.closing = after && path.last->endCondition == AnimKitSegmentRow::END_WITH_KIT ? after : nullptr;
    path.cut = after && !path.closing;
    path.beside = std::any_of(segments.begin(), segments.end(), [&](const AnimKitSegmentRow* row) { return row != segments[0] && row->startCondition != AnimKitSegmentRow::START_AFTER_SEGMENT; });
    return path;
}
