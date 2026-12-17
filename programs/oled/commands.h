#ifndef COMMANDS_H
#define COMMANDS_H

#include "i2c.h"

/*
 * The command-line handlers, grouped by job. main.c holds the one table
 * that lists them all (the CLI takes a single table).
 *
 *   cmd_display.c   bring-up and drawing: scan, speed, init, invert,
 *                   clear, pixel, box, border, show
 *   cmd_bench.c     measurements: time, tear
 *   cmd_play.c      input and the game: stick, play
 */

/* cmd_display.c */
void cmd_scan(char *args[]);
void cmd_speed(char *args[]);
void cmd_init(char *args[]);
void cmd_invert(char *args[]);
void cmd_clear(char *args[]);
void cmd_pixel(char *args[]);
void cmd_box(char *args[]);
void cmd_border(char *args[]);
void cmd_show(char *args[]);

/* cmd_bench.c */
void cmd_time(char *args[]);
void cmd_tear(char *args[]);

/* cmd_play.c */
void cmd_stick(char *args[]);
void cmd_play(char *args[]);

/* Shared by the handlers (in cmd_display.c). */
void print_result(i2c_result_t r);      /* its name and a new line */
void print_speed(void);                 /* the I2C clock the settings give */
void show_and_wait(void);               /* send the frame; print an error if there is one */

#endif
