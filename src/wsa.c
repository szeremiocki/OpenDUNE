/** @file src/wsa.c WSA routines. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "types.h"
#include "os/math.h"
#include "os/endian.h"
#include "os/error.h"
#include "gfx.h"

#include "wsa.h"

#ifdef WSA_ENABLE_LEGACY
#include "codec/format40.h"
#include "codec/format80.h"
#include "gui/widget.h"
#endif
#include "file.h"
#include "atari_pack.h"
#ifdef TOS
#include "video/video.h"
#endif
#if defined(TOS) && !defined(WSA_ENABLE_LEGACY)
#include "video/atari_mono.h"
#endif


/**
 * The flags of a WSA Header.
 */
typedef struct WSAFlags {
	BIT_U8 notmalloced:1;                                   /*!< If the WSA is in memory of the caller. */
	BIT_U8 malloced:1;                                      /*!< If the WSA is malloc'd by us. */
	BIT_U8 dataOnDisk:1;                                    /*!< Only the header is in the memory. Rest is on disk. */
	BIT_U8 dataInMemory:1;                                  /*!< The whole WSA is in memory. */
	BIT_U8 displayInBuffer:1;                               /*!< The output display is in the buffer. */
	BIT_U8 noAnimation:1;                                   /*!< If the WSA has animation or not. */
	BIT_U8 hasNoFirstFrame:1;                               /*!< The WSA is the continuation of another one. */
	BIT_U8 hasPalette:1;                                    /*!< Indicates if the WSA has a palette stored. */
}  WSAFlags;

/* Values are also layout bits in the prepared recording header. */
typedef enum WSAPlanarLayout {
	WSA_PLANAR_COMPACT = 0,
	WSA_PLANAR_INTRO_CENTER = 4,
	WSA_PLANAR_INTRO_LEFT = 8
} WSAPlanarLayout;

static WSAPlanarLayout WSA_ResolvePlanarLayout(WSAPlanarLayout layout, uint16 width, uint16 height)
{
	if (width == 304 && height == 120) return layout;
	if (width == SCREEN_WIDTH && layout == WSA_PLANAR_INTRO_LEFT) return layout;
	return WSA_PLANAR_COMPACT;
}

/**
 * The header of a WSA file that is being read.
 */
typedef struct WSAHeader {
	uint16 frameCurrent;                                    /*!< Current frame displaying. */
	uint16 frames;                                          /*!< Total frames in WSA. */
	uint16 width;                                           /*!< Width of WSA. */
	uint16 height;                                          /*!< Height of WSA. */
	uint16 bufferLength;                                    /*!< Length of the buffer. */
	uint8 *buffer;                                          /*!< The buffer. */
	uint8 *fileContent;                                     /*!< The content of the file. */
	char   filename[13];                                    /*!< Filename of WSA. */
	WSAFlags flags;                                         /*!< Flags of WSA. */
	uint16 lengthHeader;									/*!< length of file header (8 or 10) */
#ifdef TOS
#ifdef WSA_ENABLE_LEGACY
	struct WSAPlanarRecording *planar;
#else
	struct WSAPlanarStream *stream;
#endif
	WSAPlanarLayout intro;
#endif
} WSAHeader;

#ifdef TOS
#ifdef WSA_ENABLE_LEGACY
typedef struct WSAPlanarRecording {
	uint16 **frames;
	uint16 *pixels;
	uint16 *composed;
	uint16 *screen;
	uint16 groups;
#ifdef ATARI_WSA_INSTALLER
	bool wordRuns;
#endif
	VideoAtariPlanarCacheInfo native;
	uint32 dirty[SCREEN_HEIGHT];
} WSAPlanarRecording;

static void WSA_RetainIntroFrame(WSAHeader *header)
{
	WSAPlanarRecording *recording = header->planar;
	if (recording->screen == NULL) return;
	memcpy(recording->pixels, recording->screen,
	    (uint32)recording->groups * header->height * 8);
	recording->screen = NULL;
}

static void WSA_FreePlanar(WSAPlanarRecording *recording, uint16 frames)
{
	uint16 i;

	if (recording == NULL) return;
	if (recording->frames != NULL) {
		for (i = 0; i <= frames; i++) free(recording->frames[i]);
	}
	free(recording->frames);
	free(recording->pixels);
	free(recording->composed);
	free(recording);
}
#endif

static bool WSA_PlanarFilename(const char *filename, char name[13])
{
	const char *extension = strrchr(filename, '.');
	size_t length = extension != NULL ? (size_t)(extension - filename) : strlen(filename);
	VideoAtariPlanarCacheInfo native;

	if (length == 0 || length > 8 || strchr(filename, '/') != NULL ||
	    strchr(filename, '\\') != NULL) return false;
	Video_Atari_GetPlanarCacheInfo(&native);
	memcpy(name, filename, length);
	memcpy(name + length, native.extension, 5);
	return true;
}

#ifdef WSA_ENABLE_LEGACY
static uint32 WSA_PlanarDeltaLength(const uint16 *src, uint16 wordsPerUnit)
{
	const uint16 *start = src;
	while (src[1] != 0) src += 2 + src[1] * wordsPerUnit;
	return (uint32)(src + 2 - start) * sizeof(*src);
}
#endif

#ifdef WSA_ENABLE_LEGACY
static bool WSA_ValidatePlanarDelta(const uint16 *src, uint32 bytes, uint16 groups, uint16 height)
{
	uint32 words = bytes / 2, position = 0, group = 0;
	uint32 total = (uint32)groups * height;

	while (words - position >= 2) {
		uint16 skip = src[position++], count = src[position++];
		if (count == 0) return skip == 0 && position == words;
		if (skip > total - group) return false;
		group += skip;
		if (count > total - group || count > groups - group % groups ||
		    (uint32)count * 4 > words - position) return false;
		position += (uint32)count * 4;
		group += count;
	}
	return false;
}

/* Plane words and commands are stored big-endian, matching native ST memory. */
#ifdef WSA_ENABLE_LEGACY
static bool WSA_WritePlanarWords(FILE *file, const uint16 *src, uint32 bytes)
{
#if __BYTE_ORDER == __LITTLE_ENDIAN
	uint16 swapped[256];
	while (bytes != 0) {
		uint16 i, count = min(bytes / 2, sizeof(swapped) / sizeof(*swapped));
		for (i = 0; i < count; i++) swapped[i] = (src[i] >> 8) | (src[i] << 8);
		if (fwrite(swapped, 2, count, file) != count) return false;
		src += count;
		bytes -= (uint32)count * 2;
	}
	return true;
#else
	return fwrite(src, 1, bytes, file) == bytes;
#endif
}

static bool WSA_SavePlanar(WSAHeader *header, const char *name)
{
	/* Keep the PWS5 header layout; these bytes used to hold palette metadata. */
	static const uint8 reserved[36] = {0};
	WSAPlanarRecording *recording = header->planar;
#ifdef ATARI_WSA_INSTALLER
	FILE *file = AtariPack_InstallOpen(name);
#else
	FILE *file = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, name, "wb");
#endif
	uint16 frame;
	bool saved;
	bool wordRuns = false;
#ifdef ATARI_WSA_INSTALLER
	wordRuns = recording->wordRuns;
#endif

	if (file == NULL) {
		Warning("Planar WSA %s: cannot create %s; using in-memory recording\n", header->filename, name);
		return false;
	}
	saved = fwrite(wordRuns ? "PWS6" : "PWS5", 1, 4, file) == 4 &&
	    fwrite_le_uint16(header->frames, file) &&
	    fwrite_le_uint16(header->width, file) &&
	    fwrite_le_uint16(header->height, file) &&
	    fwrite_le_uint16((header->flags.noAnimation ? 1 : 0) |
	        (header->flags.hasNoFirstFrame ? 2 : 0) | header->intro, file) &&
	    fwrite_le_uint32(recording->native.format, file) &&
	    fwrite(reserved, 1, sizeof(reserved), file) == sizeof(reserved);
	for (frame = 0; saved && frame <= header->frames; frame++) {
		uint32 bytes = frame == 0 ? (uint32)recording->groups * header->height * 8 :
		    WSA_PlanarDeltaLength(recording->frames[frame], wordRuns ? 1 : 4);
		saved = fwrite_le_uint32(bytes, file) && WSA_WritePlanarWords(file, recording->frames[frame], bytes);
	}
#ifdef ATARI_WSA_INSTALLER
	return AtariPack_InstallClose(name, file, saved);
#else
	if (fclose(file) != 0) saved = false;
	if (!saved) {
		File_Delete_Personal(name);
		Warning("Planar WSA %s: writing %s failed; using in-memory recording\n", header->filename, name);
	}
	return saved;
#endif
}

#endif

