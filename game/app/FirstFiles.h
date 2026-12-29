#pragma once

#include <cstdint>
#include <string_view>

/** What a start needs of the files a server has, and in which order. */
namespace FirstFiles {

enum class Part : uint8_t {
    Programs, ///< of the graphics card: first, since they are prepared while the others come
    Start, ///< the login screen and the choice of a character cannot do without
    Rest, ///< fetched when it is read
};

/// @param name  of a file of the game, in any case, with '\' between the folders
Part PartOf(std::string_view name);

} // namespace FirstFiles
