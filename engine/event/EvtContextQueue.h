#pragma once

#include <cstddef>
#include <cstdint>
#include "engine/event/EvtInt.h"

class EvtContextQueue : public TSPriorityQueue<EvtContext, &EvtContext::m_schedNextWakeTime> {
};
