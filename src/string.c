/** @file src/string.c String routines. */

#include <ctype.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include "types.h"
#include "os/common.h"
#include "os/strings.h"
#include "os/endian.h"
#include "os/error.h"
#include "os/math.h"

#include "string.h"

#include "config.h"
#include "file.h"
#include "table/strings.h"

#ifdef ATARI_ST_ONLY
#include "atari_pack.h"
#endif

/* 941 strings and 38356 chars in English,
   833 and 39582 in French,
   899 and 42868 in German */
#define MAX_STRING_COUNT 950U
#define MAX_CHARACTER_COUNT 48*1024U
static uint16 * s_strings = NULL;
static char * s_stringsBuffer = NULL;
static uint16 s_stringsCount;

const char * const g_languageSuffixes[LANGUAGE_MAX] = { "ENG", "FRE", "GER", "ITA", "SPA" };

/**
 * Decompress a string and
 * Translates 0x1B 0xXX occurences into extended ASCII values (0x7F + 0xXX).
 *
 * Characters values >= 0x80 (1AAAABBB) are unpacked to 2 characters
 * from the table. AAAA gives the 1st characted.
 * BBB the 2nd one (from a sub-table depending on AAAA)
 *
 * @param source The compressed string.
 * @param dest The decompressed and translated string.
 * @return The length of decompressed string.
 */
#if !defined(ATARI_ST_ONLY) || defined(ATARI_WSA_INSTALLER)
uint16 String_DecompressAndTranslate(const char *s, char *dest, uint16 destLen)
{
	static const char couples[] =
		" etainosrlhcdupm"	/* 1st char */
		"tasio wb"	/* <SPACE>? */
		" rnsdalm"	/* e? */
		"h ieoras"	/* t? */
		"nrtlc sy"	/* a? */
		"nstcloer"	/* i? */
		" dtgesio"	/* n? */
		"nr ufmsw"	/* o? */
		" tep.ica"	/* s? */
		"e oiadur"	/* r? */
		" laeiyod"	/* l? */
		"eia otru"	/* h? */
		"etoakhlr"	/* c? */
		" eiu,.oa"	/* d? */
		"nsrctlai"	/* u? */
		"leoiratp"	/* p? */
		"eaoip bm";	/* m? */
	uint16 count;

	for (count = 0; *s != '\0'; s++) {
		uint8 c = *s;
		if ((c & 0x80) != 0) {
			c &= 0x7F;
			dest[count++] = couples[c >> 3];	/* 1st char */
			if (count >= destLen - 1) break;
			c = couples[c + 16];	/* 2nd char */
		} else if (c == 0x1B) {
			c = 0x7F + *(++s);
		}
		dest[count++] = c;
		if (count >= destLen - 1) {
			Warning("String_Decompress() : truncating output !\n");
			break;
		}
	}
	dest[count] = '\0';
	return count;
}
#endif

#ifdef ATARI_ST_ONLY
static void String_BankName(char name[13], const char *suffix)
{
	snprintf(name, 13, "STR%.3s.STB", suffix);
}

static void String_HelpBankName(char name[13], const char *source)
{
	snprintf(name, 13, "MHT%c%.3s.HTB", toupper((uint8)source[6]), source + 8);
}
#endif

/**
 * Appends ".(ENG|FRE|...)" to the given string.
 *
 * @param name The string to append extension to.
 * @return The new string.
 */
const char *String_GenerateFilename(const char *name)
{
	static char filename[14];

	assert(g_config.language < lengthof(g_languageSuffixes));

	snprintf(filename, sizeof(filename), "%s.%s", name, g_languageSuffixes[g_config.language]);
	return filename;
}

/**
 * Returns a pointer to the string at given index in current string file.
 *
 * @param stringID The index of the string.
 * @return The pointer to the string.
 */
char *String_Get_ByIndex(uint16 stringID)
{
#if defined(ATARI_ST_ONLY) && !defined(ATARI_WSA_INSTALLER)
	static char empty;
	if (stringID >= s_stringsCount) return &empty;
#endif
	return s_stringsBuffer + s_strings[stringID];
}

