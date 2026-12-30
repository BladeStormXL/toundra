#pragma once

#include <cstdint>
#include <span>

class CMapChunk;
class CMapRenderChunk;

namespace CoarseGroundDraw {
class View;
}

/**
 * Has the ground of the maps of CMap::DrawsNewer drawn by the device from memory of its own (GroundRenderer.h), in place of the drawing
 * of one chunk or two at a time. What the device gives back in a frame is drawn as before, in the same frame.
 *
 * The programs of the newer client draw where the player has them, and our own stand in for one that is missing or refused. On an older map ours
 * also draw the chunks that reflect or are overbright, which those of the newer client would not show as such, and without any of these programs
 * such a map goes back to the older drawing: nothing is told to the device then and nothing is kept. All of it is for the main thread.
 *
 * Other settings may change at any time. extShadowQuality at 0 leaves the ground without shadows of its own. localLights at 0 leaves it
 * without the lamps of the map. With neither, their pictures for the programs of the newer client are not drawn, and their
 * memory is given back after some seconds; modernGroundLightScale says how fine these are.
 */
namespace GroundDraw {

/// Whether this map is drawn so. Read by the inline function below, written by Load and Unload.
extern bool g_on;

/** Once the file of the map has been read, before its first tile is. */
void Load();
/** Once the chunks of the map are gone. */
void Unload();

/// Whether the device may draw a chunk, now or later: never one without layers.
bool MayDraw(const CMapChunk& chunk);

/** A new culling starts. */
void StartView();
void KeepChunk(CMapChunk& chunk);
/// Keeps a chunk aside that the far ground is to stand in for. @return false where it does not
bool KeepAside(CMapChunk& chunk);

/**
 * The culling keeps a chunk for drawing.
 *
 * @return false for one that is to be drawn as before
 */
inline bool Keep(CMapChunk& chunk) {
    if (!g_on) {
        return false;
    }

    if (KeepAside(chunk)) {
        return true;
    }

    if (!MayDraw(chunk)) {
        return false;
    }

    KeepChunk(chunk);
    return true;
}

/**
 * Draws what was kept since StartView. Before the other draws of the view, once the shadow maps are drawn.
 *
 * @return the chunks that are to be drawn as before, good until the next call
 */
std::span<CMapChunk* const> Draw();

/**
 * Draws chunks in the view that is set, which the water mirrors: before Draw, and with none of what that keeps from one frame to the next.
 * What the device cannot draw yet is left out. They have no shadow of the sun and no lamps.
 *
 * @param chunks   the nearest first
 * @param farView  is given what the view shows of the coarse ground, in place of the chunks that are far
 */
void DrawMirrored(std::span<CMapChunk* const> chunks, CoarseGroundDraw::View& farView);

/**
 * Where Draw left the colours of the ground for after the prepass of the passes over the screen (ScreenPassDraw.h): draws them. Once the
 * buildings of the view are gathered, in every frame.
 *
 * @param afterPrepass  the ground was drawn into the prepass, whose depth the colours may test for equality
 */
void DrawWaiting(bool afterPrepass);

/**
 * Draws the coarse ground past World::farClip, in the view of the screen, once the ground and the buildings before it are drawn. What it cannot
 * draw CoarseGroundDraw::View::Covers does not say it has.
 */
void DrawHorizon();

/** What became of the chunks of the last view. */
struct Counts {
    uint32_t visible = 0;
    /// By the device.
    uint32_t drawn = 0;
    /// Kept, and given back.
    uint32_t left = 0;
    /// Never kept: without layers, or while something is shown that only the drawing as before knows.
    uint32_t others = 0;
    /// Where the far ground is drawn instead (CoarseGroundDraw.h), and how many tiles and squares of it are.
    uint32_t replaced = 0;
    uint32_t farTiles = 0;
    uint32_t farSquares = 0;
};

const Counts& LastView();

#ifdef TOUNDRA_DEBUG_FEATURES
/** A draw as before, of one chunk or two, has begun. */
void CheckDrawnAsBefore(const CMapRenderChunk& renderChunk);
/** The ground of the view is drawn: each visible chunk has to be, once. */
void CheckView();
/// How many chunks were not drawn, or more than once, since the client started.
uint32_t Faults();
#endif

} // namespace GroundDraw
