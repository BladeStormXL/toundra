#pragma once

/**
 * A query of the map run ahead of its turn, inside a loop of Jobs, while the main thread waits for the loop.
 *
 * There a query only reads what it shares. When it meets something it would have to change, to ask the objects for, or to
 * report, it fails: its answer is then thrown away, and the main thread asks again when its turn comes.
 */
class QueryAhead {
    public:
    QueryAhead() { s_current = this; }
    ~QueryAhead() { s_current = nullptr; }
    QueryAhead(const QueryAhead&) = delete;
    QueryAhead& operator=(const QueryAhead&) = delete;

    bool HasFailed() const { return this->m_hasFailed; }

    /** Whether this thread runs a query ahead of its turn. */
    static bool IsRunning() { return s_current != nullptr; }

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
    bool m_hasFailed = false;
};
