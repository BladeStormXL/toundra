#include "game/entities/effects/MissileMotions.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include "game/data/Tables.h"
#include "game/data/db2/MissileRows.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/records/SpellMissileMotionRec.h"
#include "game/entities/effects/SimpleScript.h"

static const char* s_arguments[] = {
    "progress", "time", "missileIndex", "missileCount", "distanceToFirePos", "distanceToImpactPos", "startDistance", "totalDistance", "rand1", "rand2", "rand3", "spellID",
    "launchProgress", "totalProgress", "travelDirection", nullptr
};

static const char* s_results[] = {
    "transAngle", "transMag", "transRight", "transFront", "transUp", "modelYaw", "modelPitch", "modelRoll", "speedAbs", "speedScalar", "speedOffset", "scale",
    "faceImpactPos", "out_speedScale", "colorA", nullptr
};

static_assert(std::size(s_arguments) == MissileMotions::NUM_ARGUMENTS + 1 && std::size(s_results) == MissileMotions::NUM_RESULTS + 1);

bool MissileMotions::Find(int32_t motionId, Motion* motion) {
    if (const MissileMotionRow* newer = motionId > 0 ? g_table<MissileMotionRow>.Find(static_cast<uint32_t>(motionId)) : nullptr) {
        // The number of a damaged row could ask for millions: the most of the data at hand is 60.
        *motion = { newer->name, newer->script, static_cast<int32_t>(std::clamp(newer->missileCount, 1u, 255u)), true };
        return true;
    }

    if (const SpellMissileMotionRec* stock = g_spellMissileMotionDB.GetRecord(motionId)) {
        *motion = { stock->m_name, stock->m_scriptBody, std::max(stock->m_missileCount, 1) };
        return true;
    }

    return false;
}

int32_t MissileMotions::CountOf(int32_t motionId) {
    Motion motion;
    return Find(motionId, &motion) ? motion.missileCount : 1;
}

uint32_t MissileMotions::FunctionOf(int32_t motionId) {
    CSimpleScriptManager* scripts = CSimpleScriptManager::GetInstance();
    uint32_t function = scripts->FindFunction(motionId);

    if (function == NO_FUNCTION) {
        Motion motion;

        if (!Find(motionId, &motion)) {
            return NO_FUNCTION;
        }

        SimpleScriptFunctionDesc desc = {};
        desc.m_name = motion.name;
        desc.m_args = s_arguments;
        desc.m_body = motion.script;
        desc.m_returns = s_results;
        desc.m_returnsFromOne = 1u << COLOR_A | (motion.isNewer ? 1u << SCALE : 0u);
        function = scripts->CreateFunction(motionId, desc);
    }

    return scripts->IsBroken(function) ? NO_FUNCTION : function;
}

bool MissileMotions::Run(uint32_t function, const double (&arguments)[NUM_ARGUMENTS], double (&results)[NUM_RESULTS]) {
    double given[NUM_ARGUMENTS];
    std::copy(std::begin(arguments), std::end(arguments), given);
    const SimpleScriptIO input = { NUM_ARGUMENTS, NUM_ARGUMENTS, given, 0, 0, 0, nullptr };
    SimpleScriptIO output = { NUM_RESULTS, 0, results, 0, 0, 0, nullptr };
    CSimpleScriptManager* scripts = CSimpleScriptManager::GetInstance();

    if (!scripts->CallFunction(function, input, output)) {
        return false;
    }

    for (uint32_t i = 0; i < NUM_RESULTS; i++) {
        if (!std::isfinite(results[i])) {
            results[i] = scripts->StartOf(function, i);
            scripts->TellOnce(function, "it gives a number that is not finite, which counts for nothing");
        }
    }

    return true;
}

float MissileMotions::SizeOf(const double (&results)[NUM_RESULTS], bool isNewer) {
    const double scale = results[SCALE];

    if (scale < 0.0 || (scale == 0.0 && !isNewer)) {
        return 1.0f;
    }

    return std::max(static_cast<float>(scale), 0.01f);
}

bool MissileMotions::SpeedOf(const double (&results)[NUM_RESULTS], float base, float* speed) {
    bool gives = false;

    if (results[SPEED_ABS] > 0.0) {
        *speed = static_cast<float>(results[SPEED_ABS]);
        gives = true;
    }

    for (const Result scalar : { SPEED_SCALAR, OUT_SPEED_SCALE }) {
        if (results[scalar] > 0.0) {
            *speed = static_cast<float>(results[scalar] * base);
            gives = true;
        }
    }

    if (results[SPEED_OFFSET] != 0.0) {
        *speed = std::max(static_cast<float>(results[SPEED_OFFSET] + base), 0.01f);
        gives = true;
    }

    return gives;
}

float MissileMotions::LongestFlight(uint32_t expected) {
    return std::max(static_cast<float>(expected) * 12.0f, 10000.0f);
}

float MissileMotions::DoneOf(uint32_t flown, float ahead, uint32_t expected, bool isNewer) {
    if (isNewer && static_cast<float>(flown) >= LongestFlight(expected)) {
        return 1.0f;
    }

    return std::min(1.0f, (static_cast<float>(flown) + ahead) / static_cast<float>(expected));
}
