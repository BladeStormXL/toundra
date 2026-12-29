#pragma once

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>

/** What the player reads before the game while its files come from a server, in one language. "{0}", "{1}"... are filled in by Fill. */
struct StorageTexts {
    std::string_view cancel;
    std::string_view stop;
    std::string_view play;

    // The window. The size that came, the whole size, then the speed and the time.
    std::string_view looking;
    std::string_view list; ///< the size that came
    std::string_view start;
    std::string_view rest;
    std::string_view amount;
    std::string_view amountAndTime;
    std::string_view silent;
    std::string_view full;

    // The question.
    std::string_view question; ///< the address
    std::string_view about; ///< the size of the game, the room on the disk, `limited` or nothing
    std::string_view limited; ///< the most the settings allow
    std::string_view noRoomForAll;
    std::string_view playFirst; ///< the size
    std::string_view everythingFirst; ///< the size
    std::string_view option;
    // The same where the system shows only a plain box.
    std::string_view plainTwo; ///< the question, its text, the two choices
    std::string_view plainOne; ///< the question, its text, the choice

    // The extensions a server gives.
    std::string_view programsQuestion; ///< the address
    std::string_view programsAbout; ///< the fingerprint of the key, on two lines
    std::string_view programsNewKey; ///< before the one above, when another key was trusted: that key, on two lines
    std::string_view programsAccept;
    std::string_view programs; ///< in the window: the size that came, as above
    std::string_view otherCopy; ///< in the window
    std::string_view programsRefused; ///< the address, the reason
    std::string_view programsOtherKey; ///< the address, the key that is trusted, the one that came
    std::string_view programsOld; ///< the address, the number of the set that came, that of the last one
    std::string_view programsNeedClient; ///< the build they need, the one this is
    std::string_view programsNotWritten; ///< the folder of the program, the reason
    std::string_view programsCut; ///< the folder of the program, the reason
    std::string_view programsOffline; ///< the address
    std::string_view programsNoRecord; ///< the address, the file

    // Messages.
    std::string_view noFiles; ///< the folder of the program
    std::string_view notOpened; ///< the address, the reason
    std::string_view noRoom; ///< what is needed, what there is
    std::string_view offline;
    std::string_view missing; ///< how many files

    // In the game.
    std::string_view silentLoading; ///< on the loading screen
    std::string_view silentInPlay; ///< a line in the chat
    std::string_view fullLoading; ///< on the loading screen
    std::string_view fullInPlay; ///< a line in the chat
    std::string_view leaving; ///< on the loading screen

    // Sizes and times.
    std::string_view megabytes;
    std::string_view gigabytes;
    char point;
    std::string_view seconds;
    std::string_view minutes;
    std::string_view hours; ///< and the minutes

    /// @param locale  "frFR" for the French ones, else the English ones
    static const StorageTexts& Of(std::string_view locale);

    static std::string Fill(std::string_view text, std::initializer_list<std::string> values);
    std::string Size(uint64_t bytes) const;
    std::string Time(uint64_t inSeconds) const;
};