static void *WSA_LoadPlanar(const char *filename, const char *name, void *wsa, uint32 wsaSize,
	WSAPlanarLayout intro, bool firstOnly)
{
	AtariAsset file = AtariAsset_Open(name, Video_Atari_Mono());
	WSAPlanarRecording *recording = NULL;
	WSAHeader *header;
	uint16 frames, lastFrame = 0, width, height, flags, frame;
	uint32 remaining, imageBytes;
	long size;
	char magic[4];
	VideoAtariPlanarCacheInfo native;
	uint32 format;
	uint8 reserved[36];
	const char *failure = "invalid or incomplete recording";

	if (file == ATARI_ASSET_INVALID) {
		if (errno != ENOENT)
			Warning("Planar WSA %s: cannot read %s\n", filename, name);
		return NULL;
	}
	if ((size = AtariAsset_Size(file)) < 12 ||
	    (unsigned long)size > 0xffffffffUL ||
	    !AtariAsset_Seek(file, 0, SEEK_SET) ||
	    AtariAsset_Read(magic, 1, 4, file) != 4) goto fail;
	if (memcmp(magic, "PWS5", 4) != 0) {
		failure = "unsupported recording version";
		goto fail;
	}
	if (size < 52 || !AtariAsset_LE16(&frames, file) || !AtariAsset_LE16(&width, file) ||
	    !AtariAsset_LE16(&height, file) || !AtariAsset_LE16(&flags, file) ||
	    frames == 0 || frames > 0x7fff || width == 0 || width > SCREEN_WIDTH ||
	    height == 0 || height > SCREEN_HEIGHT || flags > 15 ||
	    !AtariAsset_LE32(&format, file) ||
	    AtariAsset_Read(reserved, 1, sizeof(reserved), file) != sizeof(reserved)) goto fail;
	intro = WSA_ResolvePlanarLayout(intro, width, height);
	if ((flags & 12) != intro) {
		failure = "incompatible intro canvas layout";
		goto fail;
	}
	Video_Atari_GetPlanarCacheInfo(&native);
	if (format != native.format) {
		failure = "incompatible native layout or mono polarity";
		goto fail;
	}
	remaining = (uint32)size - 52;
	if (wsa != NULL && wsaSize > 1 && wsaSize < sizeof(WSAHeader)) {
		failure = "caller buffer too small";
		goto fail;
	}
	recording = calloc(1, sizeof(*recording));
	if (recording == NULL) goto memory_fail;
	recording->native = native;
	recording->groups = intro ? SCREEN_WIDTH / 16 : (width + 15) >> 4;
	imageBytes = (uint32)recording->groups * height * 8;
	lastFrame = firstOnly ? 0 : frames;
	recording->frames = calloc((uint32)lastFrame + 1, sizeof(*recording->frames));
	if (recording->frames == NULL) goto memory_fail;
	if (!firstOnly) {
		recording->pixels = malloc(imageBytes);
		recording->composed = intro ? NULL : malloc(imageBytes);
		if (recording->pixels == NULL || (!intro && recording->composed == NULL)) goto memory_fail;
	}
	for (frame = 0; frame <= lastFrame; frame++) {
		uint32 bytes;
		if (remaining < 4 || !AtariAsset_LE32(&bytes, file)) goto fail;
		remaining -= 4;
		if ((bytes & 1) != 0 || bytes > remaining ||
		    (frame == 0 ? bytes != imageBytes :
		        bytes < 4 || bytes > (uint32)recording->groups * height * 12 + 4)) goto fail;
		recording->frames[frame] = malloc(bytes);
		if (recording->frames[frame] == NULL) goto memory_fail;
		if (AtariAsset_Read(recording->frames[frame], 1, bytes, file) != bytes) goto fail;
		remaining -= bytes;
#if __BYTE_ORDER == __LITTLE_ENDIAN
		{
			uint32 word;
			for (word = 0; word < bytes / 2; word++) {
				uint16 value = recording->frames[frame][word];
				recording->frames[frame][word] = (value >> 8) | (value << 8);
			}
		}
#endif
		if (frame != 0 && !WSA_ValidatePlanarDelta(recording->frames[frame], bytes,
		        recording->groups, height)) goto fail;
	}
	/* Preview reads do not inspect the animation transitions. */
	if (firstOnly ? remaining < (uint32)frames * 8 : remaining != 0) goto fail;
	if (AtariAsset_Close(file) != 0) {
		file = ATARI_ASSET_INVALID;
		goto fail;
	}
	file = ATARI_ASSET_INVALID;
	header = wsa != NULL ? wsa : malloc(sizeof(*header));
	if (header == NULL) goto memory_fail;
	memset(header, 0, sizeof(*header));
	header->frames = lastFrame;
	header->frameCurrent = lastFrame;
	header->width = width;
	header->height = height;
	header->flags.malloced = wsa == NULL;
	header->flags.notmalloced = wsa != NULL;
	header->flags.noAnimation = (flags & 1) != 0;
	header->flags.hasNoFirstFrame = (flags & 2) != 0;
	header->planar = recording;
	header->intro = intro;
	strncpy(header->filename, filename, sizeof(header->filename) - 1);
	return header;

memory_fail:
	failure = "out of memory";
fail:
	if (file != ATARI_ASSET_INVALID) AtariAsset_Close(file);
	WSA_FreePlanar(recording, lastFrame);
	Warning("Planar WSA %s: %s in %s\n", filename, failure, name);
	return NULL;
}
#else
typedef struct WSAPlanarStream {
	AtariAsset file;
	uint32 size, pos, start, end, capacity, next;
	uint16 groups, x, y;
	uint16 *stage; /* Only the intro dissolve needs a randomly accessible frame. */
	uint8 buffer[];
} WSAPlanarStream;

enum { WSA_DATA = 52, WSA_PREVIEW_BUFFER = 8192, WSA_CUTSCENE_BUFFER = 256 * 1024 };

static WSAPlanarStream *s_introStream;
static uint32 s_introCapacity;

uint32 WSA_InstalledSize(const char *filename)
{
	char name[13];
	if (!WSA_PlanarFilename(filename, name)) return 0;
	AtariAsset file = AtariAsset_Open(name, Video_Atari_Mono());
	if (file == ATARI_ASSET_INVALID) return 0;
	long size = AtariAsset_Size(file);
	AtariAsset_Close(file);
	return size > WSA_DATA ? (uint32)size : 0;
}

bool WSA_BeginIntro(uint32 size)
{
	if (size <= WSA_DATA || size > (uint32)-1 - sizeof(*s_introStream) - ATARI_PLANAR_PAGE_BYTES - 1) {
		Warning("Intro WSA: no usable recordings or invalid recording size\n");
		return false;
	}
	/* Keep the dissolve canvas word-aligned after the recording buffer. */
	uint32 capacity = (size - WSA_DATA + 1) & ~1UL;
	s_introStream = malloc(sizeof(*s_introStream) + capacity + ATARI_PLANAR_PAGE_BYTES);
	if (s_introStream == NULL) {
		Warning("Intro WSA: out of memory for playback workspace\n");
		return false;
	}
	s_introCapacity = capacity;
	return true;
}

void WSA_EndIntro(void)
{
	free(s_introStream);
	s_introStream = NULL;
	s_introCapacity = 0;
}

static const uint8 *WSA_StreamTake(WSAPlanarStream *s, uint32 bytes)
{
	if (bytes > s->capacity || bytes > s->size - s->pos) return NULL;
	if (s->pos < s->start || s->pos + bytes > s->end) {
		uint32 keep = 0, end = s->pos;
		if (s->pos >= s->start && s->pos < s->end) {
			keep = s->end - s->pos;
			memmove(s->buffer, s->buffer + (s->pos - s->start), keep);
			end = s->end;
		}
		uint32 len = min(s->capacity - keep, s->size - end);
		if (end != s->end && !AtariAsset_Seek(s->file, end, SEEK_SET)) return NULL;
		if (AtariAsset_Read(s->buffer + keep, 1, len, s->file) != len) {
			s->file = ATARI_ASSET_INVALID;
			return NULL;
		}
		s->start = s->pos;
		s->end = end + len;
	}
	const uint8 *out = s->buffer + (s->pos - s->start);
	s->pos += bytes;
	return out;
}

static WSAHeader *WSA_OpenStream(const char *filename, WSAPlanarLayout layout, bool preloadIntro)
{
	char name[13];
	uint8 h[WSA_DATA];
	VideoAtariPlanarCacheInfo native;
	WSAHeader *header = NULL;
	const char *error = "missing or unusable recording";
	if (!WSA_PlanarFilename(filename, name)) return NULL;
	AtariAsset file = AtariAsset_Open(name, Video_Atari_Mono());
	if (file == ATARI_ASSET_INVALID) goto fail;
	long size = AtariAsset_Size(file);
	if (size < WSA_DATA || AtariAsset_Read(h, 1, sizeof(h), file) != sizeof(h)) goto fail;
	if (memcmp(h, "PWS6", 4) != 0) {
		error = "unsupported recording version; rerun INSTALL.TOS";
		goto fail;
	}
	uint16 frames = READ_LE_UINT16(h + 4), width = READ_LE_UINT16(h + 6);
	uint16 height = READ_LE_UINT16(h + 8), flags = READ_LE_UINT16(h + 10);
	Video_Atari_GetPlanarCacheInfo(&native);
	if (!frames || frames > 0x7fff || !width || width > SCREEN_WIDTH ||
	    !height || height > SCREEN_HEIGHT || flags > 15 ||
	    (flags & 12) != layout || WSA_ResolvePlanarLayout(layout, width, height) != layout ||
	    READ_LE_UINT32(h + 12) != native.format) goto fail;
	uint32 cap = (uint32)size - WSA_DATA;
	if (!preloadIntro)
		cap = min(cap, layout ? WSA_CUTSCENE_BUFFER : WSA_PREVIEW_BUFFER);
	if (!cap) goto fail;
	WSAPlanarStream *s = preloadIntro ? s_introStream : NULL;
	if (s != NULL && cap > s_introCapacity) {
		error = "recording exceeds the intro workspace";
		goto fail;
	}
	header = calloc(1, sizeof(*header));
	if (header == NULL) {
		error = "out of memory";
		goto fail;
	}
	if (s == NULL) s = malloc(sizeof(*s) + cap);
	if (s == NULL) {
		error = "out of memory";
		goto fail;
	}
	memset(s, 0, sizeof(*s));
	header->stream = s;
	header->frames = header->frameCurrent = frames;
	header->width = width;
	header->height = height;
	header->intro = layout;
	header->flags.noAnimation = flags & 1;
	strncpy(header->filename, filename, sizeof(header->filename) - 1);
	s->file = file;
	s->size = size;
	s->capacity = cap;
	s->pos = s->start = s->end = s->next = WSA_DATA;
	s->groups = layout ? SCREEN_WIDTH / 16 : (width + 15) / 16;
	if (layout) {
		if (AtariAsset_Read(s->buffer, 1, cap, file) != cap) {
			/* File_Read closes its slot on a read error. */
			header->stream->file = ATARI_ASSET_INVALID;
			WSA_Unload(header);
			Warning("Planar WSA %s: cannot read %s\n", filename, name);
			return NULL;
		}
		s->end += cap;
	}
	return header;
fail:
	if (file != ATARI_ASSET_INVALID) AtariAsset_Close(file);
	free(header);
	Warning("Planar WSA %s: %s in %s\n", filename, error, name);
	return NULL;
}

