#pragma once

#include <vector>
#include "game/world/World.h"

struct CMapEntity;

/// An object a query ahead reached, and what it took it for.
struct GuessedObject {
    CMapEntity* entity;
    World::ObjectCollisionAnswer answer;
};

/**
 * A query of the map run ahead of its turn, inside a loop of Jobs, while the main thread waits for the loop.
 *
 * There a query only reads what it shares. When it meets something it would have to change or to report, it fails: its answer
 * is then thrown away, and the main thread asks again when its turn comes. What it would have to ask an object it guesses, and
 * notes for the main thread to compare.
 */
class QueryAhead {
    public:
    explicit QueryAhead(std::vector<GuessedObject>& objects) : m_objects(objects) { s_current = this; }
    ~QueryAhead() { s_current = nullptr; }
    QueryAhead(const QueryAhead&) = delete;
    QueryAhead& operator=(const QueryAhead&) = delete;

    bool HasFailed() const { return this->m_hasFailed; }

    /** Whether this thread runs a query ahead of its turn. */
    static bool IsRunning() { return s_current != nullptr; }
    static QueryAhead* GetRunning() { return s_current; }

    void Guess(CMapEntity& entity, const World::ObjectCollisionAnswer& answer) { this->m_objects.push_back({ &entity, answer }); }

    /** Fails the query this thread runs ahead of its turn. False, and nothing is done, when it runs none. */
    static bool Fail() {
        if (!s_current) {
            return false;
        }

        s_current->m_hasFailed = true;
        return true;
    }

    private:
    static inline thread_local QueryAhead* s_current = nullptr;
    std::vector<GuessedObject>& m_objects;
    bool m_hasFailed = false;
};
