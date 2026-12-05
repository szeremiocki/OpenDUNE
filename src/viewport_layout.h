#ifndef VIEWPORT_LAYOUT_H
#define VIEWPORT_LAYOUT_H

enum { VIEWPORT_CLASSIC_COLUMNS = 15, VIEWPORT_MAX_COLUMNS = 20 };

#ifdef TOS
extern uint16 g_viewportColumns;
#else
#define g_viewportColumns VIEWPORT_CLASSIC_COLUMNS
#endif

#define VIEWPORT_PIXEL_WIDTH (g_viewportColumns * 16)
#define VIEWPORT_COLUMN_BITS ((1UL << g_viewportColumns) - 1)
#define VIEWPORT_COLUMNS_BETWEEN(first, end) ((1UL << (end)) - (1UL << (first)))

#define VIEWPORT_RADAR_X 256
#define VIEWPORT_RADAR_Y 136
#define VIEWPORT_RADAR_SIZE 64
#define VIEWPORT_RADAR_COLUMNS (0xFUL << (VIEWPORT_RADAR_X / 16))
#define VIEWPORT_WIDE (g_viewportColumns == VIEWPORT_MAX_COLUMNS)
#define VIEWPORT_OVER_RADAR(x, y) ((x) >= VIEWPORT_RADAR_X && (y) >= VIEWPORT_RADAR_Y && \
    (x) < VIEWPORT_RADAR_X + VIEWPORT_RADAR_SIZE && (y) < VIEWPORT_RADAR_Y + VIEWPORT_RADAR_SIZE)

#endif