static bool WSA_StreamLength(WSAPlanarStream *s, uint32 *bytes)
{
	const uint8 *length = WSA_StreamTake(s, 4);
	if (length == NULL) return false;
	*bytes = READ_LE_UINT32(length);
	return !(*bytes & 1) && *bytes <= s->size - s->pos;
}

static void WSA_ExpandMaskRow(uint16 *native, const uint16 *logical, uint16 groups, bool mono)
{
	while (groups--) {
		uint16 mask = ~*logical++;
		if (mono) {
			uint16 words[4];
			Video_Atari_MonoMaskWords(mask, words);
			*native++ = words[0];
			*native++ = words[1];
		} else {
			*native++ = mask;
			*native++ = mask;
			*native++ = mask;
			*native++ = mask;
		}
	}
}

static bool WSA_ApplyWordDelta(WSAPlanarStream *s, uint32 bytes, bool last, uint16 *dst,
	uint16 width, uint16 rows, uint16 stride, const uint16 *mask, uint16 maskStride, bool mono)
{
	uint16 *rowStart = dst;
	uint16 left = width;
	uint16 nativeMask[SCREEN_WIDTH / 4];
	uint16 height = rows;
	uint16 maskRow = rows; /* No mask row expanded yet. */
	const uint16 *record = bytes <= s->capacity ? (const uint16 *)WSA_StreamTake(s, bytes) : NULL;
	if (record == NULL && bytes <= s->capacity) return false;
	while (bytes >= 4) {
		const uint16 *command = record != NULL ? record : (const uint16 *)WSA_StreamTake(s, 4);
		if (command == NULL) return false;
		bytes -= 4;
		uint16 skip = BETOH16(command[0]), count = BETOH16(command[1]);
		if (!count) return !skip && !bytes && (!last || s->pos == s->size);
		while (skip >= left) {
			if (--rows == 0) return false;
			skip -= left;
			left = width;
			dst = rowStart += stride;
		}
		left -= skip;
		if (count > left || count * 2u > bytes) return false;
		uint16 payload = count * 2u;
		const uint16 *words = record != NULL ? record + 2 : (const uint16 *)WSA_StreamTake(s, payload);
		if (words == NULL) return false;
		if (record != NULL) record += 2 + count;
		dst += skip;
		left -= count;
		bytes -= payload;
		if (mask != NULL) {
			uint16 logicalRow = (height - rows) >> mono;
			if (maskRow != logicalRow) {
				WSA_ExpandMaskRow(nativeMask, mask + (uint32)logicalRow * maskStride,
					s->groups, mono);
				maskRow = logicalRow;
			}
			const uint16 *allow = nativeMask + (width - left - count);
			do {
				*dst++ ^= BETOH16(*words++) & *allow++;
			} while (--count);
		} else {
			if (count & 1) *dst++ ^= BETOH16(*words++);
			for (count >>= 1; count != 0; count--, dst += 2, words += 2) {
				dst[0] ^= BETOH16(words[0]);
				dst[1] ^= BETOH16(words[1]);
			}
		}
	}
	return false;
}

static void WSA_CopyWordRow(uint16 *dst, const uint16 *src, const uint16 *allow, uint16 width)
{
#if __BYTE_ORDER != __LITTLE_ENDIAN
	if (allow == NULL) {
		memcpy(dst, src, width * sizeof(*dst));
		return;
	}
#endif
	for (uint16 i = 0; i < width; i++) {
		uint16 bits = allow != NULL ? allow[i] : 0xffff;
		if (bits == 0xffff) dst[i] = BETOH16(src[i]);
		else if (bits != 0) dst[i] = (dst[i] & ~bits) | (BETOH16(src[i]) & bits);
	}
}

static bool WSA_StreamApply(WSAHeader *h, uint16 frame, uint16 *base, const uint16 *mask, uint16 maskStride)
{
	WSAPlanarStream *s = h->stream;
	uint32 bytes;
	if (!WSA_StreamLength(s, &bytes)) return false;
	bool mono = Video_Atari_Mono();
	uint16 logicalStride = s->stage != NULL ? s->groups * 4 : SCREEN_WIDTH / 4;
	uint16 width = s->groups << (mono ? 1 : 2), stride = logicalStride >> mono;
	if (frame)
		return WSA_ApplyWordDelta(s, bytes, frame == h->frames, base,
			width, h->height << mono, stride, mask, maskStride, mono);

	uint16 packedStride = s->groups * 8;
	uint16 nativeMask[SCREEN_WIDTH / 4];
	if (bytes != (uint32)packedStride * h->height) return false;
	for (uint16 y = 0; y < h->height;) {
		uint16 rows = min((uint32)(h->height - y), s->capacity / packedStride);
		if (!rows) return false;
		const uint16 *src = (const uint16 *)WSA_StreamTake(s, (uint32)rows * packedStride);
		if (src == NULL) return false;
#if __BYTE_ORDER != __LITTLE_ENDIAN
		if (width == stride && mask == NULL) {
			memcpy(base + (uint32)y * logicalStride, src, (uint32)rows * packedStride);
			y += rows;
			continue;
		}
#endif
		while (rows--) {
			uint16 *dst = base + (uint32)y * logicalStride;
			const uint16 *allow = NULL;
			if (mask != NULL) {
				WSA_ExpandMaskRow(nativeMask, mask + (uint32)y * maskStride, s->groups, mono);
				allow = nativeMask;
			}
			WSA_CopyWordRow(dst, src, allow, width);
			if (mono) WSA_CopyWordRow(dst + stride, src + width, allow, width);
			y++;
			src += packedStride / 2;
		}
	}
	return true;
}

static bool WSA_StreamRecord(WSAHeader *h, uint16 frame, const uint16 *mask, uint16 maskStride)
{
	WSAPlanarStream *s = h->stream;
	uint16 width = s->groups * 16;
	uint16 *base = s->stage;
	if (base == NULL) base = Video_Atari_LiveBegin(s->x, s->y, width, h->height);
	bool ok = WSA_StreamApply(h, frame, base, mask, maskStride);
	if (s->stage == NULL) Video_Atari_LiveEnd(s->x, s->y, width, h->height);
	return ok;
}

static bool WSA_StreamLocate(WSAPlanarStream *s, uint16 frame)
{
	s->pos = WSA_DATA;
	while (frame--) {
		uint32 bytes;
		if (!WSA_StreamLength(s, &bytes)) return false;
		s->pos += bytes;
	}
	return true;
}

static bool WSA_DisplayStreamFrame(WSAHeader *h, uint16 target, uint16 x, uint16 y,
	Screen screen, const uint16 *mask, uint16 maskStride)
{
	if (h == NULL || target >= h->frames) return false;
	WSAPlanarStream *s = h->stream;
	if (h->intro) {
		if (x != (h->intro == WSA_PLANAR_INTRO_CENTER ? 8 : 0)) goto invalid;
		x = 0;
	}
	if ((x & 15) || (uint32)x + s->groups * 16 > SCREEN_WIDTH ||
	    (uint32)y + h->height > SCREEN_HEIGHT ||
	    (!h->intro && (h->width & 15) && mask == NULL))
		goto invalid;
	if (h->frameCurrent != h->frames && (x != s->x || y != s->y)) goto invalid;
	s->x = x;
	s->y = y;
	if (screen == SCREEN_1 && h->intro && s->stage == NULL) {
		if (h->frameCurrent != h->frames) goto invalid;
		s->stage = s == s_introStream ? (uint16 *)(s->buffer + s_introCapacity) :
		    malloc((uint32)s->groups * h->height * 8);
		if (s->stage == NULL) {
			Warning("Planar WSA %s: out of memory for dissolve\n", h->filename);
			return false;
		}
	} else if (screen != SCREEN_1 && s->stage != NULL) {
		if (!Video_Atari_PresentPlanarRect(s->stage, s->groups * 8,
		        x, y, SCREEN_WIDTH, h->height)) goto invalid;
		if (s != s_introStream) free(s->stage);
		s->stage = NULL;
	}
	if (h->frameCurrent == h->frames) {
		s->pos = WSA_DATA;
		if (!WSA_StreamRecord(h, 0, mask, maskStride)) goto invalid;
		h->frameCurrent = 0;
		s->next = s->pos;
	}
	if (target == 0 && h->frameCurrent != 0 && h->frameCurrent == h->frames - 1 &&
	    !h->flags.noAnimation) {
		s->pos = s->next;
		if (!WSA_StreamRecord(h, h->frames, mask, maskStride) || !WSA_StreamLocate(s, 1)) goto invalid;
		s->next = s->pos;
		h->frameCurrent = 0;
	}
	while (h->frameCurrent != target) {
		uint16 current = h->frameCurrent;
		if (current < target) {
			s->pos = s->next;
			if (!WSA_StreamRecord(h, current + 1, mask, maskStride)) goto invalid;
			s->next = s->pos;
			h->frameCurrent++;
		} else {
			if (!WSA_StreamLocate(s, current)) goto invalid;
			s->next = s->pos;
			if (!WSA_StreamRecord(h, current, mask, maskStride)) goto invalid;
			h->frameCurrent--;
		}
	}
	return true;
invalid:
	h->frameCurrent = h->frames;
	Warning("Planar WSA %s: invalid record or destination\n", h->filename);
	return false;
}

