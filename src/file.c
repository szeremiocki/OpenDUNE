/** @file src/file.c %File access routines. */

#ifdef OSX
#include <CoreFoundation/CoreFoundation.h>
#endif /* OSX */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#ifdef ATARI_LIBCMINI
#include <mint/osbind.h>
#endif
#ifdef __WATCOMC__
#include <dos.h>
#include <direct.h>
#endif /* __WATCOMC__ */
#include "multichar.h"
#include "types.h"
#include "os/endian.h"
#include "os/error.h"
#include "os/file.h"
#include "os/math.h"
#include "os/strings.h"
#include "os/readdir.h"

#include "file.h"
#include "atari_pack.h"
#include <limits.h>

#include "config.h"
#include "inifile.h"

#ifdef __HAIKU__
#include <FindDirectory.h>
#include <StorageDefs.h>
#endif /* HAIKU */

/* Set DUNE_DATA_DIR at compile time.  e.g. */
/* #define DUNE_DATA_DIR "/usr/local/share/opendune" */

#ifndef DUNE_DATA_DIR
#if defined(TOS) || defined(DOS)
#define DUNE_DATA_DIR "DATA"
#elif defined(__HAIKU__)
#define DUNE_DATA_DIR ""
#else
#define DUNE_DATA_DIR "./data"
#endif
#endif

static char g_dune_data_dir[1024] = DUNE_DATA_DIR;
static char g_personal_data_dir[1024] = ".";

/* In order to avoid to open/close the same .PAK file multiple time
 * in a row, we cache the last opened PAK file.
 * DUNE II code is very conservative about file access, and only open
 * one file at once. */
static FILE * s_currentPakFp = NULL;
static const FileInfo *s_currentPakInfo = NULL;

static FileInfo *FileInfo_Find_ByName(const char *filename, FileInfo **pakInfo);


/**
 * Extensions to stdio.h
 */

/**
 * Read a uint32 value from a little endian file.
 */
bool fread_le_uint32(uint32 *value, FILE *stream)
{
	uint8 buffer[4];
	if (value == NULL) return false;
	if (fread(buffer, 1, 4, stream) != 4) return false;
	*value = READ_LE_UINT32(buffer);
	return true;
}

/**
 * Read a uint16 value from a little endian file.
 */
bool fread_le_uint16(uint16 *value, FILE *stream)
{
	uint8 buffer[2];
	if (value == NULL) return false;
	if (fread(buffer, 1, 2, stream) != 2) return false;
	*value = READ_LE_UINT16(buffer);
	return true;
}

/**
 * Write a uint32 value from a little endian file.
 */
bool fwrite_le_uint32(uint32 value, FILE *stream)
{
	if (putc(value & 0xff, stream) == EOF) return false;
	if (putc((value >> 8) & 0xff, stream) == EOF) return false;
	if (putc((value >> 16) & 0xff, stream) == EOF) return false;
	if (putc((value >> 24) & 0xff, stream) == EOF) return false;
	return true;
}

/**
 * Write a uint16 value from a little endian file.
 */
bool fwrite_le_uint16(uint16 value, FILE *stream)
{
	if (putc(value & 0xff, stream) == EOF) return false;
	if (putc((value >> 8) & 0xff, stream) == EOF) return false;
	return true;
}

enum ConvertCase {
	NO_CONVERT = 0,
	CONVERT_TO_UPPERCASE,
	CONVERT_TO_LOWERCASE
};

static void
File_MakeCompleteFilename(char *buf, size_t len, enum SearchDirectory dir, const char *filename, enum ConvertCase convert)
{
	int j;
	int i = 0;

#if defined(TOS) || defined(DOS)
	if (dir == SEARCHDIR_GLOBAL_DATA_DIR || dir == SEARCHDIR_CAMPAIGN_DIR) {
		/* Note: campaign specific data directory not implemented. */
		i = snprintf(buf, len, "%s\\%s", g_dune_data_dir, filename);
	} else if (dir == SEARCHDIR_PERSONAL_DATA_DIR) {
		i = snprintf(buf, len, "%s\\%s", g_personal_data_dir, filename);
	}
#else
	if (dir == SEARCHDIR_GLOBAL_DATA_DIR || dir == SEARCHDIR_CAMPAIGN_DIR) {
		/* Note: campaign specific data directory not implemented. */
		i = snprintf(buf, len, "%s/%s", g_dune_data_dir, filename);
	} else if (dir == SEARCHDIR_PERSONAL_DATA_DIR) {
		i = snprintf(buf, len, "%s/%s", g_personal_data_dir, filename);
	}
#endif
	buf[len - 1] = '\0';

	if (i > (int)len) {
		Warning("output truncated : %s (%s)\n", buf, filename);
		i = (int)len;
	}
	if (convert != NO_CONVERT) {
		for (j = i - 1; j >= 0; j--) {
			if (buf[j] == '/' || buf[j] == '\\')
				break;
			if (convert == CONVERT_TO_LOWERCASE) {
				if ('A' <= buf[j] && buf[j] <= 'Z')
					buf[j] = buf[j] + 'a' - 'A';
			} else if (convert == CONVERT_TO_UPPERCASE) {
				if ('a' <= buf[j] && buf[j] <= 'z')
					buf[j] = buf[j] - 'a' + 'A';
			}
		}
	}
}

#if defined(ATARI_ASSET_TRACE) && defined(ATARI_LIBCMINI)
static const char *s_traceScene = "startup";
static long s_traceFile = -2;

const char *File_TraceScene(const char *scene)
{
	const char *previous = s_traceScene;
	s_traceScene = scene;
	return previous;
}

static void File_Trace(const char *operation, enum SearchDirectory dir, const char *name,
                       const char *pack, bool success)
{
	static const char *const directories[] = {"absolute", "data", "campaign", "personal"};
	char line[600];
	int length;

	if (s_traceFile == -2) {
		s_traceFile = Fcreate("ASSETTRC.LOG", 0);
		if (s_traceFile < 0) (void)Cconws("Cannot create ASSETTRC.LOG\r\n");
	}
	if (s_traceFile < 0) return;

	length = snprintf(line, sizeof(line), "%s\t%s\t%s\t%s\t%.255s\t%.255s\r\n",
	    s_traceScene, operation, success ? "ok" : "miss", directories[dir],
	    name, pack != NULL ? pack : "-");
	if (length < 0 || (size_t)length >= sizeof(line) ||
	    Fwrite((short)s_traceFile, length, line) != length) {
		Fclose((short)s_traceFile);
		s_traceFile = -1;
		(void)Cconws("Cannot write ASSETTRC.LOG\r\n");
	}
}
#endif

/* Bypass direct-open tracing when resolving a logical file or PAK member. */
static FILE *File_OpenLoose(enum SearchDirectory dir, const char *name, const char *mode)
{
	char filenameComplete[1024];
	FileInfo *fileInfo;
	const char *filename;

	Debug("fopendatadir(%d, %s, %s)\n", dir, name, mode);
	if(dir != SEARCHDIR_PERSONAL_DATA_DIR) {
		fileInfo = FileInfo_Find_ByName(name, NULL);
		if (fileInfo != NULL) {
			/* Take the filename from the FileInfo structure, as it was read
			 * from the data/ directory */
			filename = fileInfo->filename;
		} else {
			filename = name;
		}
		File_MakeCompleteFilename(filenameComplete, sizeof(filenameComplete), dir, filename, NO_CONVERT);
		return fopen(filenameComplete, mode);
	} else {
		FILE *f;
		/* try both in lower and upper case */
		File_MakeCompleteFilename(filenameComplete, sizeof(filenameComplete), dir, name, CONVERT_TO_UPPERCASE);
		f = fopen(filenameComplete, mode);
		if (f != NULL) return f;
		File_MakeCompleteFilename(filenameComplete, sizeof(filenameComplete), dir, name, CONVERT_TO_LOWERCASE);
		return fopen(filenameComplete, mode);
	}
}