#if !defined(ATARI_ST_ONLY) || defined(ATARI_WSA_INSTALLER)
#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
static bool String_HasTerminator(const char *text, uint32 length)
{
	for (uint32 i = 0; i < length; i++) {
		if (text[i] == '\0') return true;
		if (text[i] == '\x1b') i++;
	}
	return false;
}
#endif

static bool String_Load(const char *filename, bool compressed, uint16 start, uint16 end)
{
	uint8 *buf;
	uint16 count;
	uint16 i;
	char buffer[1024];

#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
	uint8 file = File_Open(filename, FILE_MODE_READ);
	if (file == FILE_INVALID) return false;
	uint32 size = File_GetSize(file);
	buf = size >= 2 && size <= UINT16_MAX ? malloc(size) : NULL;
	bool read = buf != NULL && File_Read(file, buf, size) == size;
	File_Close(file);
	if (!read) goto invalid;
#else
	buf = File_ReadWholeFile(filename);
	if (buf == NULL) return false;
#endif
	count = READ_LE_UINT16(buf) / 2;

	if (end == 0) end = start + count - 1;
#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
	if (count == 0 || count * 2u > size || end >= MAX_STRING_COUNT - 1) goto invalid;
#endif

	for (i = 0; i < count && s_stringsCount <= end; i++) {
		uint16 len;
		uint16 offset = READ_LE_UINT16(buf + i * 2);
#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
		if (offset < count * 2u || offset >= size) goto invalid;
#endif
		const char *src = (const char *)buf + offset;

		if (compressed) {
#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
			if (!String_HasTerminator(src, size - offset)) goto invalid;
#endif
			len = String_DecompressAndTranslate(src, buffer, (uint16)sizeof(buffer));
		} else {
#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
			if (memchr(src, '\0', min(size - offset, sizeof(buffer))) == NULL) goto invalid;
#endif
			strcpy(buffer, src);
		}
		String_Trim(buffer);

		len = strlen(buffer);
		if (len > 0 || s_strings[s_stringsCount] == 0) {
#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
			if ((uint32)s_strings[s_stringsCount] + len + 1 >= MAX_CHARACTER_COUNT) goto invalid;
#endif
			memcpy(s_stringsBuffer + s_strings[s_stringsCount++], buffer, len + 1);
			s_strings[s_stringsCount] = s_strings[s_stringsCount - 1] + len + 1;
			/* s_strings[s_stringsCount] must point to the available space in buffer */
		}
	}
	free(buf);

	if (s_stringsCount == 335) {
		Warning("DUNE V1.0 message file detected\n");
		memmove(s_strings + 283, s_strings + 281, sizeof(s_strings[0]) * (335 - 281 + 1));
		s_stringsCount += 2;
		s_strings[s_stringsCount + 2] = s_strings[s_stringsCount];	/* available space */
		s_strings[s_stringsCount++] = s_strings[STR_NULL];
		s_strings[s_stringsCount++] = s_strings[STR_OLD_SAVE_GAME_FILE_IS_INCOMPATABLE_WITH_LATEST_VERSION];
	}

	/* EU version has one more string in DUNE langfile. */
	if (s_stringsCount == STR_LOAD_GAME) {
		s_strings[s_stringsCount + 1] = s_strings[s_stringsCount];	/* available space */
		s_strings[s_stringsCount++] = s_strings[STR_LOAD_A_GAME];
	}

	while (s_stringsCount <= end) {
		Warning("String_Load(%s) filling %hu 0x%hx\n", filename, s_stringsCount, s_strings[s_stringsCount]);
		s_stringsCount++;
		s_strings[s_stringsCount] = s_strings[s_stringsCount - 1];	/* available space */
	}

	Debug("String_Load(%s) done. str count = %hu, byte count = %hu\n",
	      filename, s_stringsCount, s_strings[s_stringsCount]);
	return true;
#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
invalid:
	free(buf);
	return false;
#endif
}

