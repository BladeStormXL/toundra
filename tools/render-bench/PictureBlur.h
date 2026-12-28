#pragma once

#include <string>

/**
 * FFX::BlurPicture on the device itself: what it leaves alone, how wide it makes an edge, and that no pixel of the outside gets in, in both formats of the
 * main picture and in a texture. Then the time the card takes for it over the whole screen, and the memory that comes back once it is no longer used.
 *
 * @param expect  prints a check, and remembers one that does not hold
 * @return false to be called again in the next frame
 */
bool CheckPictureBlur(void (*expect)(bool condition, const std::string& what));