/** Open a loose file from the requested directory. */
FILE *fopendatadir(enum SearchDirectory dir, const char *name, const char *mode)
{
	FILE *file = File_OpenLoose(dir, name, mode);
#if defined(ATARI_ASSET_TRACE) && defined(ATARI_LIBCMINI)
	if (mode[0] == 'r') File_Trace("direct", dir, name, NULL, file != NULL);
#endif
	return file;
}

/**
 * Static information about opened files.
 */
typedef struct File {
	FILE *fp;
	uint32 size;
	uint32 start;
	uint32 position;
	const FileInfo * pakInfo;
} File;

static File s_file[FILE_MAX];

/**
 * Information about files in data/ directory
 * and processed content of PAK files.
 */
typedef struct FileInfoLinkedElem {
	struct FileInfoLinkedElem *next;
	FileInfo info;
	char filenamebuffer[1];
} FileInfoLinkedElem;

static FileInfoLinkedElem *s_files_in_root = NULL;

typedef struct PakFileInfoLinkedElem {
	struct PakFileInfoLinkedElem *next;
	FileInfo *pak;
	FileInfo info;
	char filenamebuffer[1];
} PakFileInfoLinkedElem;

static PakFileInfoLinkedElem *s_files_in_pak = NULL;

/**
 * Find the FileInfo for the given filename.
 *
 * @param filename The filename to get the FileInfo for.
 * @return The FileInfo pointer or NULL if not found.
 */
static FileInfo *FileInfo_Find_ByName(const char *filename, FileInfo **pakInfo)
{
	{
		FileInfoLinkedElem *e;
		for (e = s_files_in_root; e != NULL; e = e->next) {
			if (!strcasecmp(e->info.filename, filename)) {
				if (pakInfo) *pakInfo = NULL;
				return &e->info;
			}
		}
	}
	{
		PakFileInfoLinkedElem *e;
		for (e = s_files_in_pak; e != NULL; e = e->next) {
			if (!strcasecmp(e->info.filename, filename)) {
				if (pakInfo) *pakInfo = e->pak;
				return &e->info;
			}
		}
	}
	return NULL;
}

#ifdef ATARI_WSA_INSTALLER
bool File_ForEachGlobalAsset(bool (*visit)(const char *name, const char *pak, void *context), void *context)
{
	FileInfoLinkedElem *loose;
	PakFileInfoLinkedElem *packed;
	for (loose = s_files_in_root; loose != NULL; loose = loose->next) {
		if (FileInfo_Find_ByName(loose->info.filename, NULL) == &loose->info &&
		    !visit(loose->info.filename, NULL, context)) return false;
	}
	for (packed = s_files_in_pak; packed != NULL; packed = packed->next) {
		if (FileInfo_Find_ByName(packed->info.filename, NULL) == &packed->info &&
		    !visit(packed->info.filename, packed->pak->filename, context)) return false;
	}
	return true;
}
#endif

/**
 * Internal function to truly open a file.
 *
 * @param filename The name of the file to open.
 * @param mode The mode to open the file in. Bit 1 means reading, bit 2 means writing.
 * @return An index value refering to the opened file, or FILE_INVALID.
 */
#ifdef ATARI_ST_ONLY
/* Payloads followed by fixed-width entries and an APK1 footer (LE integers). */
typedef struct AtariPackEntry {
	char name[13];
	uint8 disk[8];
} AtariPackEntry;

enum { PACK_COLOUR, PACK_MONO, PACK_NEUTRAL, PACK_MODES, PACK_MAX_ENTRIES = 1024 };
static const char *const s_packNames[] = {
	"INTRO", "MENU", "MENTAT", "BATTLE", "FINAL", "COMMON", "AUDIO",
	"BTSFX", "BTSVA", "BTSVH", "BTSVO", "BTSVF", "BTSVG"
};

static void AtariPack_Name(char name[13], unsigned group, unsigned mode, const char *ext)
{
	snprintf(name, 13, "%s%c.%s", s_packNames[group], "CMX"[mode], ext);
}
#endif

#if defined(ATARI_ST_ONLY) && !defined(ATARI_WSA_INSTALLER)
typedef struct AtariPackIndex {
	AtariPackEntry *entries;
	unsigned count;
	bool checked;
} AtariPackIndex;
static AtariPackIndex s_prepared[ATARI_PACK_BATTLE_SFX][PACK_MODES];
static unsigned s_packMask;
typedef struct AtariResidentAudio {
	uint8 *bank;
	uint32 payloadSize;
	unsigned count;
} AtariResidentAudio;
static AtariResidentAudio s_battleSfx, s_battleSpeech;

static bool AtariPack_Directory(const uint8 footer[8], long size, unsigned *count, long *start)
{
	uint32 n = READ_LE_UINT32(footer + 4);
	if (memcmp(footer, "APK1", 4) != 0 || n > PACK_MAX_ENTRIES) return false;
	*count = n;
	*start = size - 8 - (long)n * (long)sizeof(AtariPackEntry);
	return *start >= 0;
}

static bool AtariPack_ValidEntry(const AtariPackEntry *entry, uint32 limit)
{
	uint32 offset = READ_LE_UINT32(entry->disk), length = READ_LE_UINT32(entry->disk + 4);
	return memchr(entry->name, '\0', sizeof(entry->name)) != NULL &&
	    offset <= limit && length != 0 && length <= limit - offset;
}

bool AtariPack_LoadAudio(unsigned group)
{
	char name[13];
	const bool effects = group == ATARI_PACK_BATTLE_SFX;
	AtariResidentAudio *audio = effects ? &s_battleSfx : &s_battleSpeech;
	const char *kind = effects ? "effects" : "speech";
	FILE *fp;
	uint8 footer[8], *bank = NULL;
	const AtariPackEntry *entries;
	long size, start;
	unsigned count;

	if (audio->bank != NULL) return true;
	AtariPack_Name(name, group, PACK_NEUTRAL, "PAK");
	fp = File_OpenLoose(SEARCHDIR_PERSONAL_DATA_DIR, name, "rb");
	if (fp == NULL) goto fail;
	if (fseek(fp, 0, SEEK_END) != 0 || (size = ftell(fp)) < 8 ||
	    fseek(fp, -8, SEEK_END) != 0 || fread(footer, 1, 8, fp) != 8 ||
	    !AtariPack_Directory(footer, size, &count, &start) || count == 0) goto fail;
	bank = malloc(size);
	if (bank == NULL) {
		Warning("Not enough ST RAM for resident %s (%lu bytes); battle PCM %s disabled.\n",
		    name, (unsigned long)size, kind);
		fclose(fp);
		return false;
	}
	if (fseek(fp, 0, SEEK_SET) != 0 || fread(bank, 1, size, fp) != (size_t)size ||
	    memcmp(bank + size - 8, footer, 8) != 0) goto fail;
	entries = (const AtariPackEntry *)(bank + start);
	for (unsigned i = 0; i < count; i++) {
		if (!AtariPack_ValidEntry(&entries[i], start) || (entries[i].disk[0] & 1) != 0) goto fail;
	}
	fclose(fp);
	*audio = (AtariResidentAudio){bank, start, count};
#if defined(ATARI_ASSET_TRACE) && defined(ATARI_LIBCMINI)
	File_Trace("resident", SEARCHDIR_PERSONAL_DATA_DIR, name, NULL, true);
#endif
	return true;
fail:
	if (fp != NULL) fclose(fp);
	free(bank);
	Warning("Cannot load resident %s; battle PCM %s disabled.\n", name, kind);
	return false;
}