bool WSA_DisplayMaskedFrame(void *wsa, uint16 target, uint16 x, uint16 y,
	Screen screen, const uint16 *mask)
{
	WSAHeader *h = wsa;
	return h != NULL && WSA_DisplayStreamFrame(h, target, x, y, screen, mask, h->stream->groups);
}
#endif
#endif

#ifdef WSA_ENABLE_LEGACY
/**
 * The header of a WSA file as on the disk.
 */
typedef struct WSAFileHeader {
	/* 0000(2)   */ uint16 frames;                     /*!< Amount of animation frames in this WSA. */
	/* 0002(2)   */ uint16 width;                      /*!< Width of WSA. */
	/* 0004(2)   */ uint16 height;                     /*!< Height of WSA. */
	/* 0006(2)   */ uint16 requiredBufferSize;         /*!< The size the buffer has to be at least to process this WSA. */
	/* 0008(2)   */ uint16 hasPalette;                 /*!< Indicates if the WSA has a palette stored. */
	/* 000A(4)   */ uint32 firstFrameOffset;           /*!< Offset where animation starts. */
	/* 000E(4)   */ uint32 secondFrameOffset;          /*!< Offset where animation ends. */
} WSAFileHeader;
#endif

/**
 * Get the amount of frames a WSA has.
 */
uint16 WSA_GetFrameCount(void *wsa)
{
	WSAHeader *header = (WSAHeader *)wsa;

	if (header == NULL) return 0;
	return header->frames;
}

#ifdef WSA_ENABLE_LEGACY
WSAFrameFormat WSA_GetFrameFormat(void *wsa)
{
#ifdef TOS
	const WSAHeader *header = wsa;
	if (header != NULL && header->planar != NULL) return WSA_FRAME_PLANAR;
#else
	VARIABLE_NOT_USED(wsa);
#endif
	return WSA_FRAME_CHUNKY;
}

/**
 * Get the offset in the fileContent which stores the animation data for a
 *  given frame.
 * @param header The header of the WSA.
 * @param frame The frame of animation.
 * @return The offset for the animation from the beginning of the fileContent.
 */
static uint32 WSA_GetFrameOffset_FromMemory(WSAHeader *header, uint16 frame)
{
	uint16 lengthAnimation = 0;
	uint32 animationFrame;
	uint32 animation0;

	animationFrame = READ_LE_UINT32(header->fileContent + frame * 4);

	if (animationFrame == 0) return 0;

	animation0 = READ_LE_UINT32(header->fileContent);
	if (animation0 != 0) {
		lengthAnimation = READ_LE_UINT32(header->fileContent + 4) - animation0;
	}

	return animationFrame - lengthAnimation - header->lengthHeader;
}

/**
 * Get the offset in the file which stores the animation data for a given
 *  frame.
 * @param fileno The fileno of an opened WSA.
 * @param frame The frame of animation.
 * @return The offset for the animation from the beginning of the file.
 */
static uint32 WSA_GetFrameOffset_FromDisk(uint8 fileno, uint16 frame, uint16 lengthHeader)
{
	uint32 offset;

	File_Seek(fileno, frame * 4 + lengthHeader, 0);
	offset = File_Read_LE32(fileno);

	return offset;
}

static void WSA_DecodeFrame(const WSAHeader *header, const uint8 *buffer, uint8 *dst)
{
	Format80_Decode(header->buffer, buffer, header->bufferLength);
	if (header->flags.displayInBuffer) {
		Format40_Decode(dst, header->buffer);
	} else {
		Format40_Decode_XorToScreen(dst, header->buffer, header->width);
	}
}
#endif

/**
 * Go to the next frame in the animation.
 * @param wsa WSA pointer.
 * @param frame Frame number to go to.
 * @param dst Destination buffer to write the animation to.
 * @return 1 on success, 0 on failure.
 */
#ifdef WSA_ENABLE_LEGACY
static uint16 WSA_GotoNextFrame(void *wsa, uint16 frame, uint8 *dst)
{
	WSAHeader *header = (WSAHeader *)wsa;
#ifdef WSA_ENABLE_LEGACY
	uint16 lengthPalette;
	uint8 *buffer;
#else
	VARIABLE_NOT_USED(dst);
#endif

#ifdef TOS
#ifdef WSA_ENABLE_LEGACY
	if (header->planar != NULL)
#endif
	{
		WSAPlanarRecording *recording = header->planar;
		Video_Atari_ApplyPlanarDelta(recording->screen != NULL ? recording->screen : recording->pixels,
		    recording->frames[frame],
		    recording->groups, recording->dirty);
		return 1;
	}
#endif
#ifdef WSA_ENABLE_LEGACY
	lengthPalette = (header->flags.hasPalette) ? 0x300 : 0;

	buffer = header->buffer;

	if (header->flags.dataInMemory) {
		uint32 positionStart;
		uint32 positionEnd;
		uint32 length;
		uint8 *positionFrame;

		positionStart = WSA_GetFrameOffset_FromMemory(header, frame);
		positionEnd = WSA_GetFrameOffset_FromMemory(header, frame + 1);
		length = positionEnd - positionStart;

		positionFrame = header->fileContent + positionStart;
		buffer += header->bufferLength - length;

		memmove(buffer, positionFrame, length);
	} else if (header->flags.dataOnDisk) {
		uint8 fileno;
		uint32 positionStart;
		uint32 positionEnd;
		uint32 length;
		uint32 res;

		fileno = File_Open(header->filename, FILE_MODE_READ);

		positionStart = WSA_GetFrameOffset_FromDisk(fileno, frame, header->lengthHeader);
		positionEnd = WSA_GetFrameOffset_FromDisk(fileno, frame + 1, header->lengthHeader);
		length = positionEnd - positionStart;

		if (positionStart == 0 || positionEnd == 0 || length == 0) {
			File_Close(fileno);
			return 0;
		}

		buffer += header->bufferLength - length;

		File_Seek(fileno, positionStart + lengthPalette, 0);
		res = File_Read(fileno, buffer, length);
		File_Close(fileno);

		if (res != length) return 0;
	}

	WSA_DecodeFrame(header, buffer, dst);
	return 1;
#endif
}

#ifdef WSA_ENABLE_LEGACY
/**
 * Load a WSA file.
 * @param filename Name of the file.
 * @param wsa Data buffer for the WSA.
 * @param wsaSize Current size of buffer.
 * @param reserveDisplayFrame True if we need to reserve the display frame.
 * @return Address of loaded WSA file, or NULL.
 */
