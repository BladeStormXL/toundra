#pragma once

#include <cstdint>

/**
 * What becomes of the grass on the card when there is no memory for it: for how long nothing is asked for again, and how many plants are kept
 * from then on. It counts and knows nothing else; the times are in milliseconds and may start again at 0.
 */
class GrassRoom {
public:
    /// The plants that are kept as long as none is refused, with grass up to GROUND_PLANTS_NEAR: more than all around the eye has at the highest
    /// settings, 7 MB on the card.
    static constexpr uint32_t MOST_PLANTS = 1u << 18;
    /// The chunks that are kept at least.
    static constexpr uint32_t MOST_CHUNKS = 2048;
    /// How long nothing is asked for after a first refusal, or once plants went to make room: the card is done with them after a few frames.
    static constexpr uint32_t SHORT_HOLD = 100;
    /// The same when it refuses again and nothing could go: twice as long each time, up to the last.
    static constexpr uint32_t FIRST_HOLD = 30000;
    static constexpr uint32_t LONGEST_HOLD = 600000;
    /// How long far grass that was cut stays where it is before each step out, twice as long after each step that was refused, up to LONGEST_HOLD.
    /// From GROUND_PLANTS_NEAR to 800 yards it is less than a minute.
    static constexpr uint32_t FIRST_FAR_HOLD = 5000;
    /// How fast far grass comes nearer once it was refused, in yards a millisecond.
    static constexpr float REACH_SPEED = 0.25f;

    /// The same two for grass that goes farther. The plants grow with the logarithm of the distance (GrassThinning), the chunks with its square.
    static uint32_t MostPlantsUpTo(float distance);
    static uint32_t MostChunksUpTo(float distance);

    /// Whether nothing is to be asked for now.
    bool IsHeld(uint32_t now);
    /// Whether what is held is the view itself: not even the plants that are there can be drawn. As IsHeld found it.
    bool IsViewHeld() const { return this->m_isViewHeld; }
    /// Whether what is held is only that far grass was cut: the card can still draw all it has.
    bool IsCut() const { return this->m_isCut; }
    /// The plants to keep at most, those of the view with them. Once some were refused it is less than the card had then, so that those out of
    /// view go before the next refusal, but always more than a view that leaves room for others has.
    uint32_t MostPlants(uint32_t inView, float distance) const;

    /// The card has no room for more than the plants that are kept. isAnyGone: others were let go for it.
    void RefusePlants(uint32_t now, uint32_t kept, bool isAnyGone);
    /// The same with grass past GROUND_PLANTS_NEAR, when nothing out of view was left to go: from now on it comes in to nine tenths of the
    /// distance of the farthest plants. What goes makes the room. Some time later it goes out again by steps.
    void RefuseFar(uint32_t now, uint32_t kept, float farthest);
    /// It has none for what draws a view as far as `refused`: the grass ends at once at `distance`.
    void CutFar(uint32_t now, float refused, float distance);
    /// How far grass is drawn that is asked for up to a distance. Once a view.
    float ReachAt(uint32_t now, float asked);
    /// Whether far grass is on its way in.
    bool IsMakingRoom() const { return this->m_reach > this->m_reachTo; }
    /// It has none for what draws the view.
    void RefuseView(uint32_t now);
    /// Plants went during a hold: it ends soon.
    void Shorten(uint32_t now);
    /// A view was drawn: its next refusal is a first one again. isWhole: with all its plants, so that the next refusal of plants is one too.
    void Accept(uint32_t now, bool isWhole);
    /// The card has nothing of the former memory any more, so what is known about its size is void.
    void ForgetLimit() { this->m_limit = 0; }

private:
    void Hold(uint32_t now, bool isLong);
    void HoldFar(uint32_t now, float refused);

    /// The plants the card had when it refused others. 0: it never did.
    uint32_t m_limit = 0;
    uint32_t m_heldUntil = 0;
    /// The last long hold, 0 for none since all was right.
    uint32_t m_heldFor = 0;
    /// How far the grass goes, and where it is on its way to. 0: as far as it is asked for.
    float m_reach = 0.0f;
    float m_reachTo = 0.0f;
    uint32_t m_reachSeen = 0;
    /// When it goes farther again, and how long it waits for that. 0: it was not cut since it went all the way.
    uint32_t m_farAgain = 0;
    uint32_t m_farHeldFor = 0;
    /// How far it was when it was refused last: once a step past that is not refused, there is room again.
    float m_farRefused = 0.0f;
    /// It went a step out since it was cut last.
    bool m_hasStepped = false;
    bool m_isCut = false;
    bool m_isHeld = false;
    bool m_isViewHeld = false;
    /// Refused since they were last accepted.
    bool m_arePlantsRefused = false;
    bool m_isViewRefused = false;
};