void AtariPack_UnloadBattleSfx(void)
{
	free(s_battleSfx.bank);
	s_battleSfx = (AtariResidentAudio){0};
}

void AtariPack_UnloadAudio(void)
{
	free(s_battleSpeech.bank);
	s_battleSpeech = (AtariResidentAudio){0};
	AtariPack_UnloadBattleSfx();
}

static uint8 *AtariPack_FindResidentAudio(const AtariResidentAudio *audio, const char *name, uint32 *length)
{
	if (audio->bank == NULL) return NULL;
	const AtariPackEntry *entries = (const AtariPackEntry *)(audio->bank + audio->payloadSize);
	for (unsigned i = 0; i < audio->count; i++) {
		const AtariPackEntry *entry = &entries[i];
		if (strcasecmp(entry->name, name) != 0) continue;
		*length = READ_LE_UINT32(entry->disk + 4);
		return audio->bank + READ_LE_UINT32(entry->disk);
	}
	return NULL;
}

uint8 *AtariPack_FindAudio(const char *name, uint32 *length)
{
	uint8 *sample = AtariPack_FindResidentAudio(&s_battleSfx, name, length);
	return sample != NULL ? sample : AtariPack_FindResidentAudio(&s_battleSpeech, name, length);
}

bool AtariPack_HasBattleSfx(void)
{
	return s_battleSfx.bank != NULL;
}

bool AtariPack_OwnsBattleSfx(const void *sample)
{
	return AtariPack_HasBattleSfx() &&
	    (uintptr_t)sample - (uintptr_t)s_battleSfx.bank < s_battleSfx.payloadSize;
}

bool AtariPack_OwnsAudio(const void *sample)
{
	return AtariPack_OwnsBattleSfx(sample) || (s_battleSpeech.bank != NULL &&
	    (uintptr_t)sample - (uintptr_t)s_battleSpeech.bank < s_battleSpeech.payloadSize);
}

unsigned AtariPack_Select(unsigned mask)
{
	unsigned previous = s_packMask;
	unsigned leaving = previous & ~mask;
	s_packMask = mask;
	for (unsigned group = 0; group < ATARI_PACK_BATTLE_SFX; group++) {
		if (!(leaving & ATARI_PACK_BIT(group))) continue;
		for (unsigned mode = 0; mode < PACK_MODES; mode++) {
			AtariPackIndex *index = &s_prepared[group][mode];
			free(index->entries);
			*index = (AtariPackIndex){0};
		}
	}
	return previous;
}

unsigned AtariPack_Add(unsigned mask) { return AtariPack_Select(s_packMask | mask); }

static void AtariPack_ReadIndex(AtariPackIndex *index, const char *name)
{
	FILE *fp = File_OpenLoose(SEARCHDIR_PERSONAL_DATA_DIR, name, "rb");
	AtariPackEntry *entries = NULL;
	uint8 footer[8];
	long size, start;
	unsigned count;

	index->checked = true;
	if (fp == NULL) return;
	if (fseek(fp, 0, SEEK_END) != 0 || (size = ftell(fp)) < 8 ||
	    fseek(fp, -8, SEEK_END) != 0 || fread(footer, 1, 8, fp) != 8 ||
	    !AtariPack_Directory(footer, size, &count, &start) || fseek(fp, start, SEEK_SET) != 0) goto fail;
	if (count == 0) { fclose(fp); return; }
	entries = malloc(count * sizeof(*entries));
	if (entries == NULL || fread(entries, sizeof(*entries), count, fp) != count) goto fail;
	for (unsigned i = 0; i < count; i++) {
		if (!AtariPack_ValidEntry(&entries[i], start)) goto fail;
	}
	index->entries = entries;
	index->count = count;
	fclose(fp);
	return;
fail:
	Warning("Cannot load prepared pack index %s\n", name);
	free(entries);
	fclose(fp);
}
#endif

static uint8 File_FindFreeSlot(void)
{
	for (uint8 slot = 0; slot < FILE_MAX; slot++)
		if (s_file[slot].fp == NULL) return slot;
	Warning("Limit of %d open files reached.\n", FILE_MAX);
	return FILE_INVALID;
}

static uint8 _File_Open(enum SearchDirectory dir, const char *filename, uint8 mode)
{
	FileInfo *fileInfo;
	FileInfo *pakInfo = NULL;
	uint8 fileIndex;

	if ((mode & FILE_MODE_READ_WRITE) == 0) return FILE_INVALID;
	fileIndex = File_FindFreeSlot();
	if (fileIndex == FILE_INVALID) return FILE_INVALID;

	if(mode == FILE_MODE_READ && dir != SEARCHDIR_PERSONAL_DATA_DIR) {
		/* Look in PAK only for READ only files, and not Personnal files */
		fileInfo = FileInfo_Find_ByName(filename, &pakInfo);
		if (fileInfo == NULL) return FILE_INVALID;
		if (pakInfo == NULL) {
			/* Check if we can find the file outside any PAK file */
			s_file[fileIndex].fp = File_OpenLoose(dir, filename, "rb");
			if (s_file[fileIndex].fp == NULL) return FILE_INVALID;

			s_file[fileIndex].start    = 0;
			s_file[fileIndex].position = 0;
			fseek(s_file[fileIndex].fp, 0, SEEK_END);
			s_file[fileIndex].size = ftell(s_file[fileIndex].fp);
			fseek(s_file[fileIndex].fp, 0, SEEK_SET);
		} else {
			/* file is found in PAK */
			if (pakInfo != s_currentPakInfo) {
				if (s_currentPakFp != NULL) fclose(s_currentPakFp);
				s_currentPakFp = File_OpenLoose(dir, pakInfo->filename, "rb");
				s_currentPakInfo = pakInfo;
			}
			s_file[fileIndex].fp = s_currentPakFp;
			if (s_file[fileIndex].fp == NULL) return FILE_INVALID;

			s_file[fileIndex].start    = fileInfo->filePosition;
			s_file[fileIndex].position = 0;
			s_file[fileIndex].size     = fileInfo->fileSize;

			/* Go to the start of the file now */
			fseek(s_file[fileIndex].fp, s_file[fileIndex].start, SEEK_SET);
		}
		s_file[fileIndex].pakInfo = pakInfo;
		return fileIndex;
	}

	/* Check if we can find the file outside any PAK file */
	s_file[fileIndex].fp = File_OpenLoose(dir, filename, (mode == FILE_MODE_WRITE) ? "wb" : ((mode == FILE_MODE_READ_WRITE) ? "wb+" : "rb"));
	if (s_file[fileIndex].fp != NULL) {
		s_file[fileIndex].start    = 0;
		s_file[fileIndex].position = 0;
		s_file[fileIndex].size     = 0;
		s_file[fileIndex].pakInfo  = NULL;

		/* We can only check the size of the file if we are reading (or appending) */
		if ((mode & FILE_MODE_READ) != 0) {
			fseek(s_file[fileIndex].fp, 0, SEEK_END);
			s_file[fileIndex].size = ftell(s_file[fileIndex].fp);
			fseek(s_file[fileIndex].fp, 0, SEEK_SET);
		}

		return fileIndex;
	}
	return FILE_INVALID;
}