#endif
static void *WSA_LoadFileInternal(const char *filename, void *wsa, uint32 wsaSize,
	bool reserveDisplayFrame, bool allowPlanar, WSAPlanarLayout intro, bool firstOnly)
{
	WSAFlags flags;
	WSAFileHeader fileheader;
	WSAHeader *header;
	uint32 bufferSizeMinimal;
	uint32 bufferSizeOptimal;
	uint16 lengthHeader = 10;
	uint16 lengthOffsets;
	uint8 fileno;
	uint16 lengthPalette;
	uint16 lengthFirstFrame;
	uint32 lengthFileContent;
	uint32 displaySize;
	uint8 *buffer;
#ifdef TOS
	char planarFilename[13];
	allowPlanar = allowPlanar && Video_Atari_CursorDirect();
	if (allowPlanar) {
		void *prepared;
		if (!WSA_PlanarFilename(filename, planarFilename)) {
			Warning("Planar WSA %s: unsupported cache filename; loading original\n", filename);
			allowPlanar = false;
		} else {
			prepared = WSA_LoadPlanar(filename, planarFilename, wsa, wsaSize, intro, firstOnly);
			if (prepared != NULL) return prepared;
		}
	}
#else
	VARIABLE_NOT_USED(allowPlanar);
	VARIABLE_NOT_USED(intro);
	VARIABLE_NOT_USED(firstOnly);
#endif

	memset(&flags, 0, sizeof(flags));

	fileno = File_Open(filename, FILE_MODE_READ);
	if (fileno == FILE_INVALID) return NULL;
	fileheader.frames = File_Read_LE16(fileno);
	fileheader.width = File_Read_LE16(fileno);
	fileheader.height = File_Read_LE16(fileno);
	fileheader.requiredBufferSize = File_Read_LE16(fileno);
	fileheader.hasPalette = File_Read_LE16(fileno);		/* has palette */
	Debug("%s : %u %ux%u %u %x\n", filename, fileheader.frames, fileheader.width, fileheader.height, fileheader.requiredBufferSize, fileheader.hasPalette);
	fileheader.firstFrameOffset = File_Read_LE32(fileno);	/* Offset of 1st frame */
	fileheader.secondFrameOffset = File_Read_LE32(fileno);	/* Offset of 2nd frame (end of 1st frame) */
	if (fileheader.firstFrameOffset != (uint32)lengthHeader + 8 + 4 * fileheader.frames
	    && fileheader.secondFrameOffset != (uint32)lengthHeader + 8 + 4 * fileheader.frames) {
		/* Old format from Dune v1.0 */
		lengthHeader = 8;
		fileheader.hasPalette = 0;
		File_Seek(fileno, -10, 1);
		fileheader.firstFrameOffset = File_Read_LE32(fileno);
		fileheader.secondFrameOffset = File_Read_LE32(fileno);
	}
	Debug("               %08x %08x\n", fileheader.firstFrameOffset, fileheader.secondFrameOffset);
	if (fileheader.requiredBufferSize < 33) {
		Warning("WSA %s: invalid decoder workspace size\n", filename);
		File_Close(fileno);
		return NULL;
	}
	intro = WSA_ResolvePlanarLayout(intro, fileheader.width, fileheader.height);

	lengthPalette = 0;
	if (fileheader.hasPalette) {
		flags.hasPalette = true;

		lengthPalette = 0x300;	/* length of a 256 color RGB palette */
	}

	lengthFileContent = File_Seek(fileno, 0, 2);

	lengthFirstFrame = 0;
	if (fileheader.firstFrameOffset != 0) {
		lengthFirstFrame = fileheader.secondFrameOffset - fileheader.firstFrameOffset;
	} else {
		flags.hasNoFirstFrame = true;	/* is the continuation of another WSA */
	}

	lengthFileContent -= lengthPalette + lengthFirstFrame + lengthHeader;

	displaySize = 0;
	if (reserveDisplayFrame) {
		flags.displayInBuffer = true;
		displaySize = fileheader.width * fileheader.height;
	}

	bufferSizeMinimal = displaySize + fileheader.requiredBufferSize - 33 + sizeof(WSAHeader);
	bufferSizeOptimal = bufferSizeMinimal + lengthFileContent;

	if (wsaSize > 1 && wsaSize < bufferSizeMinimal) {
		File_Close(fileno);

		return NULL;
	}
	if (wsaSize == 0) wsaSize = bufferSizeOptimal;
	if (wsaSize == 1) wsaSize = bufferSizeMinimal;

	if (wsa == NULL) {
		if (wsaSize == 0) {
			wsaSize = bufferSizeOptimal;
		} else if (wsaSize == 1) {
			wsaSize = bufferSizeMinimal;
		} else if (wsaSize >= bufferSizeOptimal) {
			wsaSize = bufferSizeOptimal;
		} else {
			wsaSize = bufferSizeMinimal;
		}

		wsa = calloc(1, wsaSize);
		if (wsa == NULL) {
			Warning("WSA %s: out of memory\n", filename);
			File_Close(fileno);
			return NULL;
		}
		flags.malloced = true;
	} else {
		flags.notmalloced = true;
	}

	header = (WSAHeader *)wsa;
	buffer = (uint8 *)wsa + sizeof(WSAHeader);

	header->flags = flags;
	header->lengthHeader = lengthHeader;

	if (reserveDisplayFrame) {
		memset(buffer, 0, displaySize);
	}

	buffer += displaySize;

	if ((fileheader.frames & 0x8000) != 0) {
		fileheader.frames &= 0x7FFF;
	}

	header->frameCurrent = fileheader.frames;
	header->frames       = fileheader.frames;
	header->width        = fileheader.width;
	header->height       = fileheader.height;
	/* The file's workspace size includes its historical 33-byte header. */
	header->bufferLength = fileheader.requiredBufferSize - 33;
	header->buffer       = buffer;
#ifdef TOS
	header->planar       = NULL;
	header->intro        = intro;
#endif
	strncpy(header->filename, filename, sizeof(header->filename) - 1);
	header->filename[sizeof(header->filename) - 1] = '\0';

	lengthOffsets = (fileheader.frames + 2) * 4;

	if (wsaSize >= bufferSizeOptimal) {
		header->fileContent = buffer + header->bufferLength;

		File_Seek(fileno, lengthHeader, 0);
		File_Read(fileno, header->fileContent, lengthOffsets);
		File_Seek(fileno, lengthFirstFrame + lengthPalette, 1);
		File_Read(fileno, header->fileContent + lengthOffsets, lengthFileContent - lengthOffsets);

		header->flags.dataInMemory = true;
		if (WSA_GetFrameOffset_FromMemory(header, header->frames + 1) == 0) header->flags.noAnimation = true;
	} else {
		header->flags.dataOnDisk = true;
		if (WSA_GetFrameOffset_FromDisk(fileno, header->frames + 1, header->lengthHeader) == 0) header->flags.noAnimation = true;
	}

	{
		uint8 *b;
		b = buffer + header->bufferLength - lengthFirstFrame;

		File_Seek(fileno, lengthHeader + lengthOffsets + lengthPalette, 0);
		File_Read(fileno, b, lengthFirstFrame);
		File_Close(fileno);

		if (!header->flags.hasNoFirstFrame)
			Format80_Decode(buffer, b, header->bufferLength);
	}
#ifdef TOS
	if (allowPlanar && !header->flags.hasNoFirstFrame &&
	    WSA_PreparePlanar(wsa, header->width, header->height))
		WSA_SavePlanar(header, planarFilename);
#endif
	return wsa;
}

void *WSA_LoadFile(const char *filename, void *wsa, uint32 wsaSize, bool reserveDisplayFrame, bool allowPlanar)
{
	return WSA_LoadFileInternal(filename, wsa, wsaSize, reserveDisplayFrame, allowPlanar, WSA_PLANAR_COMPACT, false);
}
#endif

#ifdef TOS
#ifdef WSA_ENABLE_LEGACY
void *WSA_LoadIntro(const char *filename, bool reserveDisplayFrame, uint16 x)
{
	if (x != 0 && x != 8) {
		Warning("Intro WSA %s: unsupported native x position\n", filename);
		return NULL;
	}
	return WSA_LoadFileInternal(filename, NULL, 1, reserveDisplayFrame, true,
	    x == 8 ? WSA_PLANAR_INTRO_CENTER : WSA_PLANAR_INTRO_LEFT, false);
}
#endif

void *WSA_LoadInstalledCutscene(const char *filename, uint16 x, bool intro)
{
	char cache[13];
	WSAHeader *header;
	WSAPlanarLayout layout = x == 8 ? WSA_PLANAR_INTRO_CENTER : WSA_PLANAR_INTRO_LEFT;

	if ((x != 0 && x != 8) ||
#ifndef ATARI_ST_ONLY
	    !Video_Atari_CursorDirect() ||
#endif
	    !WSA_PlanarFilename(filename, cache)) return NULL;
#ifdef WSA_ENABLE_LEGACY
	VARIABLE_NOT_USED(intro);
	header = WSA_LoadPlanar(filename, cache, NULL, 0, layout, false);
	if (header != NULL && header->intro == layout) return header;
	WSA_Unload(header);
	Warning("Planar WSA %s: run INSTALL.TOS for this video mode\n", filename);
	return NULL;
#else
	header = WSA_OpenStream(filename, layout, intro);
	return header;
#endif
}

#ifdef WSA_ENABLE_LEGACY
static bool WSA_PresentPreviewFrame(const WSAHeader *header,
	uint16 x, uint16 y, uint16 width, uint16 height)
{
	if (header != NULL
#ifdef WSA_ENABLE_LEGACY
	    && header->planar != NULL
#endif
	) {
		if (header->width == width && header->height == height)
			return Video_Atari_PresentPlanarRect(header->planar->frames[0],
			    header->planar->groups * 8, x, y, width, height);
		else
			Warning("Planar WSA %s: preview does not match the pane dimensions\n", header->filename);
	}
	return false;
}

#ifdef WSA_ENABLE_LEGACY
bool WSA_PresentPlanarPreview(const char *filename, void *workspace, uint32 workspaceSize,
	uint16 x, uint16 y, uint16 width, uint16 height)
{
	WSAHeader *header = WSA_LoadFileInternal(filename, workspace, workspaceSize,
	    false, true, WSA_PLANAR_COMPACT, true);
	bool presented = WSA_PresentPreviewFrame(header, x, y, width, height);
	WSA_Unload(header);
	return presented;
}
#endif
#endif

static WSAHeader *WSA_LoadInstalledInternal(const char *filename, bool firstOnly)
{
#ifdef WSA_ENABLE_LEGACY
	char planarFilename[13];
	WSAHeader *header;

	if (filename == NULL ||
#ifndef ATARI_ST_ONLY
	    !Video_Atari_CursorDirect() ||
#endif
	    !WSA_PlanarFilename(filename, planarFilename)) return NULL;
	header = WSA_LoadPlanar(filename, planarFilename, NULL, 0, WSA_PLANAR_COMPACT, firstOnly);
	if (header == NULL) Warning("Planar WSA %s: run INSTALL.TOS for this video mode\n", filename);
	return header;
#else
	VARIABLE_NOT_USED(firstOnly);
	return filename == NULL ? NULL : WSA_OpenStream(filename, WSA_PLANAR_COMPACT, false);
#endif
}

void *WSA_LoadInstalled(const char *filename, uint16 width, uint16 height)
{
	WSAHeader *header = WSA_LoadInstalledInternal(filename, false);

	if (header == NULL || (header->width == width && header->height == height))
		return header;
	Warning("Planar WSA %s: recording does not match the pane dimensions\n", filename);
	WSA_Unload(header);
	return NULL;
}