static bool String_LoadLanguage(const char *suffix)
{
	static const struct {
		const char *name;
		uint16 start, end;
		bool compressed;
	} files[] = {
		{"DUNE", 1, 339, false}, {"MESSAGE", 340, 367, false}, {"INTRO", 368, 404, false},
		{"TEXTH", 405, 444, true}, {"TEXTA", 445, 484, true}, {"TEXTO", 485, 524, true},
		{"PROTECT", 525, 0, true}
	};
	s_stringsCount = 0;
	s_strings = malloc(sizeof(uint16) * MAX_STRING_COUNT);
	s_stringsBuffer = malloc(MAX_CHARACTER_COUNT);
	if (s_strings == NULL || s_stringsBuffer == NULL) goto fail;
	s_strings[0] = 0;
	for (unsigned i = 0; i < lengthof(files); i++) {
		char name[13];
		snprintf(name, sizeof(name), "%s.%s", files[i].name, suffix);
		if (!String_Load(name, files[i].compressed, files[i].start, files[i].end)) {
			Warning("Cannot load strings from %s\n", name);
			goto fail;
		}
	}
#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
	s_stringsBuffer[s_strings[s_stringsCount]] = '\0';
#endif
	return true;
fail:
	String_Uninit();
	return false;
}
#endif

#if defined(ATARI_ST_ONLY) && !defined(ATARI_WSA_INSTALLER)
bool String_Init(void)
{
	char name[13];
	uint8 header[8];
	uint16 *bank = NULL;
	String_BankName(name, g_languageSuffixes[g_config.language]);
	AtariAsset file = AtariAsset_Open(name, false);
	if (file == ATARI_ASSET_INVALID) goto fail;
	long size = AtariAsset_Size(file) - (long)sizeof(header);
	if (size <= 0 || size > (long)(MAX_CHARACTER_COUNT + 2 * MAX_STRING_COUNT) ||
	    AtariAsset_Read(header, 1, sizeof(header), file) != sizeof(header) ||
	    memcmp(header, "STB1", 4) != 0) goto fail;
	uint16 count = READ_LE_UINT16(header + 4), bytes = READ_LE_UINT16(header + 6);
	if (count < 525 || count >= MAX_STRING_COUNT || bytes == 0 || size != count * 2L + bytes) goto fail;
	bank = malloc(size);
	if (bank == NULL || AtariAsset_Read(bank, 1, size, file) != (size_t)size) goto fail;
	char *text = (char *)(bank + count);
	if (text[bytes - 1] != '\0') goto fail;
	for (uint16 i = 0; i < count; i++) {
		uint16 offset = LETOH16(bank[i]);
		if (offset >= bytes || (offset != 0 && text[offset - 1] != '\0')) goto fail;
		bank[i] = offset;
	}
	AtariAsset_Close(file);
	s_strings = bank;
	s_stringsBuffer = text;
	s_stringsCount = count;
	return true;
fail:
	if (file != ATARI_ASSET_INVALID) AtariAsset_Close(file);
	free(bank);
	Warning("Cannot load prepared strings %s (check available RAM or rerun INSTALL.TOS)\n", name);
	return false;
}
#elif !defined(ATARI_WSA_INSTALLER)
bool String_Init(void)
{
	return String_LoadLanguage(g_languageSuffixes[g_config.language]);
}
#endif