#if defined(ATARI_ST_ONLY) && !defined(ATARI_WSA_INSTALLER)
AtariAsset AtariAsset_Open(const char *name, bool mono)
{
	const char *ext = strrchr(name, '.');
	bool audio = ext != NULL && !strcasecmp(ext, ".S6P");
	unsigned mode = audio || (ext != NULL && (!strcasecmp(ext, ".RLE") ||
	    !strcasecmp(ext, ".FNB") || !strcasecmp(ext, ".MCB") ||
	    !strcasecmp(ext, ".PRB") || !strcasecmp(ext, ".SRB") ||
	    !strcasecmp(ext, ".STB") || !strcasecmp(ext, ".HTB")))
	    ? PACK_NEUTRAL : mono ? PACK_MONO : PACK_COLOUR;
	uint8 slot;

	for (unsigned group = 0; group < ATARI_PACK_BATTLE_SFX; group++) {
		AtariPackIndex *index = &s_prepared[group][mode];
		char pack[13];
		if (audio != (group == ATARI_PACK_AUDIO) ||
		    (group != ATARI_PACK_COMMON && !(s_packMask & ATARI_PACK_BIT(group)))) continue;
		AtariPack_Name(pack, group, mode, "PAK");
		if (!index->checked) AtariPack_ReadIndex(index, pack);
		for (unsigned i = 0; i < index->count; i++) {
			const AtariPackEntry *entry = &index->entries[i];
			if (strcasecmp(entry->name, name)) continue;
			slot = File_FindFreeSlot();
			if (slot == FILE_INVALID) return FILE_INVALID;
			FILE *fp = File_OpenLoose(SEARCHDIR_PERSONAL_DATA_DIR, pack, "rb");
			uint32 start = READ_LE_UINT32(entry->disk);
			if (fp != NULL && fseek(fp, start, SEEK_SET) == 0) {
				s_file[slot] = (File){fp, READ_LE_UINT32(entry->disk + 4), start, 0, NULL};
#if defined(ATARI_ASSET_TRACE) && defined(ATARI_LIBCMINI)
				File_Trace("open", SEARCHDIR_PERSONAL_DATA_DIR, name, pack, true);
#endif
				return slot;
			}
			if (fp != NULL) fclose(fp);
			Warning("Cannot open prepared asset %s in %s\n", name, pack);
			break;
		}
	}
	slot = _File_Open(SEARCHDIR_PERSONAL_DATA_DIR, name, FILE_MODE_READ);
#if defined(ATARI_ASSET_TRACE) && defined(ATARI_LIBCMINI)
	File_Trace("open", SEARCHDIR_PERSONAL_DATA_DIR, name, NULL, slot != FILE_INVALID);
#endif
	return slot;
}

bool AtariAsset_Seek(AtariAsset file, long offset, int origin)
{
	File *f;
	long base;
	if (file >= FILE_MAX || s_file[file].fp == NULL) return false;
	f = &s_file[file];
	switch (origin) {
		case SEEK_SET: base = 0; break;
		case SEEK_CUR: base = f->position; break;
		case SEEK_END: base = f->size; break;
		default: return false;
	}
	if (offset < -base || offset > (long)f->size - base) return false;
	base += offset;
	if (fseek(f->fp, f->start + base, SEEK_SET) != 0) return false;
	f->position = base;
	return true;
}
#endif

#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
typedef struct AtariPackOutput {
	AtariPackEntry *entries;
	unsigned count, capacity;
	bool staged;
} AtariPackOutput;
static AtariPackOutput s_packOutputs[ATARI_PACK_COUNT][PACK_MODES];
static unsigned s_installPack;
static const char s_packScratch[] = "ODASSET.$$$";

static void AtariPack_WriteLE32(uint8 dst[4], uint32 value)
{
	for (unsigned i = 0; i < 4; i++, value >>= 8) dst[i] = value & 0xff;
}

void AtariPack_InstallGroup(unsigned group) { s_installPack = group; }

FILE *AtariPack_InstallOpen(const char *name)
{
	(void)name;
	return fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, s_packScratch, "wb");
}

bool AtariPack_InstallClose(const char *name, FILE *file, bool ok)
{
	const char *ext = strrchr(name, '.');
	unsigned mode = PACK_NEUTRAL, group = s_installPack;
	AtariPackOutput *out;
	FILE *src = NULL, *dst = NULL;
	char pack[13];
	long size, offset, padding;
	uint8 buf[2048];

	if (file == NULL) return false;
	if (fclose(file) != 0) ok = false;
	if (!ok || ext == NULL || strlen(name) >= sizeof(out->entries[0].name)) goto fail;
	if (!strcasecmp(ext, ".S6P") && group < ATARI_PACK_BATTLE_SFX) group = ATARI_PACK_AUDIO;
	else if (!strcasecmp(ext, ".PWM") || !strcasecmp(ext, ".CRM") || !strncasecmp(ext, ".PM", 3)) mode = PACK_MONO;
	else if (!strcasecmp(ext, ".PWS") || !strcasecmp(ext, ".CRP") || !strncasecmp(ext, ".PC", 3)) mode = PACK_COLOUR;
	out = &s_packOutputs[group][mode];
	for (unsigned i = 0; i < out->count; i++)
		if (!strcasecmp(out->entries[i].name, name)) goto fail;
	if (out->count == PACK_MAX_ENTRIES) goto fail;
	if (out->count == out->capacity) {
		unsigned cap = out->capacity ? out->capacity * 2 : 16;
		AtariPackEntry *entries = realloc(out->entries, cap * sizeof(*entries));
		if (entries == NULL) goto fail;
		out->entries = entries;
		out->capacity = cap;
	}
	AtariPack_Name(pack, group, mode, "NEW");
	src = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, s_packScratch, "rb");
	if (src == NULL || fseek(src, 0, SEEK_END) != 0 || (size = ftell(src)) <= 0 ||
	    fseek(src, 0, SEEK_SET) != 0) goto fail;
	dst = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, pack, out->staged ? "ab" : "wb");
	if (dst == NULL) goto fail;
	out->staged = true;
	if (fseek(dst, 0, SEEK_END) != 0 || (offset = ftell(dst)) < 0) goto fail;
	/* PWS5 records are four-byte aligned relative to the member start. */
	padding = (!strcasecmp(ext, ".PWS") || !strcasecmp(ext, ".PWM")) ? (4 - offset % 4) % 4 : 0;
	if (size > LONG_MAX - offset - padding) goto fail;
	offset += padding;
	while (padding-- > 0) if (fputc(0, dst) == EOF) goto fail;
	for (long left = size; left != 0;) {
		size_t chunk = left > (long)sizeof(buf) ? sizeof(buf) : (size_t)left;
		if (fread(buf, 1, chunk, src) != chunk || fwrite(buf, 1, chunk, dst) != chunk) goto fail;
		left -= chunk;
	}
	ok = fclose(dst) == 0;
	dst = NULL;
	if (!ok) goto fail;
	AtariPackEntry *entry = &out->entries[out->count++];
	memset(entry, 0, sizeof(*entry));
	strcpy(entry->name, name);
	AtariPack_WriteLE32(entry->disk, offset);
	AtariPack_WriteLE32(entry->disk + 4, size);
	fclose(src);
	File_Delete_Personal(s_packScratch);
	return true;