bool WSA_PresentInstalledPreview(const char *filename, uint16 x, uint16 y,
	uint16 width, uint16 height)
{
	WSAHeader *header = WSA_LoadInstalledInternal(filename, true);
#ifdef WSA_ENABLE_LEGACY
	bool presented = WSA_PresentPreviewFrame(header, x, y, width, height);
#else
	bool presented = false;
	if (header != NULL && header->width == width && header->height == height) {
		uint16 mask[SCREEN_WIDTH / 16] = {0};
		uint16 padding = (16 - width) & 15;
		/* A zero mask stride repeats the same protection row. */
		mask[header->stream->groups - 1] = (1u << padding) - 1;
		presented = WSA_DisplayStreamFrame(header, 0, x, y, SCREEN_0,
		    padding ? mask : NULL, 0);
	}
#endif
	WSA_Unload(header);
	return presented;
}

#ifdef WSA_ENABLE_LEGACY
static void WSA_EncodePlanarFrame(const uint8 *chunky,
	uint16 *pixels, uint16 width, uint16 height, WSAPlanarLayout intro)
{
	uint16 left = intro == WSA_PLANAR_INTRO_CENTER ? 8 : 0;
	const AtariDitherSource source = {chunky, intro ? SCREEN_WIDTH : width,
	    height, SCREEN_WIDTH, -(int16)left, 0, 1, 1};
	Video_Atari_PreparePlanar(&source, NULL, pixels);
	uint16 canvasWidth = intro ? SCREEN_WIDTH : (width + 15) & ~15;
	if (intro || width != canvasWidth) {
		uint16 stride = canvasWidth / 4;
		/* Border black is a native pen, not the current mapping of slot zero. */
		if (left != 0)
			Video_Atari_PaintPlanar(pixels, stride, 0, 0, left, height, NULL, 0, 0, 0, 0);
		if (left + width < canvasWidth)
			Video_Atari_PaintPlanar(pixels, stride, left + width, 0,
			    canvasWidth - left - width, height, NULL, 0, 0, 0, 0);
	}
}

typedef struct WSAFrameStream {
	uint8 *offsets;
	uint8 file;
	uint32 end;
	uint32 paletteBytes;
} WSAFrameStream;

static void WSA_CloseFrameStream(WSAFrameStream *stream)
{
	if (stream->offsets == NULL) return;
	File_Close(stream->file);
	free(stream->offsets);
}

/* Keep one source open at a time: the file layer shares its PAK stream. */
static bool WSA_OpenFrameStream(WSAFrameStream *stream, const WSAHeader *header)
{
	uint32 bytes = ((uint32)header->frames + 2) * 4;
	uint32 start;

	if (!header->flags.dataOnDisk || header->frames <= 1) return true;
	stream->offsets = malloc(bytes);
	if (stream->offsets == NULL) return false;
	stream->file = File_Open(header->filename, FILE_MODE_READ);
	if (stream->file == FILE_INVALID) return false;
	stream->paletteBytes = header->flags.hasPalette ? 0x300 : 0;
	stream->end = File_GetSize(stream->file);
	if (stream->end < header->lengthHeader + bytes + stream->paletteBytes) return false;
	stream->end -= stream->paletteBytes;
	if (File_Seek(stream->file, header->lengthHeader, 0) != header->lengthHeader ||
	    File_Read(stream->file, stream->offsets, bytes) != bytes) return false;
	start = READ_LE_UINT32(stream->offsets + 4);
	if (start < header->lengthHeader + bytes || start >= stream->end) return false;
	start += stream->paletteBytes;
	return File_Seek(stream->file, start, 0) == start;
}

static bool WSA_ReadSequentialFrame(const WSAFrameStream *stream, WSAHeader *header,
	uint16 frame, uint8 *dst)
{
	uint32 start, end, length;
	uint8 *buffer;

	if (stream->offsets == NULL) return WSA_GotoNextFrame(header, frame, dst);
	start = READ_LE_UINT32(stream->offsets + (uint32)frame * 4);
	end = READ_LE_UINT32(stream->offsets + ((uint32)frame + 1) * 4);
	if (end <= start || end > stream->end) return false;
	length = end - start;
	if (length > header->bufferLength) return false;
	buffer = header->buffer + header->bufferLength - length;
	if (File_Read(stream->file, buffer, length) != length) return false;
	WSA_DecodeFrame(header, buffer, dst);
	return true;
}

#ifdef ATARI_WSA_INSTALLER
static uint32 WSA_EncodeWordDelta(uint16 *dst, const uint16 *previous, const uint16 *next,
	uint16 groups, uint16 height, bool mono)
{
	uint16 step = mono ? 2 : 4;
	uint16 width = groups * step, rows = mono ? height * 2 : height;
	uint16 end = 0;
	uint32 words = 0;

	for (uint16 row = 0; row < rows; row++, previous += width, next += width) {
		for (uint16 col = 0; col < width;) {
			if (!memcmp(previous + col, next + col, step * sizeof(*dst))) {
				col += step;
				continue;
			}
			uint16 first = col;
			do {
				col += step;
			} while (col < width && memcmp(previous + col, next + col, step * sizeof(*dst)));
			if (dst != NULL) {
				dst[words] = row * width + first - end;
				dst[words + 1] = col - first;
				for (uint16 i = first; i < col; i++)
					dst[words + 2 + i - first] = previous[i] ^ next[i];
			}
			words += 2 + col - first;
			end = row * width + col;
		}
	}
	if (dst != NULL) dst[words] = dst[words + 1] = 0;
	return (words + 2) * sizeof(*dst);
}
#endif

static uint32 WSA_EncodeRecordingDelta(const WSAPlanarRecording *recording, uint16 *dst,
	const uint16 *target, uint16 height)
{
#ifdef ATARI_WSA_INSTALLER
	if (recording->wordRuns)
		return WSA_EncodeWordDelta(dst, recording->pixels, target, recording->groups,
			height, Video_Atari_Mono());
#endif
	return Video_Atari_EncodePlanarDelta(dst, recording->pixels, target, recording->groups, height);
}

static bool WSA_PreparePlanarSeeded(void *wsa, uint16 width, uint16 height, const uint8 *seed,
	bool installing)
{
	WSAHeader *header = wsa;
	WSAPlanarRecording *recording = NULL;
	WSAFrameStream stream = {0};
	uint8 *chunky = NULL, *saved = NULL, *image;
	uint16 *next = NULL, *deltaScratch = NULL;
	uint32 bytes, recordedBytes = 0;
	uint16 frame;
	bool ready = false;

	if (header == NULL || !Video_Atari_CursorDirect()) return false;
	if (header->planar != NULL && header->width == width && header->height == height) return true;
	if (header->width != width || header->height != height || width == 0 ||
	    width > SCREEN_WIDTH || height == 0 || height > SCREEN_HEIGHT ||
	    header->frames == 0 || header->frameCurrent != header->frames ||
	    (header->flags.hasNoFirstFrame && seed == NULL)) {
		Warning("Planar WSA %s: unsupported window or initial state\n", header->filename);
		return false;
	}

	if (installing && !WSA_OpenFrameStream(&stream, header)) goto cleanup;
	recording = calloc(1, sizeof(*recording));
	if (recording == NULL) goto cleanup;
	Video_Atari_GetPlanarCacheInfo(&recording->native);
	recording->groups = header->intro ? SCREEN_WIDTH / 16 : (width + 15) >> 4;
#ifdef ATARI_WSA_INSTALLER
	recording->wordRuns = installing;
#endif
	bytes = (uint32)recording->groups * height * 8;
	recording->frames = calloc((uint32)header->frames + 1, sizeof(*recording->frames));
	recording->pixels = malloc(bytes);
	recording->composed = header->intro ? NULL : malloc(bytes);
	chunky = calloc(SCREEN_WIDTH, height);
	saved = malloc(header->bufferLength);
	next = malloc(bytes);
	if (recording->frames == NULL || recording->pixels == NULL ||
	    (!header->intro && recording->composed == NULL) ||
	    chunky == NULL || saved == NULL || next == NULL) goto cleanup;
	recording->frames[0] = malloc(bytes);
	if (recording->frames[0] == NULL) goto cleanup;
	if (installing) {
		uint16 rows = height;
#ifdef ATARI_WSA_INSTALLER
		if (recording->wordRuns && Video_Atari_Mono()) rows *= 2;
#endif
		/* An extra run costs 4 bytes but skips at least 4 pixel bytes. */
		deltaScratch = malloc(bytes + (uint32)rows * 4 + 4);
		if (deltaScratch == NULL)
			Warning("Planar WSA %s: no delta scratch; using two passes\n", header->filename);
	}

	memcpy(saved, header->buffer, header->bufferLength);
	image = chunky + (header->intro == WSA_PLANAR_INTRO_CENTER ? 8 : 0);
	if (seed != NULL) {
		uint16 row;
		for (row = 0; row < height; row++)
			memcpy(image + (uint32)row * SCREEN_WIDTH, seed + (uint32)row * SCREEN_WIDTH, width);
	}
	if (!header->flags.hasNoFirstFrame)
		Format40_Decode_ToScreen(image, header->buffer, width);
	WSA_EncodePlanarFrame(chunky, recording->pixels, width, height, header->intro);
	memcpy(recording->frames[0], recording->pixels, bytes);
	recordedBytes = bytes;
	for (frame = 1; frame <= header->frames; frame++) {
		uint32 length;
		const uint16 *target = recording->frames[0];
		if (frame < header->frames) {
			bool reserved = header->flags.displayInBuffer;
			bool decoded;
			header->flags.displayInBuffer = false;
			decoded = WSA_ReadSequentialFrame(&stream, header, frame, image);
			header->flags.displayInBuffer = reserved;
			if (!decoded) break;
			WSA_EncodePlanarFrame(chunky, next, width, height, header->intro);
			target = next;
		}
		length = WSA_EncodeRecordingDelta(recording, deltaScratch, target, height);
		recording->frames[frame] = malloc(length);
		if (recording->frames[frame] == NULL) break;
		if (deltaScratch != NULL) {
			memcpy(recording->frames[frame], deltaScratch, length);
		} else {
			WSA_EncodeRecordingDelta(recording, recording->frames[frame], target, height);
		}
		memcpy(recording->pixels, target, bytes);
		recordedBytes += length;
	}
	memcpy(header->buffer, saved, header->bufferLength);
	if (frame > header->frames) {
		header->planar = recording;
		ready = true;
		Debug("Planar WSA %s: %u frames, %lu recording bytes\n",
		      header->filename, header->frames, (unsigned long)recordedBytes);
	}
cleanup:
	WSA_CloseFrameStream(&stream);
	free(chunky);
	free(saved);
	free(next);
	free(deltaScratch);
	if (!ready) {
		WSA_FreePlanar(recording, header->frames);
		Warning("Planar WSA %s: preparation failed; retaining original playback\n", header->filename);
	}
	return ready;
}

