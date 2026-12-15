#ifndef AUDIO_ATARI_PCM_H
#define AUDIO_ATARI_PCM_H

#include <string.h>

#include "types.h"

#define ATARI_PCM_RATE 6258u
#define ATARI_PCM_MAGIC "S6P1"

/* Disk: magic, big-endian payload length, signed PCM. In RAM: same, starting at the length. */
enum { ATARI_PCM_HEADER = 8, ATARI_PCM_MAX = 32768 };

static inline bool AtariPCM_Name(const char *voc, char name[13])
{
	const char *dot = strrchr(voc, '.');
	size_t stem;

	if (dot == NULL || strlen(dot) != 4) return false;
	stem = (size_t)(dot - voc);
	if (stem == 0 || stem > 8) return false;
	memcpy(name, voc, stem);
	memcpy(name + stem, ".S6P", 5);
	return true;
}

#endif