fail:
	if (dst != NULL) fclose(dst);
	if (src != NULL) fclose(src);
	File_Delete_Personal(s_packScratch);
	Warning("Cannot stage prepared asset %s\n", name);
	return false;
}

static bool AtariPack_Publish(unsigned group, unsigned mode)
{
	char stage[13], name[13], backup[13], a[1024], b[1024], c[1024];
	bool saved;
	AtariPack_Name(stage, group, mode, "NEW");
	AtariPack_Name(name, group, mode, "PAK");
	AtariPack_Name(backup, group, mode, "BAK");
	File_MakeCompleteFilename(a, sizeof(a), SEARCHDIR_PERSONAL_DATA_DIR, stage, NO_CONVERT);
	File_MakeCompleteFilename(b, sizeof(b), SEARCHDIR_PERSONAL_DATA_DIR, name, NO_CONVERT);
	File_MakeCompleteFilename(c, sizeof(c), SEARCHDIR_PERSONAL_DATA_DIR, backup, NO_CONVERT);
	/* Never discard a backup from a previously interrupted publish. */
	struct stat info;
	if (stat(c, &info) == 0) return false;
	saved = stat(b, &info) == 0;
	if (saved && rename(b, c) != 0) return false;
	if (rename(a, b) != 0) {
		if (saved && rename(c, b) != 0) Warning("Restore %s from %s\n", name, backup);
		return false;
	}
	if (saved && unlink(c) != 0) Warning("Cannot remove pack backup %s\n", backup);
	return true;
}

bool AtariPack_InstallFinish(bool publish)
{
	bool ok = true;
	/* Finish every staged index before replacing any installed pack. */
	for (unsigned group = 0; publish && ok && group < ATARI_PACK_COUNT; group++) {
		for (unsigned mode = 0; ok && mode < PACK_MODES; mode++) {
			AtariPackOutput *out = &s_packOutputs[group][mode];
			char name[13];
			uint8 footer[8] = {'A', 'P', 'K', '1'};
			if (!out->staged) continue;
			AtariPack_Name(name, group, mode, "NEW");
			FILE *fp = fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, name, "ab");
			if (fp == NULL) { ok = false; break; }
			AtariPack_WriteLE32(footer + 4, out->count);
			ok = fwrite(out->entries, sizeof(*out->entries), out->count, fp) == out->count &&
			     fwrite(footer, 1, sizeof(footer), fp) == sizeof(footer);
			if (fclose(fp) != 0) ok = false;
		}
	}
	for (unsigned group = 0; group < ATARI_PACK_COUNT; group++) {
		for (unsigned mode = 0; mode < PACK_MODES; mode++) {
			AtariPackOutput *out = &s_packOutputs[group][mode];
			if (out->staged) {
				char name[13];
				AtariPack_Name(name, group, mode, "NEW");
				if (publish && ok && !AtariPack_Publish(group, mode)) {
					Warning("Cannot publish prepared pack %s\n", name);
					ok = false;
				}
				File_Delete_Personal(name);
			}
			free(out->entries);
			*out = (AtariPackOutput){0};
		}
	}
	return ok;
}
#endif


/**
 * Memorize a file from the data/ directory.
 *
 * @param filename The name of the file.
 * @param filesize The size of the file.
 * @return A pointer to the newly created FileInfo.
 */
static FileInfo *_File_Init_AddFileInRootDir(const char *filename, uint32 filesize)
{
	FileInfoLinkedElem *new;
	size_t size;
	size = sizeof(FileInfoLinkedElem) + strlen(filename);
	new = malloc(size);
	if (new == NULL) {
		Error("cannot allocate %u bytes of memory\n", size);
		return NULL;
	}
	new->next = s_files_in_root;
	memset(&new->info, 0, sizeof(FileInfo));
	memcpy(new->filenamebuffer, filename, strlen(filename) + 1);
	new->info.filename = new->filenamebuffer;
	new->info.fileSize = filesize;
	new->info.filePosition = 0;
	s_files_in_root = new;
	return &new->info;
}

/**
 * Memorize a file inside a PAK file.
 *
 * @param filename the filename as indicated in PAK header.
 * @param filesize the size as calculated from PAK header.
 * @param position the position of the file from the start of the PAK file.
 * @param pakInfo FileInfo pointer for the PAK file.
 * @return A pointer to the newly created FileInfo.
 */
static FileInfo *_File_Init_AddFileInPak(const char *filename, uint32 filesize, uint32 position, FileInfo *pakInfo)
{
	PakFileInfoLinkedElem *new;
	size_t size;
	size = sizeof(PakFileInfoLinkedElem) + strlen(filename);
	new = malloc(size);
	if (new == NULL) {
		Error("cannot allocate %u bytes of memory\n", size);
		return NULL;
	}
	new->next = s_files_in_pak;
	new->pak = pakInfo;
	memset(&new->info, 0, sizeof(FileInfo));
	memcpy(new->filenamebuffer, filename, strlen(filename) + 1);
	new->info.filename = new->filenamebuffer;
	new->info.fileSize = filesize;
	new->info.filePosition = position;
	new->info.flags.inPAKFile = true;
	s_files_in_pak = new;
	return &new->info;
}

/**
 * Process (parse) a PAK file.
 *
 * @param pakpath real path to open PAK file.
 * @param paksize size (bytes) of the PAK file.
 * @param pakInfo pointer to the FileInfo for PAK file.
 * @return True if PAK processing was ok.
 */
static bool _File_Init_ProcessPak(const char *pakpath, uint32 paksize, FileInfo *pakInfo)
{
	FILE *f;
	uint32 position;
	uint32 nextposition;
	uint32 size;
	char filename[256];
	unsigned int i;

	f = fopen(pakpath, "rb");
	if (f == NULL) {
		Error("failed to open %s", pakpath);
		return false;
	}
	if (!fread_le_uint32(&nextposition, f)) {
		fclose(f);
		return false;
	}
	while (nextposition != 0) {
		position = nextposition;
		for (i = 0; i < sizeof(filename); i++) {
			if (fread(filename + i, 1, 1, f) != 1) {
				fclose(f);
				return false;
			}
			if (filename[i] == '\0') break;
		}
		if (i == sizeof(filename)) {
			fclose(f);
			return false;
		}
		if (!fread_le_uint32(&nextposition, f)) {
			fclose(f);
			return false;
		}
		size = (nextposition != 0) ? nextposition - position : paksize - position;
		if (_File_Init_AddFileInPak(filename, size, position, pakInfo) == NULL) {
			fclose(f);
			return false;
		}
	}
	fclose(f);
	return true;
}

/**
 * Callback for processing files found in data/ directory.
 *
 * @param name The name of the file.
 * @param path The relative path of the file.
 * @param size The file size (bytes).
 * @return True if the processing went OK.
 */
static bool _File_Init_Callback(const char *name, const char *path, uint32 size)
{
	char *ext;
	FileInfo *fileInfo;

	fileInfo = _File_Init_AddFileInRootDir(name, size);
	if (fileInfo == NULL) return false;
	ext = strrchr(path, '.');
	if (ext != NULL) {
		if (strcasecmp(ext, ".pak") == 0) {
			if (!_File_Init_ProcessPak(path, size, fileInfo)) {
				Warning("Failed to process PAK file %s\n", path);
				return false;
			}
		}
	}
	return true;
}

