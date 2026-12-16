#ifndef ATARI_PACK_H
#define ATARI_PACK_H

#include "file.h"

enum {
	ATARI_PACK_INTRO, ATARI_PACK_MENU, ATARI_PACK_MENTAT, ATARI_PACK_BATTLE,
	ATARI_PACK_CAMPAIGN, ATARI_PACK_COMMON, ATARI_PACK_AUDIO,
	ATARI_PACK_BATTLE_SFX, ATARI_PACK_SPEECH_A, ATARI_PACK_SPEECH_H,
	ATARI_PACK_SPEECH_O, ATARI_PACK_SPEECH_F, ATARI_PACK_SPEECH_G, ATARI_PACK_COUNT
};
#define ATARI_PACK_BIT(pack) (1u << (pack))
#define ATARI_PACK_SCENE(pack) (ATARI_PACK_BIT(pack) | ATARI_PACK_BIT(ATARI_PACK_AUDIO))

#if defined(ATARI_ST_ONLY) && !defined(ATARI_WSA_INSTALLER)
extern unsigned AtariPack_Select(unsigned mask);
extern bool AtariPack_LoadAudio(unsigned group);
extern void AtariPack_UnloadAudio(void);
extern bool AtariPack_HasBattleSfx(void);
extern bool AtariPack_OwnsBattleSfx(const void *sample);
extern void AtariPack_UnloadBattleSfx(void);
extern uint8 *AtariPack_FindAudio(const char *name, uint32 *length);
extern bool AtariPack_OwnsAudio(const void *sample);
typedef uint8 AtariAsset;
#define ATARI_ASSET_INVALID FILE_INVALID
extern AtariAsset AtariAsset_Open(const char *name, bool mono);
extern bool AtariAsset_Seek(AtariAsset file, long offset, int origin);
static inline size_t AtariAsset_Read(void *dst, size_t size, size_t count, AtariAsset file)
{
	return size != 0 && count <= (uint32)-1 / size ? File_Read(file, dst, size * count) / size : 0;
}
static inline int AtariAsset_Close(AtariAsset file) { File_Close(file); return 0; }
static inline long AtariAsset_Size(AtariAsset file) { return File_GetSize(file); }
static inline bool AtariAsset_LE16(uint16 *value, AtariAsset file)
{
	uint8 b[2];
	if (AtariAsset_Read(b, 1, sizeof(b), file) != sizeof(b)) return false;
	*value = b[0] | (uint16)b[1] << 8;
	return true;
}
static inline bool AtariAsset_LE32(uint32 *value, AtariAsset file)
{
	uint8 b[4];
	if (AtariAsset_Read(b, 1, sizeof(b), file) != sizeof(b)) return false;
	*value = b[0] | (uint32)b[1] << 8 | (uint32)b[2] << 16 | (uint32)b[3] << 24;
	return true;
}
#define ATARI_PACK_SELECT(mask) ((void)AtariPack_Select(mask))
#define ATARI_PACK_BEGIN(mask) unsigned previousPackMask = AtariPack_Select(mask)
#define ATARI_PACK_ADD(mask) unsigned previousPackMask = AtariPack_Add(mask)
extern unsigned AtariPack_Add(unsigned mask);
#define ATARI_PACK_END() ((void)AtariPack_Select(previousPackMask))
#else
typedef FILE *AtariAsset;
#define ATARI_ASSET_INVALID NULL
static inline AtariAsset AtariAsset_Open(const char *name, bool mono)
{
	(void)mono;
	return fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, name, "rb");
}
static inline long AtariAsset_Size(AtariAsset file)
{
	long pos = ftell(file), size;
	if (pos < 0 || fseek(file, 0, SEEK_END) != 0) return -1;
	size = ftell(file);
	return fseek(file, pos, SEEK_SET) == 0 ? size : -1;
}
#define AtariAsset_Read fread
#define AtariAsset_Close fclose
#define AtariAsset_Seek(file, offset, origin) (fseek(file, offset, origin) == 0)
#define AtariAsset_LE16 fread_le_uint16
#define AtariAsset_LE32 fread_le_uint32
#define ATARI_PACK_SELECT(mask) ((void)0)
#define ATARI_PACK_BEGIN(mask) ((void)0)
#define ATARI_PACK_ADD(mask) ((void)0)
#define ATARI_PACK_END() ((void)0)
#endif

#ifdef ATARI_WSA_INSTALLER
#ifdef ATARI_ST_ONLY
extern void AtariPack_InstallGroup(unsigned group);
extern FILE *AtariPack_InstallOpen(const char *name);
extern bool AtariPack_InstallClose(const char *name, FILE *file, bool ok);
extern bool AtariPack_InstallFinish(bool publish);
#else
static inline void AtariPack_InstallGroup(unsigned group) { (void)group; }
static inline FILE *AtariPack_InstallOpen(const char *name)
{
	return fopendatadir(SEARCHDIR_PERSONAL_DATA_DIR, name, "wb");
}
static inline bool AtariPack_InstallClose(const char *name, FILE *file, bool ok)
{
	if (fclose(file) != 0) ok = false;
	if (!ok) File_Delete_Personal(name);
	return ok;
}
static inline bool AtariPack_InstallFinish(bool publish) { (void)publish; return true; }
#endif
#endif

#endif
