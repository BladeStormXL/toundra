#pragma once

/**
 * What a card decides for the client, asked in small drawings with one right answer: how far a depth bias moves a surface, the
 * pixels counted by more occlusion queries than a frame of the game begins, and the buffers of the geometry of a model
 * (ModelGeometryStore): filled, given back, filled again, emptied, and destroyed while draws still read them. Then a shape of the interface
 * by the programs of the player's files (InterfaceRenderer), when these are in the folder of the run, among draws of the game. Then a part of the picture
 * blurred in place (PictureBlur.h).
 */

enum DEVICE_STATE {
    DEVICE_RUNNING,
    DEVICE_RIGHT,
    DEVICE_WRONG,
};

/**
 * Goes on for one frame, in a paint of the screen layer.
 *
 * @return DEVICE_RUNNING until the last frame
 */
DEVICE_STATE DevicePaint();