static bool File_MakeDirectory(char *dir)
{
#ifdef _WIN32
	DWORD attributes;
#else /* _WIN32 */
	struct stat st;
	char *s = dir;
#endif /* _WIN32 */
	bool success = true;

#ifdef _WIN32
	attributes = GetFileAttributes(dir);
	if (attributes != INVALID_FILE_ATTRIBUTES) {
		return ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
	}
#else /* _WIN32 */
	if (stat(dir, &st) == 0) {
		return S_ISDIR(st.st_mode);
	}
#endif /* _WIN32 */

#ifdef _WIN32
	/* create intermediate folders if they do not exist */
	success = (SHCreateDirectoryEx(NULL, dir, NULL) == ERROR_SUCCESS);
#else /* _WIN32 */
	while (success) {
		s = strchr(s + 1, '/');

		if (s != NULL)
			*s = '\0';

		if (stat(dir, &st) < 0) {
#ifdef __WATCOMC__
			success = (_mkdir(dir) == 0);
#elif defined(ATARI_LIBCMINI)
			success = (Dcreate(dir) == 0);
#else
			success = (mkdir(dir, S_IRWXU) == 0);
#endif

		} else {
			success = S_ISDIR(st.st_mode);
		}

		if (s == NULL)
			break;

		*s = '/';
	}
#endif /* _WIN32 */

	return success;
}

/**
 * Initialize the personal and global data directories, and the file tables.
 *
 * @return True if and only if everything was ok.
 */
bool File_Init(void)
{
	char buf[1024];
	char *homedir = NULL;
#ifdef OSX
	struct stat st;
	CFBundleRef mainBundle = CFBundleGetMainBundle();
#endif /* OSX */

	if (IniFile_GetString("savedir", NULL, buf, sizeof(buf)) != NULL) {
		/* savedir is defined in opendune.ini */
		strncpy(g_personal_data_dir, buf, sizeof(g_personal_data_dir));
	} else {
#ifdef _WIN32
		/* %APPDATA%/OpenDUNE (win32) */
		if (SHGetFolderPath( NULL, CSIDL_APPDATA/*CSIDL_COMMON_APPDATA*/, NULL, 0, buf ) != S_OK) {
			Warning("Cannot find AppData directory.\n");
			snprintf(g_personal_data_dir, sizeof(g_personal_data_dir), ".");
		} else {
			PathAppend(buf, TEXT("OpenDUNE"));
			strncpy(g_personal_data_dir, buf, sizeof(g_personal_data_dir));
		}
#elif defined(TOS) || defined(DOS)
		(void)homedir;
		strcpy(g_personal_data_dir, "SAVES");
#elif defined(__HAIKU__)
		if (find_directory(B_USER_SETTINGS_DIRECTORY, 0, true, buf, sizeof(buf)) == B_OK) {
			snprintf(g_personal_data_dir, sizeof(g_personal_data_dir), "%s/opendune/savegames", buf);
		}
#else /* _WIN32 / TOS / DOS / __HAIKU__ */
		/* ~/.config/opendune (Linux)  ~/Library/Application Support/OpenDUNE (Mac OS X) */
		homedir = getenv("HOME");
		if (homedir == NULL) {
			snprintf(g_personal_data_dir, sizeof(g_personal_data_dir), ".");
		} else {
#if defined(__APPLE__)
			snprintf(g_personal_data_dir, sizeof(g_personal_data_dir), "%s/Library/Application Support/OpenDUNE", homedir);
#else /* __APPLE__ */
			snprintf(g_personal_data_dir, sizeof(g_personal_data_dir), "%s/.config/opendune", homedir);
#endif /* __APPLE__ */
		}
#endif /* _WIN32 */
	}

	if (!File_MakeDirectory(g_personal_data_dir)) {
		Error("Cannot open personal data directory %s. Do you have sufficient permissions?\n", g_personal_data_dir);
		return false;
	}

#ifdef OSX
	/* get .app path */
	if (mainBundle != NULL) {
		CFURLRef bundleURL = CFBundleCopyBundleURL(mainBundle);
		CFURLRef resourcesURL = CFBundleCopyResourcesDirectoryURL(mainBundle);
		if (resourcesURL != NULL && bundleURL != NULL) {
			size_t len;
			CFStringRef bundleDir = CFURLCopyFileSystemPath(bundleURL, kCFURLPOSIXPathStyle);
			CFStringRef resourcesDir = CFURLCopyFileSystemPath(resourcesURL, kCFURLPOSIXPathStyle);

			CFStringGetFileSystemRepresentation(bundleDir, g_dune_data_dir, sizeof(g_dune_data_dir));
			CFStringGetFileSystemRepresentation(resourcesDir, buf, sizeof(buf));
			Debug("bundleDir=%s\nresourcesDir=%s\n", g_dune_data_dir, buf);
			if (buf[0] != '/') {
				/* append relative Resources directory */
				len = strlen(g_dune_data_dir);
				snprintf(g_dune_data_dir + len, sizeof(g_dune_data_dir) - len, "/%s/data", buf);
			} else {
				len = strlen(g_dune_data_dir);
				snprintf(g_dune_data_dir + len, sizeof(g_dune_data_dir) - len, "/data");
			}
			Debug("datadir set to : %s\n", g_dune_data_dir);
			CFRelease(resourcesDir);
			CFRelease(resourcesURL);
			CFRelease(bundleDir);
			CFRelease(bundleURL);
		}
	}
	if (stat(g_dune_data_dir, &st) < 0) {
		/* try ~/Library/Application Support/OpenDUNE/data */
		homedir = getenv("HOME");
		if (homedir != NULL) {
			snprintf(g_dune_data_dir, sizeof(g_dune_data_dir), "%s/Library/Application Support/OpenDUNE/data", homedir);
			Debug("datadir set to : %s\n", g_dune_data_dir);
		}
    }
#endif /* OSX */
	if (IniFile_GetString("datadir", NULL, buf, sizeof(buf)) != NULL) {
		/* datadir is defined in opendune.ini */
		strncpy(g_dune_data_dir, buf, sizeof(g_dune_data_dir));
	} else if (g_dune_data_dir[0] == '\0') {
#ifdef __HAIKU__
		if (find_directory(B_USER_NONPACKAGED_DATA_DIRECTORY, 0, true, buf, sizeof(buf)) == B_OK) {
			snprintf(g_dune_data_dir, sizeof(g_dune_data_dir), "%s/opendune", buf);
		}
#endif
	}
	File_MakeCompleteFilename(buf, sizeof(buf), SEARCHDIR_GLOBAL_DATA_DIR, "", NO_CONVERT);

	if (!ReadDir_ProcessAllFiles(buf, _File_Init_Callback)) {
		Error("Cannot initialise files. Does %s directory exist ?\n", buf);
		return false;
	}

	return true;
}

/**
 * Free all ressources loaded in memory.
 */
