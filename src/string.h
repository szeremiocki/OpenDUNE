/** @file src/string.h String definitions. */

#ifndef STRING_H
#define STRING_H

/**
 * Types of Language available in the game.
 */
typedef enum Language {
	LANGUAGE_ENGLISH     = 0,
	LANGUAGE_FRENCH      = 1,
	LANGUAGE_GERMAN      = 2,
	LANGUAGE_ITALIAN     = 3,
	LANGUAGE_SPANISH     = 4,

	LANGUAGE_MAX         = 5,
	LANGUAGE_INVALID     = 0xFF
} Language;

extern const char * const g_languageSuffixes[LANGUAGE_MAX];

extern uint16 String_DecompressAndTranslate(const char *source, char *dest, uint16 destLen);
extern const char *String_GenerateFilename(const char *name);
extern char *String_Get_ByIndex(uint16 stringID);
extern bool String_Init(void);
extern void String_Uninit(void);
#ifdef ATARI_ST_ONLY
extern bool String_Install(void);
extern bool String_InstallHelp(const char *source);
extern uint8 *String_HelpReadDirectory(const char *source, uint32 *length);
extern bool String_HelpReadTopic(const char *source, uint32 offset, char *text, uint32 capacity);
#endif
extern uint8 *String_NextString(uint8 *ptr);
extern uint8 *String_PrevString(uint8 *ptr);
extern void String_Trim(char *string);
extern uint16 String_ParseDecimalList(const char *text, long *values, uint16 count, long min, long max);

#endif /* STRING_H */