#if defined(ATARI_ST_ONLY) && defined(ATARI_WSA_INSTALLER)
bool String_Install(void)
{
	for (unsigned i = 0; i < LANGUAGE_MAX; i++) {
		const char *suffix = g_languageSuffixes[i];
		char name[13];
		snprintf(name, sizeof(name), "DUNE.%s", suffix);
		if (!File_Exists(name)) {
			if (i == LANGUAGE_ENGLISH) return false;
			continue;
		}
		if (!String_LoadLanguage(suffix)) return false;
		String_BankName(name, suffix);
		FILE *out = AtariPack_InstallOpen(name);
		uint16 bytes = s_strings[s_stringsCount] + 1;
		uint8 header[8] = {'S', 'T', 'B', '1'};
		WRITE_LE_UINT16(header + 4, s_stringsCount);
		WRITE_LE_UINT16(header + 6, bytes);
		for (uint16 j = 0; j < s_stringsCount; j++) s_strings[j] = HTOLE16(s_strings[j]);
		bool ok = out != NULL && fwrite(header, 1, sizeof(header), out) == sizeof(header) &&
		    fwrite(s_strings, 2, s_stringsCount, out) == s_stringsCount &&
		    fwrite(s_stringsBuffer, 1, bytes, out) == bytes;
		if (out != NULL) ok = AtariPack_InstallClose(name, out, ok);
		String_Uninit();
		if (!ok) return false;
	}
	return true;
}

bool String_InstallHelp(const char *source)
{
	char name[13];
	uint8 header[8] = {'H', 'T', 'B', '1'}, info[12], *subjects = NULL;
	char *packed = NULL, *text = NULL;
	FILE *out = NULL;
	bool ok = false;
	String_HelpBankName(name, source);
	uint8 file = ChunkFile_Open(source);
	if (file == FILE_INVALID) return false;
	uint32 size = File_GetSize(file);
	if (ChunkFile_Seek(file, HTOBE32(CC_INFO)) < sizeof(info)) goto done;
	File_Seek(file, 8, SEEK_CUR);
	if (File_Read(file, info, sizeof(info)) != sizeof(info)) goto done;
	uint32 cap = READ_BE_UINT32(info + 8);
	uint32 length = ChunkFile_Seek(file, HTOBE32(CC_NAME));
	uint32 start = File_Seek(file, 8, SEEK_CUR);
	if (cap == 0 || cap > 16383 || length == 0 || length > UINT16_MAX ||
	    start > size || length > size - start) goto done;
	subjects = malloc(length);
	packed = malloc(cap);
	text = malloc(cap * 2 + 1);
	if (subjects == NULL || packed == NULL || text == NULL ||
	    File_Read(file, subjects, length) != length) goto done;
	out = AtariPack_InstallOpen(name);
	if (out == NULL) goto done;
	WRITE_LE_UINT16(header + 4, length);
	if (fwrite(header, 1, sizeof(header), out) != sizeof(header) ||
	    fwrite(subjects, 1, length, out) != length ||
	    ((length & 1) && fputc(0, out) == EOF)) goto done;
	uint32 offset = sizeof(header) + ((length + 1) & ~1UL);
	for (uint32 i = 0; i < length;) {
		uint8 *subject = subjects + i;
		uint8 step = subject[0];
		if (step < 9 || step > length - i || memchr(subject + 7, '\0', step - 8) == NULL) goto done;
		uint32 original = READ_BE_UINT32(subject + 1);
		if (original < start + length || original >= size) goto done;
		uint32 available = min(cap, size - original);
		File_Seek(file, original, SEEK_SET);
		if (File_Read(file, packed, available) != available || !String_HasTerminator(packed, available)) goto done;
		uint16 bytes = String_DecompressAndTranslate(packed, text, cap * 2 + 1) + 1;
		uint8 count[2];
		WRITE_LE_UINT16(count, bytes);
		if (fwrite(count, 1, sizeof(count), out) != sizeof(count) ||
		    fwrite(text, 1, bytes, out) != bytes ||
		    ((bytes & 1) && fputc(0, out) == EOF)) goto done;
		subject[1] = offset >> 24; subject[2] = offset >> 16;
		subject[3] = offset >> 8; subject[4] = offset;
		offset += sizeof(count) + ((bytes + 1) & ~1u);
		i += step;
	}
	ok = fseek(out, sizeof(header), SEEK_SET) == 0 && fwrite(subjects, 1, length, out) == length;
done:
	ChunkFile_Close(file);
	free(subjects);
	free(packed);
	free(text);
	return out != NULL && AtariPack_InstallClose(name, out, ok);
}
#elif defined(ATARI_ST_ONLY)
uint8 *String_HelpReadDirectory(const char *source, uint32 *length)
{
	char name[13];
	uint8 header[8], *data = NULL;
	*length = 0;
	String_HelpBankName(name, source);
	AtariAsset file = AtariAsset_Open(name, false);
	if (file == ATARI_ASSET_INVALID) return NULL;
	if (AtariAsset_Read(header, 1, sizeof(header), file) == sizeof(header) &&
	    memcmp(header, "HTB1", 4) == 0) {
		uint16 bytes = READ_LE_UINT16(header + 4);
		if (bytes != 0 && AtariAsset_Size(file) >= (long)sizeof(header) + bytes) {
			data = malloc(bytes);
			if (data != NULL && AtariAsset_Read(data, 1, bytes, file) == bytes)
				*length = bytes;
			else {
				free(data);
				data = NULL;
			}
		}
	}
	AtariAsset_Close(file);
	return data;
}