void File_Uninit(void)
{
#if defined(ATARI_ST_ONLY) && !defined(ATARI_WSA_INSTALLER)
	AtariPack_Select(0);
	for (unsigned mode = 0; mode < PACK_MODES; mode++) {
		AtariPackIndex *index = &s_prepared[ATARI_PACK_COMMON][mode];
		free(index->entries);
		*index = (AtariPackIndex){0};
	}
#endif
#if defined(ATARI_ASSET_TRACE) && defined(ATARI_LIBCMINI)
	if (s_traceFile >= 0) Fclose((short)s_traceFile);
	s_traceFile = -1;
#endif
	if (s_currentPakFp != NULL) fclose(s_currentPakFp);
	s_currentPakFp = NULL;
	s_currentPakInfo = NULL;
	while (s_files_in_root != NULL) {
		FileInfoLinkedElem *e = s_files_in_root;
		s_files_in_root = e->next;
		free(e);
	}

	while (s_files_in_pak != NULL) {
		PakFileInfoLinkedElem *e = s_files_in_pak;
		s_files_in_pak = e->next;
		free(e);
	}
}

/**
 * Check if a file exists either in a PAK or on the disk.
 *
 * @param dir directory for this file
 * @param filename The filename to check for.
 * @param fileSize Filled with the file size if the file exists
 * @return True if and only if the file can be found.
 */
bool File_Exists_Ex(enum SearchDirectory dir, const char *filename, uint32 *fileSize)
{
	bool exists = false;

	if(dir != SEARCHDIR_PERSONAL_DATA_DIR) {
		FileInfo *fileInfo;
		fileInfo = FileInfo_Find_ByName(filename, NULL);
		if (fileInfo != NULL) {
			exists = true;
			if (fileSize != NULL) *fileSize = fileInfo->fileSize;
		}
	} else {
		uint8 index;
		index = _File_Open(dir, filename, FILE_MODE_READ);
		if (index != FILE_INVALID) {
			exists = true;
			if (fileSize != NULL) *fileSize = File_GetSize(index);
			File_Close(index);
		}
	}

	return exists;
}

/**
 * Open a file for reading/writing/appending.
 *
 * @param filename The name of the file to open.
 * @param mode The mode to open the file in. Bit 1 means reading, bit 2 means writing.
 * @return An index value refering to the opened file, or FILE_INVALID.
 */
uint8 File_Open_Ex(enum SearchDirectory dir, const char *filename, uint8 mode)
{
	uint8 res;

	res = _File_Open(dir, filename, mode);

#if defined(ATARI_ASSET_TRACE) && defined(ATARI_LIBCMINI)
	if (mode == FILE_MODE_READ) {
		const FileInfo *pack = res != FILE_INVALID ? s_file[res].pakInfo : NULL;
		File_Trace("open", dir, filename, pack != NULL ? pack->filename : NULL, res != FILE_INVALID);
	}
#endif

	if (res == FILE_INVALID) {
		if(dir == SEARCHDIR_PERSONAL_DATA_DIR) {
			Warning("Unable to open file '%s'.\n", filename);
		} else {
			Error("Unable to open file '%s'.\n", filename);
			exit(1);
		}
	}

	return res;
}

/**
 * Close an opened file.
 *
 * @param index The index given by File_Open() of the file.
 */
void File_Close(uint8 index)
{
	if (index >= FILE_MAX) return;
	if (s_file[index].fp == NULL) return;

	if (s_file[index].pakInfo != NULL) {
		s_file[index].fp = NULL;	/* do not close PAK file */
		return;
	}

	fclose(s_file[index].fp);
	s_file[index].fp = NULL;
}

/**
 * Read bytes from a file into a buffer.
 *
 * @param index The index given by File_Open() of the file.
 * @param buffer The buffer to read into.
 * @param length The amount of bytes to read.
 * @return The amount of bytes truly read, or 0 if there was a failure.
 */
uint32 File_Read(uint8 index, void *buffer, uint32 length)
{
	if (index >= FILE_MAX) return 0;
	if (s_file[index].fp == NULL) return 0;
	if (s_file[index].position >= s_file[index].size) return 0;
	if (length == 0) return 0;

	if (length > s_file[index].size - s_file[index].position) length = s_file[index].size - s_file[index].position;

	if (fread(buffer, length, 1, s_file[index].fp) != 1) {
		Error("Read error\n");
		File_Close(index);

		length = 0;
	}

	s_file[index].position += length;
	return length;
}

/**
 * Read a 16bit unsigned from the file (written on disk in Little endian)
 *
 * @param index The index given by File_Open() of the file.
 * @return The integer read.
 */
uint16 File_Read_LE16(uint8 index)
{
	uint8 buffer[2];
	File_Read(index, buffer, sizeof(buffer));
	return READ_LE_UINT16(buffer);
}

#if !defined(ATARI_ST_ONLY) || defined(ATARI_WSA_INSTALLER)
/**
 * Read a 32bit unsigned from the file (written on disk in Little endian)
 *
 * @param index The index given by File_Open() of the file.
 * @return The integer read.
 */
uint32 File_Read_LE32(uint8 index)
{
	uint8 buffer[4];
	File_Read(index, buffer, sizeof(buffer));
	return READ_LE_UINT32(buffer);
}
#endif

/**
 * Write bytes from a buffer to a file.
 *
 * @param index The index given by File_Open() of the file.
 * @param buffer The buffer to write from.
 * @param length The amount of bytes to write.
 * @return The amount of bytes truly written, or 0 if there was a failure.
 */
uint32 File_Write(uint8 index, void *buffer, uint32 length)
{
	if (index >= FILE_MAX) return 0;
	if (s_file[index].fp == NULL) return 0;

	if (fwrite(buffer, length, 1, s_file[index].fp) != 1) {
		Error("Write error\n");
		File_Close(index);

		length = 0;
	}

	s_file[index].position += length;
	if (s_file[index].position > s_file[index].size) s_file[index].size = s_file[index].position;
	return length;
}

/**
 * Write a 16bit unsigned to the file (written on disk in Little endian)
 *
 * @param index The index given by File_Open() of the file.
 * @param value The 16bit unsigned integer
 * @return true if the operation succeeded
 */
bool File_Write_LE16(uint8 index, uint16 value)
{
	uint8 buffer[2];
	WRITE_LE_UINT16(buffer, value);
	return (File_Write(index, buffer, 2) == 2);
}

/**
 * Seek inside a file.
 *
 * @param index The index given by File_Open() of the file.
 * @param position Position to fix to.
 * @param mode Mode of seeking. 0 = SEEK_SET, 1 = SEEK_CUR, 2 = SEEK_END.
 * @return The new position inside the file, relative from the start.
 */
uint32 File_Seek(uint8 index, uint32 position, uint8 mode)
{
	if (index >= FILE_MAX) return 0;
	if (s_file[index].fp == NULL) return 0;
	if (mode > 2) { File_Close(index); return 0; }

	switch (mode) {
		case 0:
			fseek(s_file[index].fp, s_file[index].start + position, SEEK_SET);
			s_file[index].position = position;
			break;
		case 1:
			fseek(s_file[index].fp, (int32)position, SEEK_CUR);
			s_file[index].position += (int32)position;
			break;
		case 2:
			fseek(s_file[index].fp, s_file[index].start + s_file[index].size - position, SEEK_SET);
			s_file[index].position = s_file[index].size - position;
			break;
	}

	return s_file[index].position;
}

/**
 * Get the size of a file.
 *
 * @param index The index given by File_Open() of the file.
 * @return The size of the file.
 */
uint32 File_GetSize(uint8 index)
{
	if (index >= FILE_MAX) return 0;
	if (s_file[index].fp == NULL) return 0;

	return s_file[index].size;
}

