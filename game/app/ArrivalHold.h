#pragma once

/**
 * Keeps the own character where it stands, behind the loading screen, while what it stands on is on its way to this computer: when it
 * enters the world, and when it is faster than its files. The game goes on around it; for the server it is somebody who does not move.
 */
namespace ArrivalHold {

/// For the end of a loading screen, and of a film: that one has no screen, and gets one. True when the screen stays, and goes by itself later.
bool Begin();
/// Each picture, in the world.
void Update();
bool IsHeld();
/// The character leaves the world or this part of it, or a film begins. The screen is for who calls it.
void End();

} // namespace ArrivalHold