bool WSA_PreparePlanar(void *wsa, uint16 width, uint16 height)
{
	return WSA_PreparePlanarSeeded(wsa, width, height, NULL, false);
}

bool WSA_IsContinuation(void *wsa)
{
	WSAHeader *header = wsa;
	return header != NULL && header->flags.hasNoFirstFrame;
}

static bool WSA_DecodePredecessors(const WSAHeader *header, const char *const *predecessors,
	uint16 count, uint8 *seed, bool installing)
{
	uint16 source;

	if (header == NULL || !header->flags.hasNoFirstFrame || predecessors == NULL ||
	    count == 0 ||
	    header->width == 0 || header->width > SCREEN_WIDTH ||
	    header->height == 0 || header->height > SCREEN_HEIGHT) {
		Warning("Planar WSA: invalid continuation source chain\n");
		return false;
	}
	for (source = 0; source < count; source++) {
		WSAHeader *previous;
		WSAFrameStream stream = {0};
		uint16 frame;
		if (!File_Exists(predecessors[source])) {
			Warning("Planar WSA %s: missing predecessor %s\n", header->filename, predecessors[source]);
			return false;
		}
		previous = WSA_LoadFile(predecessors[source], NULL, 1, false, false);
		if (previous == NULL) return false;
		if (previous->width != header->width || previous->height != header->height ||
		    (source == 0 && previous->flags.hasNoFirstFrame)) {
			Warning("Planar WSA %s: incompatible predecessor %s\n", header->filename, predecessors[source]);
			WSA_Unload(previous);
			return false;
		}
		if (!previous->flags.hasNoFirstFrame) {
			for (uint16 y = 0; y < header->height; y++)
				memset(seed + (uint32)y * SCREEN_WIDTH, 0, header->width);
			Format40_Decode_ToScreen(seed, previous->buffer, previous->width);
		}
		frame = 1;
		if (!installing || WSA_OpenFrameStream(&stream, previous)) {
			for (; frame < previous->frames; frame++) {
				if (!WSA_ReadSequentialFrame(&stream, previous, frame, seed)) break;
			}
		}
		WSA_CloseFrameStream(&stream);
		if (frame < previous->frames) {
			Warning("Planar WSA %s: cannot decode predecessor %s\n", header->filename, predecessors[source]);
			WSA_Unload(previous);
			return false;
		}
		WSA_Unload(previous);
	}
	return true;
}

static bool WSA_PrepareContinuation(void *wsa, const char *const *predecessors, uint16 count,
	bool installing)
{
	WSAHeader *header = wsa;
	uint8 *seed;
	bool ready;

	if (header == NULL || header->height == 0 || header->height > SCREEN_HEIGHT) return false;
	if (header->planar != NULL) return true;
	seed = calloc(SCREEN_WIDTH, header->height);
	if (seed == NULL) {
		Warning("Planar WSA %s: cannot allocate continuation seed\n", header->filename);
		return false;
	}
	ready = WSA_DecodePredecessors(header, predecessors, count, seed, installing) &&
	    WSA_PreparePlanarSeeded(wsa, header->width, header->height, seed, installing);
	free(seed);
	return ready;
}

bool WSA_PreparePlanarContinuation(void *wsa, const char *const *predecessors, uint16 count)
{
	WSAHeader *header = wsa;
	char cache[13];

	if (header == NULL || !WSA_PlanarFilename(header->filename, cache)) return false;
	if (header->planar != NULL) return true;
	if (!WSA_PrepareContinuation(wsa, predecessors, count, false)) return false;
	WSA_SavePlanar(header, cache);
	return true;
}

bool WSA_Install(const char *filename, int16 screenX, const char *const *predecessors, uint16 count)
{
	WSAPlanarLayout layout = WSA_PLANAR_COMPACT;
	WSAHeader *header;
	char cache[13];
	bool saved;

	if (!WSA_PlanarFilename(filename, cache)) {
		Warning("Planar WSA %s: unsupported cache filename\n", filename);
		return false;
	}
	if (screenX == 0) layout = WSA_PLANAR_INTRO_LEFT;
	if (screenX == 8) layout = WSA_PLANAR_INTRO_CENTER;
	header = WSA_LoadFileInternal(filename, NULL, 1, false, false, layout, false);
	if (header == NULL) return false;
	saved = (header->flags.hasNoFirstFrame ?
	    WSA_PrepareContinuation(header, predecessors, count, true) :
	    WSA_PreparePlanarSeeded(header, header->width, header->height, NULL, true)) &&
	    WSA_SavePlanar(header, cache);
	WSA_Unload(header);
	return saved;
}

#endif

bool WSA_PresentPlanarRegion(void *wsa, uint16 x, uint16 y,
                            uint16 left, uint16 top, uint16 width, uint16 height)
{
	WSAHeader *header = wsa;
#ifndef WSA_ENABLE_LEGACY
	if (header == NULL || header->stream->stage == NULL ||
	    (uint32)left + width > header->width || (uint32)top + height > header->height ||
	    (uint32)x + header->width > SCREEN_WIDTH || (uint32)y + header->height > SCREEN_HEIGHT)
		return false;
	return Video_Atari_PresentPlanarSubRect(
	    header->stream->stage + (uint32)top * header->stream->groups * 4,
	    header->stream->groups * 8, left + (header->intro == WSA_PLANAR_INTRO_CENTER ? 8 : 0),
	    x + left, y + top, width, height);
#else
	if (header == NULL ||
#ifdef WSA_ENABLE_LEGACY
	    header->planar == NULL ||
#endif
	    (uint32)left + width > header->width || (uint32)top + height > header->height ||
	    (uint32)x + header->width > SCREEN_WIDTH || (uint32)y + header->height > SCREEN_HEIGHT)
		return false;
	if (header->intro) WSA_RetainIntroFrame(header);
	return Video_Atari_PresentPlanarSubRect(
	    header->planar->pixels + (uint32)top * header->planar->groups * 4,
	    header->planar->groups * 8, left + (header->intro == WSA_PLANAR_INTRO_CENTER ? 8 : 0),
	    x + left, y + top, width, height);
#endif
}

#ifdef WSA_ENABLE_LEGACY
bool WSA_PresentPlanar(void *wsa, uint16 x, uint16 y,
                       const uint16 *overlay, const uint16 *masks, bool force)
{
	WSAHeader *header = wsa;
	WSAPlanarRecording *recording;
	uint16 row = 0, stride;

	if (header == NULL ||
#ifdef WSA_ENABLE_LEGACY
	    header->planar == NULL ||
#endif
	    (uint32)x + header->width > SCREEN_WIDTH ||
	    (uint32)y + header->height > SCREEN_HEIGHT ||
	    (overlay == NULL) != (masks == NULL)) return false;
	recording = header->planar;
	if (header->intro) {
		if (x != (header->intro == WSA_PLANAR_INTRO_CENTER ? 8 : 0) || overlay != NULL) {
			Warning("Intro WSA %s: unsupported native publication\n", header->filename);
			return false;
		}
		WSA_RetainIntroFrame(header);
		return Video_Atari_PresentPlanarRect(recording->pixels, SCREEN_WIDTH / 2,
		    0, y, SCREEN_WIDTH, header->height);
	}
	stride = recording->groups * 8;
	/* SCREEN_1 holds WSA data, not a shadow of this retained planar window. */
	for (row = 0; row < header->height; row++) {
		uint32 dirty = g_dirty_blocks[y + row] >> (x >> 4);
		if ((x & 15) != 0) dirty |= dirty >> 1;
		recording->dirty[row] |= dirty & ((1UL << recording->groups) - 1);
	}
	row = 0;
	while (row < header->height) {
		uint32 dirty = force ? (1UL << recording->groups) - 1 : recording->dirty[row];
		uint16 bottom = row + 1, first = 0;

		while (bottom < header->height &&
		       (force || recording->dirty[bottom] == dirty)) bottom++;
		while (dirty != 0) {
			uint16 end, offset;
			while ((dirty & (1UL << first)) == 0) first++;
			end = first + 1;
			while (end < recording->groups && (dirty & (1UL << end)) != 0) end++;
			dirty &= ~(((1UL << (end - first)) - 1) << first);
			Video_Atari_CopyPlanar(recording->composed, stride / 2, first * 16, row,
			    recording->pixels, stride / 2, first * 16, row, (end - first) * 16, bottom - row);
			offset = Video_Atari_PlanarOffset(stride / 2, first * 16, row);
			if (overlay != NULL)
				Video_Atari_MergePlanarRows(recording->composed + offset, stride / 2,
				    overlay + offset, stride / 2, masks + row * recording->groups + first,
				    recording->groups, end - first, bottom - row);
			if (!Video_Atari_PresentPlanarRect(recording->composed + offset,
			        stride, x + first * 16, y + row,
			        min((end - first) * 16, header->width - first * 16), bottom - row)) return false;
			first = end;
		}
		while (row < bottom) recording->dirty[row++] = 0;
	}
	return true;
}
#endif
#endif