/**
 * Delete a file from the disk.
 *
 * @param filename The filename to remove.
 */
void File_Delete_Personal(const char *filename)
{
	char filenameComplete[1024];

	File_MakeCompleteFilename(filenameComplete, sizeof(filenameComplete), SEARCHDIR_PERSONAL_DATA_DIR, filename, CONVERT_TO_LOWERCASE);

	if (unlink(filenameComplete) < 0) {
		/* try with the upper case file name */
		File_MakeCompleteFilename(filenameComplete, sizeof(filenameComplete), SEARCHDIR_PERSONAL_DATA_DIR, filename, CONVERT_TO_UPPERCASE);
		unlink(filenameComplete);
	}
}

/**
 * Create a file on the disk.
 *
 * @param filename The filename to create.
 */
void File_Create_Personal(const char *filename)
{
	uint8 index;

	index = _File_Open(SEARCHDIR_PERSONAL_DATA_DIR, filename, FILE_MODE_WRITE);
	if (index != FILE_INVALID) File_Close(index);
}

/**
 * Reads length bytes from filename into buffer.
 *
 * @param filename Then name of the file to read.
 * @param buffer The buffer to read into.
 * @param length The amount of bytes to read.
 * @return The amount of bytes truly read, or 0 if there was a failure.
 */
uint32 File_ReadBlockFile_Ex(enum SearchDirectory dir, const char *filename, void *buffer, uint32 length)
{
	uint8 index;

	index = File_Open_Ex(dir, filename, FILE_MODE_READ);
	if (index == FILE_INVALID) return 0;
	length = File_Read(index, buffer, length);
	File_Close(index);
	return length;
}

/**
 * Reads the whole file in the memory.
 *
 * @param filename The name of the file to open.
 * @return The pointer to allocated memory where the file has been read.
 */
void *File_ReadWholeFile(const char *filename)
{
	uint8 index;
	uint32 length;
	void *buffer;

	index = File_Open(filename, FILE_MODE_READ);
	if (index == FILE_INVALID) return NULL;
	length = File_GetSize(index);

	buffer = malloc(length + 1);
	if (buffer == NULL) {
		Error("Out of memory loading %s (%lu bytes)\n", filename, (unsigned long)length + 1);
		File_Close(index);
		return NULL;
	}
	if (File_Read(index, buffer, length) != length) {
		File_Close(index);
		free(buffer);
		return NULL;
	}

	/* In case of text-files it can be very important to have a \0 at the end */
	((char *)buffer)[length] = '\0';

	File_Close(index);

	return buffer;
}

/**
 * Reads the whole file in the memory. The file should contain little endian
 * 16bits unsigned integers. It is converted to host byte ordering if needed.
 *
 * @param filename The name of the file to open.
 * @param wordCount Receives the number of words on success, or NULL.
 * @return The pointer to allocated memory where the file has been read.
 */
uint16 *File_ReadWholeFileLE16(const char *filename, uint32 *wordCount)
{
	uint8 index;
	uint32 count;
	uint16 *buffer;
#if __BYTE_ORDER == __BIG_ENDIAN
	uint32 i;
#endif

	index = File_Open(filename, FILE_MODE_READ);
	if (index == FILE_INVALID) return NULL;
	count = File_GetSize(index) / sizeof(uint16);

	buffer = malloc(count * sizeof(uint16));
	if (buffer == NULL) {
		Error("Out of memory loading %s (%lu bytes)\n", filename,
		      (unsigned long)(count * sizeof(uint16)));
		File_Close(index);
		return NULL;
	}
	if (File_Read(index, buffer, count * sizeof(uint16)) != count * sizeof(uint16)) {
		File_Close(index);
		free(buffer);
		return NULL;
	}

	File_Close(index);

#if __BYTE_ORDER == __BIG_ENDIAN
	for(i = 0; i < count; i++) {
		buffer[i] = LETOH16(buffer[i]);
	}
#endif

	if (wordCount != NULL) *wordCount = count;
	return buffer;
}

/**
 * Reads the whole file into buffer.
 *
 * @param filename The name of the file to open.
 * @param buf The buffer to read into.
 * @return The length of the file.
 */
uint32 File_ReadFile(const char *filename, void *buf)
{
	uint8 index;
	uint32 length;

	index = File_Open(filename, FILE_MODE_READ);
	length = File_GetSize(index);
	File_Read(index, buf, length);
	File_Close(index);

	return length;
}

/**
 * Open a chunk file (starting with FORM) for reading.
 *
 * @param filename The name of the file to open.
 * @return An index value refering to the opened file, or FILE_INVALID.
 */
uint8 ChunkFile_Open_Ex(enum SearchDirectory dir, const char *filename)
{
	uint8 index;
	uint32 header;

	index = File_Open_Ex(dir, filename, FILE_MODE_READ);

	if(index == FILE_INVALID) return index;

	File_Read(index, &header, 4);

	if (header != HTOBE32(CC_FORM)) {
		File_Close(index);
		return FILE_INVALID;
	}

	File_Seek(index, 4, 1);

	return index;
}

/**
 * Close an opened chunk file.
 *
 * @param index The index given by ChunkFile_Open() of the file.
 */
void ChunkFile_Close(uint8 index)
{
	if (index == FILE_INVALID) return;

	File_Close(index);
}

/**
 * Seek to the given chunk inside a chunk file.
 *
 * @param index The index given by ChunkFile_Open() of the file.
 * @param chunk The chunk to seek to.
 * @return The length of the chunk (0 if not found).
 */
uint32 ChunkFile_Seek(uint8 index, uint32 chunk)
{
	uint32 value = 0;
	uint32 length = 0;
	bool first = true;

	while (true) {
		if (File_Read(index, &value, 4) != 4 && !first) return 0;

		if (value == 0 && File_Read(index, &value, 4) != 4 && !first) return 0;

		if (File_Read(index, &length, 4) != 4 && !first) return 0;

		length = HTOBE32(length);

		if (value == chunk) {
			File_Seek(index, -8, 1);
			return length;
		}

		if (first) {
			File_Seek(index, 12, 0);
			first = false;
			continue;
		}

		length += 1;
		length &= 0xFFFFFFFE;
		File_Seek(index, length, 1);
	}
}

/**
 * Read bytes from a chunk file into a buffer.
 *
 * @param index The index given by ChunkFile_Open() of the file.
 * @param chunk The chunk to read from.
 * @param buffer The buffer to read into.
 * @param length The amount of bytes to read.
 * @return The amount of bytes truly read, or 0 if there was a failure.
 */
uint32 ChunkFile_Read(uint8 index, uint32 chunk, void *buffer, uint32 buflen)
{
	uint32 value = 0;
	uint32 length = 0;
	bool first = true;

	while (true) {
		if (File_Read(index, &value, 4) != 4 && !first) return 0;

		if (value == 0 && File_Read(index, &value, 4) != 4 && !first) return 0;

		if (File_Read(index, &length, 4) != 4 && !first) return 0;

		length = HTOBE32(length);

		if (value == chunk) {
			buflen = min(buflen, length);

			File_Read(index, buffer, buflen);

			length += 1;
			length &= 0xFFFFFFFE;

			if (buflen < length) File_Seek(index, length - buflen, 1);

			return buflen;
		}

		if (first) {
			File_Seek(index, 12, 0);
			first = false;
			continue;
		}

		length += 1;
		length &= 0xFFFFFFFE;
		File_Seek(index, length, 1);
	}
}
