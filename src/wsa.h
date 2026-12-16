/** @file src/wsa.h WSA definitions. */

#ifndef WSA_H
#define WSA_H

#if !defined(ATARI_ST_ONLY) || defined(ATARI_WSA_INSTALLER)
#define WSA_ENABLE_LEGACY
#endif

#ifdef WSA_ENABLE_LEGACY
typedef enum WSAFrameFormat {
	WSA_FRAME_CHUNKY,
	WSA_FRAME_PLANAR
} WSAFrameFormat;

extern WSAFrameFormat WSA_GetFrameFormat(void *wsa);
/* allowPlanar opts ST/STE callers into standalone native loading/preparation
 * under the currently installed, fixed asset mapping. Install the picture's
 * source palette first; palette-animated callers must retain indexed playback.
 * Colour .PWS and mono .PWM recordings coexist in the personal directory.
 * Continuation cache misses require WSA_PreparePlanarContinuation() afterwards.
 * Other platforms and opted-out callers retain original chunky playback. */
extern void *WSA_LoadFile(const char *filename, void *wsa, uint32 wsaSize, bool reserveDisplayFrame, bool allowPlanar);
#endif
extern uint16 WSA_GetFrameCount(void *wsa);
extern void WSA_Unload(void *wsa);
/* Prepared SCREEN_0 frames publish directly; other targets defer native output
 * until WSA_PresentPlanar(), leaving composition to the caller. */
extern bool WSA_DisplayFrame(void *wsa, uint16 frameNext, uint16 posX, uint16 posY, Screen screenID);

#ifdef TOS
/* The 304x120 intro window at x=8 uses a black-padded, screen-width canvas.
 * The display becomes the XOR accumulator until an offscreen operation.
 * The caller must not overwrite that window during direct playback. */
extern void *WSA_LoadInstalledCutscene(const char *filename, uint16 x, bool intro);
#ifdef ATARI_ST_ONLY
extern uint32 WSA_InstalledSize(const char *filename);
extern bool WSA_BeginIntro(uint32 size);
extern void WSA_EndIntro(void);
#endif
#ifdef WSA_ENABLE_LEGACY
extern void *WSA_LoadIntro(const char *filename, bool reserveDisplayFrame, uint16 x);
/* screenX is -1 for compact or the intro's 0/8 origin. */
extern bool WSA_Install(const char *filename, int16 screenX, const char *const *predecessors, uint16 count);
/* Publish frame 0 into an exact-size preview pane. On a miss, prepare and save
 * the full animation for other callers, then publish only its first image. */
extern bool WSA_PresentPlanarPreview(const char *filename, void *workspace, uint32 workspaceSize,
                                    uint16 x, uint16 y, uint16 width, uint16 height);
/* Prepare an independent, undecoded WSA matching this window. Keep its original
 * payload for fallback; the shared frame traversal then uses native deltas. */
extern bool WSA_PreparePlanar(void *wsa, uint16 width, uint16 height);
extern bool WSA_IsContinuation(void *wsa);
/* A continuation cache miss needs the original final image of its source chain.
 * Filenames run from the independent segment through the immediate predecessor.
 * Source reconstruction is private; the saved recording is self-contained. */
extern bool WSA_PreparePlanarContinuation(void *wsa, const char *const *predecessors, uint16 count);
#endif
/* Read an exact-size installed recording or its first frame, without opening
 * the original WSA or generating a cache. */
extern void *WSA_LoadInstalled(const char *filename, uint16 width, uint16 height);
extern bool WSA_PresentInstalledPreview(const char *filename, uint16 x, uint16 y,
                                       uint16 width, uint16 height);
extern bool WSA_PresentPlanarRegion(void *wsa, uint16 x, uint16 y,
                                  uint16 left, uint16 top, uint16 width, uint16 height);
#ifdef WSA_ENABLE_LEGACY
/* Publish pending groups, optionally compositing equally sized, group-aligned
 * planar overlay rows and one opacity word per group. */
extern bool WSA_PresentPlanar(void *wsa, uint16 x, uint16 y,
                             const uint16 *overlay, const uint16 *masks, bool force);
#else
/* One logical protection word per padded 16-pixel group per row. */
extern bool WSA_DisplayMaskedFrame(void *wsa, uint16 frame, uint16 x, uint16 y,
                                   Screen screen, const uint16 *mask);
#endif
#endif

#endif /* WSA_H */
