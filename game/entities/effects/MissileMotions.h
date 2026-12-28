#pragma once

#include <cstdint>

/**
 * The motions of missiles: a script for each, which says at every frame where the missile is beside its straight way.
 *
 * A motion is looked for in the newer table first, then in the 3.3.5 one, for the missiles of the newer visuals and for
 * those of the 3.3.5 ones: a row of the newer table is taken whole, and nothing is written into the other. Without the
 * newer file each motion is the one of the 3.3.5 file.
 *
 * A newer script reads and sets the names of a 3.3.5 one, and a few more. Those whose meaning the scripts show are
 * there:
 *
 *     launchProgress   how much of the wait before the flight is over. The client has no such wait: 1
 *     totalProgress    the same for the wait and the flight together: the progress of the flight
 *     travelDirection  below 0 for a missile that comes back to its caster. None of the client does: 1
 *     faceImpactPos    not 0: the model faces the place of the impact; 0: the way it goes, as in 3.3.5
 *     out_speedScale   as speedScalar
 *     colorA           the opacity of the model, 1 until the script sets it
 *
 * Two names of a 3.3.5 script follow another rule in a row of the newer table; one of the 3.3.5 table keeps its own:
 *
 *     scale            1 until the script sets it, since some add to it; 0 is the smallest size. In 3.3.5: 0 until
 *                      the script sets it, and 0 changes nothing. A number below 0 changes nothing in both
 *     the speeds       count for the frame that sets them. In 3.3.5 the last one stays
 *
 * The others a script may set are names of its own for the client, and do nothing: colorR, colorG and colorB,
 * rollOrder, pitchOrder and yawOrder, launchDelay, minimumDuration and minimumDurationAsLaunchDelay.
 *
 * modelScale does nothing either. The five scripts at hand that set it use it as a size and nothing else: one is 0.8,
 * two grow from 1 and two swell from 0.25 to 1 and back. None of them sets scale: their models keep the size of their
 * row. How it differs from scale is not known.
 *
 * A script that does not compile, raises an error or runs without end is said once in the console and is not run
 * again: its missiles fly straight. A number that is not finite counts for nothing at that frame, as in 3.3.5, and is
 * said once.
 */
namespace MissileMotions {

/// What a script reads, in the order of the 3.3.5 client, then what newer ones read.
enum Argument : uint32_t {
    PROGRESS,
    TIME,
    MISSILE_INDEX,
    MISSILE_COUNT,
    DISTANCE_TO_FIRE_POS,
    DISTANCE_TO_IMPACT_POS,
    START_DISTANCE,
    TOTAL_DISTANCE,
    RAND_1,
    RAND_2,
    RAND_3,
    SPELL_ID,
    LAUNCH_PROGRESS,
    TOTAL_PROGRESS,
    TRAVEL_DIRECTION,
    NUM_ARGUMENTS
};

/// What a script sets, in the order of the 3.3.5 client, then what newer ones set.
enum Result : uint32_t {
    TRANS_ANGLE,
    TRANS_MAG,
    TRANS_RIGHT,
    TRANS_FRONT,
    TRANS_UP,
    MODEL_YAW,
    MODEL_PITCH,
    MODEL_ROLL,
    SPEED_ABS,
    SPEED_SCALAR,
    SPEED_OFFSET,
    SCALE,
    FACE_IMPACT_POS,
    OUT_SPEED_SCALE,
    COLOR_A,
    NUM_RESULTS
};

/// No script.
inline constexpr uint32_t NO_FUNCTION = 0xFFFFFFFF;

struct Motion {
    const char* name = nullptr;
    const char* script = nullptr;
    int32_t missileCount = 1; ///< at least 1
    bool isNewer = false; ///< a row of the newer table
};

/** @return whether one of the tables has the motion */
bool Find(int32_t motionId, Motion* motion);

/** How many missiles a motion sends at once, 1 for one that is in no table. */
int32_t CountOf(int32_t motionId);

/** The function of the script of a motion, compiled the first time; NO_FUNCTION when it has none that runs. */
uint32_t FunctionOf(int32_t motionId);

/** @return whether the script gave its numbers; all of them are finite then */
bool Run(uint32_t function, const double (&arguments)[NUM_ARGUMENTS], double (&results)[NUM_RESULTS]);

/** How many times its size the model is drawn. */
float SizeOf(const double (&results)[NUM_RESULTS], bool isNewer);

/**
 * The speed a script gives its missile.
 *
 * @param base   the speed the missile was given
 * @param speed  is left alone when the script gives none
 * @return       whether it gives one
 */
bool SpeedOf(const double (&results)[NUM_RESULTS], float base, float* speed);

/**
 * How long a missile of a newer row may fly before it arrives wherever it is, in milliseconds: some scripts slow it so
 * much that it never would. No row says such a time. It is chosen above what the scripts at hand that keep their
 * missile moving take: ten to eleven times the expected time for those of a tenth of the speed, and up to seven
 * seconds for those that take the same time whatever the distance.
 *
 * @param expected  how long the flight takes at the speed the missile was given
 */
float LongestFlight(uint32_t expected);

/**
 * How much of its way a missile that something else leads has flown, 1 at its end.
 *
 * @param flown     since when it flies, in milliseconds
 * @param ahead     how much further than that its script took it, in milliseconds at the speed it was given
 * @param expected  how long the flight takes at that speed, not 0
 */
float DoneOf(uint32_t flown, float ahead, uint32_t expected, bool isNewer);

} // namespace MissileMotions
