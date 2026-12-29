#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

/**
 * A question before the game has a window: one or two answers to choose from, each a large button, and a button that closes it. It is a
 * dialog of the system; where that has none, a plain box with Yes and No, or OK, for the answers. All texts are UTF-8.
 */
namespace ChoiceDialog {

struct Question {
    /// Of the window.
    std::string title;
    /// In large letters.
    std::string question;
    std::string text;
    /// Each may have a second line, which is shown smaller. Enter takes the first one.
    std::vector<std::string> choices;
    /// Enter closes the dialog instead, for an answer nobody should give without reading.
    bool isCloseDefault = false;
    /// Of a box to tick, empty for none.
    std::string option;
    /// All of it for the plain box, with what its buttons stand for.
    std::string plain;
};

struct Answer {
    /// The number of the choice, from 0.
    size_t choice = 0;
    bool isOptionTicked = false;
};

/// Nothing when the player closes it. The calling thread waits.
std::optional<Answer> Ask(const Question& question);

} // namespace ChoiceDialog
