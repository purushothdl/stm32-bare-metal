#include "cli.h"
#include "commands.h"
#include "delay.h"
#include "fmt.h"
#include "game.h"
#include "input.h"
#include "tick.h"
#include "uart.h"

/* Input and the game: see the joystick as numbers, then play. */

#define STICK_PAUSE_MS  100u

static const char *dir_name(int8_t d, const char *minus, const char *plus)
{
    return d < 0 ? minus : (d > 0 ? plus : "-");
}

void cmd_stick(char *args[])
{
    input_t in;
    (void)args;

    cli_print_num("centre x ", input_centre_x());
    cli_print_num("  y ", input_centre_y());
    cli_print_num("  dead zone ", INPUT_DEAD_ZONE);
    uart_puts("\r\nany key stops\r\n");

    while (uart_rx_empty()) {
        input_read(&in);
        /* \r: back to the start of the line, so it updates in place. */
        cli_print_num("\rx ", in.raw_x);
        cli_print_num("  y ", in.raw_y);
        uart_puts("  ->  ");
        uart_puts(dir_name(in.dx, "left ", "right"));
        uart_puts(" ");
        uart_puts(dir_name(in.dy, "up  ", "down"));
        uart_puts(in.fire ? "  FIRE" : "      ");
        uart_puts("      ");                /* covers a longer line before it */
        delay_ms(STICK_PAUSE_MS);
    }
    (void)uart_rx_pop();                    /* the key that stopped it */
    uart_puts("\r\n");
}

#define PLAY_HZ_MIN     10u
#define PLAY_HZ_MAX     60u

static int key_pressed(void)
{
    if (uart_rx_empty()) {
        return 0;
    }
    (void)uart_rx_pop();
    return 1;
}

void cmd_play(char *args[])
{
    uint32_t hz;
    game_stats_t st;

    if (!parse_u32(args[0], &hz) || hz < PLAY_HZ_MIN || hz > PLAY_HZ_MAX) {
        uart_puts("play <10-60>\r\n");
        return;
    }
    uart_puts("any key stops\r\n");
    game_run(hz, key_pressed, &st);

    cli_print_num("tick us ", tick_period_us());
    cli_print_num("  ticks ", st.ticks);
    cli_print_num("  frames ", st.frames);
    cli_print_num("  missed ", st.missed);
    uart_puts("\r\n");
    if (st.frames > 0u) {
        cli_print_num("frame us: average ", st.work_total_us / st.frames);
        cli_print_num("  longest ", st.work_max_us);
        uart_puts("\r\n");
    }
    cli_print_num("shots ", st.shots);
    cli_print_num("  refused (no free slot) ", st.refused);
    cli_print_num("  hits ", st.hits);
    cli_print_num("  rounds lost ", st.rounds);
    cli_print_num("  best ", st.best);
    uart_puts("\r\n");
}