/**
 * Unload the WSA.
 * @param wsa The pointer to the WSA.
 */
void WSA_Unload(void *wsa)
{
	WSAHeader *header = (WSAHeader *)wsa;

	if (wsa == NULL) return;
#ifdef TOS
#ifdef WSA_ENABLE_LEGACY
	WSA_FreePlanar(header->planar, header->frames);
	header->planar = NULL;
#else
	AtariAsset_Close(header->stream->file);
	if (header->stream != s_introStream) {
		free(header->stream->stage);
		free(header->stream);
	}
	free(wsa);
	return;
#endif
#endif
	if (!header->flags.malloced) return;

	free(wsa);
}

#ifdef WSA_ENABLE_LEGACY
/**
 * Draw a frame on the buffer.
 * @param x The X-position to start drawing.
 * @param y The Y-position to start drawing.
 * @param width The width of the image.
 * @param height The height of the image.
 * @param windowID The windowID.
 * @param screenID the screen to write to
 * @param src The source for the frame.
 */
static void WSA_DrawFrame(int16 x, int16 y, int16 width, int16 height, uint16 windowID, uint8 *src, Screen screenID)
{
	int16 left;
	int16 right;
	int16 top;
	int16 bottom;
	int16 skipBefore;
	int16 skipAfter;
	uint8 *dst;

	dst = GFX_Screen_Get_ByIndex(screenID);

	left   = g_widgetProperties[windowID].xBase << 3;
	right  = left + (g_widgetProperties[windowID].width << 3);
	top    = g_widgetProperties[windowID].yBase;
	bottom = top + g_widgetProperties[windowID].height;

	if (y - top < 0) {
		if (y - top + height <= 0) return;
		height += y - top;
		src += (top - y) * width;
		y += top - y;
	}

	if (bottom - y <= 0) return;
	height = min(bottom - y, height);

	skipBefore = 0;
	if (x - left < 0) {
		skipBefore = left - x;
		x += skipBefore;
		width -= skipBefore;
	}

	skipAfter = 0;
	if (right - x <= 0) return;
	if (right - x < width) {
		skipAfter = width - right + x;
		width = right - x;
	}

	dst += y * SCREEN_WIDTH + x;


	while (height-- != 0) {
		src += skipBefore;
		memcpy(dst, src, width);
		src += width + skipAfter;
		dst += SCREEN_WIDTH;
	}
}

#endif

/**
 * Display a frame.
 * @param wsa The pointer to the WSA.
 * @param frameNext The next frame to display.
 * @param posX The X-position of the WSA.
 * @param posY The Y-position of the WSA.
 * @param screenID The screenID to draw on.
 * @return False on failure, true on success.
 */
bool WSA_DisplayFrame(void *wsa, uint16 frameNext, uint16 posX, uint16 posY, Screen screenID)
{
#ifndef WSA_ENABLE_LEGACY
	return WSA_DisplayMaskedFrame(wsa, frameNext, posX, posY, screenID, NULL);
#else
	WSAHeader *header = (WSAHeader *)wsa;
	uint8 *dst = NULL;

	int16 i;
	uint16 frame;
	int16 frameDiff;
	int16 direction;
	int16 frameCount;

	if (wsa == NULL) return false;
	if (frameNext >= header->frames) return false;
#ifdef TOS
	if (
#ifdef WSA_ENABLE_LEGACY
	    header->planar != NULL &&
#endif
	    header->intro &&
	    (posX != (header->intro == WSA_PLANAR_INTRO_CENTER ? 8 : 0) ||
	     (uint32)posY + header->height > SCREEN_HEIGHT)) {
		Warning("Intro WSA %s: unsupported screen position\n", header->filename);
		return false;
	}
#endif

#ifdef WSA_ENABLE_LEGACY
#ifdef TOS
	if (header->planar == NULL)
#endif
	{
		if (header->flags.displayInBuffer) {
			dst = (uint8 *)wsa + sizeof(WSAHeader);
		} else {
			dst = GFX_Screen_Get_ByIndex(screenID);
			dst += posX + posY * SCREEN_WIDTH;
		}
	}
#endif

#ifdef TOS
	if (
#ifdef WSA_ENABLE_LEGACY
	    header->planar != NULL &&
#endif
	    header->intro) {
		WSAPlanarRecording *recording = header->planar;
		if (screenID == SCREEN_0 || (screenID == SCREEN_ACTIVE && GFX_Screen_IsActive(SCREEN_0))) {
			uint16 *screen = Video_Atari_LiveBegin(0, posY, SCREEN_WIDTH, header->height);
			if (recording->screen != screen) {
				WSA_RetainIntroFrame(header);
				/* Seed live playback from the verified frame, not the off-screen accumulator. */
				memcpy(screen, header->frameCurrent == header->frames ?
				    recording->frames[0] : recording->pixels,
				    (uint32)recording->groups * header->height * 8);
				recording->screen = screen;
			}
		} else {
			WSA_RetainIntroFrame(header);
		}
	}
#endif

	if (header->frameCurrent == header->frames) {
#ifdef TOS
#ifdef WSA_ENABLE_LEGACY
		if (header->planar != NULL)
#endif
		{
			WSAPlanarRecording *recording = header->planar;
			uint16 row;
			if (recording->screen == NULL)
				memcpy(recording->pixels, recording->frames[0],
				    (uint32)recording->groups * header->height * 8);
			for (row = 0; row < header->height; row++)
				recording->dirty[row] = (1UL << recording->groups) - 1;
		}
#ifdef WSA_ENABLE_LEGACY
		else
#endif
#endif
#ifdef WSA_ENABLE_LEGACY
		{
			if (!header->flags.hasNoFirstFrame) {
				if (!header->flags.displayInBuffer) {
					Format40_Decode_ToScreen(dst, header->buffer, header->width);
				} else {
					Format40_Decode(dst, header->buffer);
				}
			}
		}
#endif

		header->frameCurrent = 0;
	}

	frameDiff = abs(header->frameCurrent - frameNext);
	direction = 1;

	if (frameNext > header->frameCurrent) {
		frameCount = header->frames - frameNext + header->frameCurrent;

		if (frameCount < frameDiff && !header->flags.noAnimation) {
			direction = -1;
		} else {
			frameCount = frameDiff;
		}
	} else {
		frameCount = header->frames - header->frameCurrent + frameNext;

		if (frameCount < frameDiff && !header->flags.noAnimation) {
		} else {
			direction = -1;
			frameCount = frameDiff;
		}
	}

	frame = header->frameCurrent;
	if (direction > 0) {
		for (i = 0; i < frameCount; i++) {
			frame += direction;

			WSA_GotoNextFrame(wsa, frame, dst);

			if (frame == header->frames) frame = 0;
		}
	} else {
		for (i = 0; i < frameCount; i++) {
			if (frame == 0) frame = header->frames;

			WSA_GotoNextFrame(wsa, frame, dst);

			frame += direction;
		}
	}

	header->frameCurrent = frameNext;

#ifdef TOS
#ifdef WSA_ENABLE_LEGACY
	if (header->planar != NULL)
#endif
	{
		if (header->intro) {
			if (header->planar->screen != NULL)
				Video_Atari_LiveEnd(0, posY, SCREEN_WIDTH, header->height);
			return true;
		}
		if ((screenID == SCREEN_0 || (screenID == SCREEN_ACTIVE && GFX_Screen_IsActive(SCREEN_0))) &&
		    !WSA_PresentPlanar(wsa, posX, posY, NULL, NULL, false)) {
			Warning("Planar WSA %s: presentation failed\n", header->filename);
			return false;
		}
		return true;
	}
#endif
#ifdef WSA_ENABLE_LEGACY
	if (header->flags.displayInBuffer) {
		WSA_DrawFrame(posX, posY, header->width, header->height, 0, dst, screenID);
	}

	GFX_Screen_SetDirtySource(DIRTY_SRC_WSA);
	GFX_Screen_SetDirty(screenID, posX, posY, posX + header->width, posY + header->height);
#if defined(TOS) && !defined(ATARI_ST_ONLY)
	/* ST/STE present mode is write-through: whichever path ran above, the
	 * chunky SCREEN_0 shadow now holds the frame -- later WSAs in the same
	 * scene XOR-decode against it -- so convert it to the planar screen
	 * from there. It clears the dirty blocks it covered itself (it may
	 * widen the rectangle to whole 16px groups first, which is safe here
	 * since it is reading from SCREEN_0 itself, not a private buffer).
	 * Doing this here rather than in WSA_DrawFrame() covers the in-place
	 * decode variant too, and runs after the SetDirty above rather than
	 * before it. */
	if (GFX_Screen_Resolve(screenID) == SCREEN_0) {
		const uint8 *screen0 = GFX_Screen_Get_ByIndex(SCREEN_0);

		Video_Atari_PresentChunky(screen0 + posY * SCREEN_WIDTH + posX,
		                         SCREEN_WIDTH, posX, posY,
		                         header->width, header->height);
	}
#endif
	return true;
#endif
#endif
}