bool String_HelpReadTopic(const char *source, uint32 offset, char *text, uint32 capacity)
{
	char name[13];
	uint8 header[8], count[2];
	String_HelpBankName(name, source);
	AtariAsset file = AtariAsset_Open(name, false);
	if (file == ATARI_ASSET_INVALID) return false;
	long size = AtariAsset_Size(file);
	bool ok = size >= (long)sizeof(header) &&
	    AtariAsset_Read(header, 1, sizeof(header), file) == sizeof(header) &&
	    memcmp(header, "HTB1", 4) == 0 && !(offset & 1) &&
	    offset >= sizeof(header) + ((READ_LE_UINT16(header + 4) + 1u) & ~1u) &&
	    offset <= (uint32)size - sizeof(count) &&
	    AtariAsset_Seek(file, offset, SEEK_SET) &&
	    AtariAsset_Read(count, 1, sizeof(count), file) == sizeof(count);
	if (ok) {
		uint16 bytes = READ_LE_UINT16(count);
		ok = bytes != 0 && bytes <= capacity && bytes <= (uint32)size - offset - sizeof(count) &&
		    AtariAsset_Read(text, 1, bytes, file) == bytes && memchr(text, '\0', bytes) == text + bytes - 1;
	}
	AtariAsset_Close(file);
	return ok;
}
#endif

/**
 * Unloads the language files in the memory.
 */
void String_Uninit(void)
{
#if !defined(ATARI_ST_ONLY) || defined(ATARI_WSA_INSTALLER)
	free(s_stringsBuffer);
#endif
	s_stringsBuffer = NULL;
	free(s_strings);
	s_strings = NULL;
	s_stringsCount = 0;
}

/**
 * Go to the next string.
 * @param ptr Pointer to the current string.
 * @return Pointer to the next string.
 */
uint8 *String_NextString(uint8* ptr)
{
	ptr += *ptr;
	while (*ptr == 0) ptr++;
	return ptr;
}

/**
 * Go to the previous string.
 * @param ptr Pointer to the current string.
 * @return Pointer to the previous string.
 */
uint8 *String_PrevString(uint8 *ptr)
{
	do {
		ptr--;
	} while (*ptr == 0);
	ptr -= *ptr - 1;
	return ptr;
}

void String_Trim(char *string)
{
	char *s = string + strlen(string) - 1;
	while (s >= string && isspace((uint8)*s)) {
		*s = '\0';
		s--;
	}
}

/* Stop at the first missing or out-of-range field, as with a partial scan. */
uint16 String_ParseDecimalList(const char *text, long *values, uint16 count, long min, long max)
{
	uint16 i;

	for (i = 0; i < count; i++) {
		char *end;
		long value = strtol(text, &end, 10);

		if (end == text || value < min || value > max) break;
		values[i] = value;
		if (*end != ',') return i + 1;
		text = end + 1;
	}
	return i;
}
