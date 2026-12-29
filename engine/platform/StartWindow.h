#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include "engine/platform/ProgressWindow.h"

/**
 * The one window before the game, for the two jobs a start may have: files come from a server, and programs are prepared for the card.
 * Both fill one bar and may go on at the same time. A start that has nothing to do shows no window.
 *
 * Any thread.
 */
class StartWindow {
    public:
    /** How far a job is, in bytes. A total of 0 is one that is not known. */
    struct Work {
        uint64_t done = 0;
        uint64_t total = 0;
        /// Four lines at most.
        std::string text;
    };

    /// @param title  of the window; empty: the name of the game
    explicit StartWindow(std::string title) : m_title(std::move(title)) {}

    /// Its text goes before the one of the preparation, until its text is empty.
    void ShowDownload(Work work);
    void ShowPreparation(Work work);
    /// The bytes that will be prepared once they are here, so that the bar does not go back when that begins.
    void ExpectPreparation(uint64_t total);
    void SetCancelLabel(const std::string& label);

    /// Whether the player asked to stop.
    bool Cancelled() const;
    /// Whether the player sees one.
    bool Shown() const;
    /// Closes a window that was not worth showing yet: it does not come up later. False when the player sees one.
    bool CloseUnseen();
    /// What is shown afterwards opens another one, which nobody has cancelled.
    void Close();

    private:
    const std::string m_title;
    mutable std::mutex m_lock;
    std::string m_cancelLabel;
    std::unique_ptr<ProgressWindow> m_window;
    Work m_download;
    Work m_preparation;
    uint64_t m_expected = 0;

    /// With the lock.
    void Show();
};
