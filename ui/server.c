#include "server.h"
#include "terminal.h"
#include "../drivers/framebuffer.h"
#include "../drivers/mouse.h"
#include "../drivers/timer.h"

#define MAX_WINDOWS 2
#define WINDOW_TITLE_HEIGHT 24
#define TASKBAR_HEIGHT 32
#define RENDER_INTERVAL_TICKS 5
#define WINDOW_TERMINAL 0
#define WINDOW_CLOCK 1

struct window {
    int x;
    int y;
    int width;
    int height;
    const char *title;
    int type;
    int visible;
};

static struct window windows[MAX_WINDOWS];
static int order[MAX_WINDOWS];
static int screen_width;
static int screen_height;
static int running;
static int needs_render;
static int dragged_window = -1;
static int drag_offset_x;
static int drag_offset_y;
static uint8_t previous_buttons;
static uint64_t last_second;
static uint64_t last_render;
static int has_rendered;
static struct mouse_state cursor_state;

static int point_in_rect(int x, int y, int left, int top, int width, int height) {
    return x >= left && y >= top && x < left + width && y < top + height;
}

static void clamp_window(struct window *window) {
    if (window->width > screen_width) {
        window->width = screen_width;
    }
    if (window->height > screen_height - TASKBAR_HEIGHT) {
        window->height = screen_height - TASKBAR_HEIGHT;
    }
    int maximum_x = screen_width - window->width;
    int maximum_y = screen_height - TASKBAR_HEIGHT - window->height;
    if (maximum_y < 0) {
        maximum_y = 0;
    }
    if (window->x < 0) {
        window->x = 0;
    } else if (window->x > maximum_x) {
        window->x = maximum_x;
    }
    if (window->y < 0) {
        window->y = 0;
    } else if (window->y > maximum_y) {
        window->y = maximum_y;
    }
}

static void bring_to_front(int index) {
    int position = 0;
    while (position < MAX_WINDOWS && order[position] != index) {
        ++position;
    }
    if (position == MAX_WINDOWS) {
        return;
    }
    for (int current = position; current < MAX_WINDOWS - 1; ++current) {
        order[current] = order[current + 1];
    }
    order[MAX_WINDOWS - 1] = index;
}

static int handle_taskbar_click(int x, int y) {
    if (y < screen_height - TASKBAR_HEIGHT) {
        return 0;
    }
    if (x >= 8 && x < 108) {
        windows[WINDOW_TERMINAL].visible = 1;
        bring_to_front(WINDOW_TERMINAL);
        needs_render = 1;
        return 1;
    }
    if (x >= 120 && x < 200) {
        windows[WINDOW_CLOCK].visible = 1;
        bring_to_front(WINDOW_CLOCK);
        needs_render = 1;
        return 1;
    }
    return 0;
}

static void handle_mouse(const struct mouse_state *state) {
    int left_pressed = (state->buttons & 1) != 0;
    int newly_pressed = left_pressed && (previous_buttons & 1) == 0;
    if (newly_pressed) {
        dragged_window = -1;
        if (!handle_taskbar_click(state->x, state->y)) {
            for (int position = MAX_WINDOWS - 1; position >= 0; --position) {
                int index = order[position];
                struct window *window = &windows[index];
                if (!window->visible) {
                    continue;
                }
                int close_x = window->x + window->width - 24;
                if (point_in_rect(state->x, state->y, close_x, window->y + 5, 16, 16)) {
                    window->visible = 0;
                    needs_render = 1;
                    break;
                }
                if (point_in_rect(state->x, state->y, window->x, window->y,
                                  window->width, WINDOW_TITLE_HEIGHT)) {
                    dragged_window = index;
                    drag_offset_x = state->x - window->x;
                    drag_offset_y = state->y - window->y;
                    bring_to_front(index);
                    needs_render = 1;
                    break;
                }
            }
        }
    }
    if (dragged_window >= 0) {
        if (left_pressed) {
            struct window *window = &windows[dragged_window];
            window->x = state->x - drag_offset_x;
            window->y = state->y - drag_offset_y;
            clamp_window(window);
            needs_render = 1;
        } else {
            dragged_window = -1;
        }
    }
    previous_buttons = state->buttons;
}

static void draw_window_frame(const struct window *window) {
    framebuffer_fill_rect(window->x, window->y, window->width, window->height, 0x303844);
    framebuffer_fill_rect(window->x, window->y, window->width, WINDOW_TITLE_HEIGHT, 0x175CD3);
    framebuffer_draw_text(window->x + 8, window->y + 7, window->title, 0xFFFFFF, 1);
    framebuffer_fill_rect(window->x + window->width - 24, window->y + 5, 16, 16, 0xF79009);
    framebuffer_draw_text(window->x + window->width - 20, window->y + 8, "X", 0x101828, 1);
    framebuffer_fill_rect(window->x + 4, window->y + 28, window->width - 8,
                          window->height - 32, 0x101828);
}

static void draw_terminal_window(const struct window *window) {
    draw_window_frame(window);
    char line[TERMINAL_COLS + 1];
    for (size_t row = 0; row < TERMINAL_ROWS; ++row) {
        for (size_t column = 0; column < TERMINAL_COLS; ++column) {
            line[column] = terminal_get_cell(row, column);
        }
        line[TERMINAL_COLS] = '\0';
        framebuffer_draw_text(window->x + 12, window->y + 34 + row * 16,
                              line, 0xF2F4F7, 2);
    }
}

static void format_time(char output[9]) {
    uint64_t seconds = timer_ticks() / 100;
    uint64_t hours = (seconds / 3600) % 100;
    uint64_t minutes = (seconds / 60) % 60;
    uint64_t remaining = seconds % 60;
    output[0] = (char)('0' + (hours / 10) % 10);
    output[1] = (char)('0' + hours % 10);
    output[2] = ':';
    output[3] = (char)('0' + (minutes / 10) % 10);
    output[4] = (char)('0' + minutes % 10);
    output[5] = ':';
    output[6] = (char)('0' + (remaining / 10) % 10);
    output[7] = (char)('0' + remaining % 10);
    output[8] = '\0';
}

static void draw_clock_window(const struct window *window) {
    draw_window_frame(window);
    char time[9];
    format_time(time);
    framebuffer_draw_text(window->x + 16, window->y + 40, "UPTIME", 0x84ADFF, 2);
    framebuffer_draw_text(window->x + 16, window->y + 72, time, 0x32D583, 3);
    framebuffer_draw_text(window->x + 16, window->y + 112, "PIT 100 HZ", 0xF2F4F7, 1);
}

static void draw_taskbar(void) {
    int top = screen_height - TASKBAR_HEIGHT;
    framebuffer_fill_rect(0, top, screen_width, TASKBAR_HEIGHT, 0x202838);
    framebuffer_fill_rect(8, top + 8, 100, 20,
                          windows[WINDOW_TERMINAL].visible ? 0x175CD3 : 0x303844);
    framebuffer_draw_text(16, top + 14, "TERMINAL", 0xFFFFFF, 1);
    framebuffer_fill_rect(120, top + 8, 80, 20,
                          windows[WINDOW_CLOCK].visible ? 0x175CD3 : 0x303844);
    framebuffer_draw_text(128, top + 14, "CLOCK", 0xFFFFFF, 1);
}

static void draw_cursor(void) {
    static const char *rows[] = {
        "X.......", "XX......", "XWX.....", "XWWX....",
        "XWWWX...", "XWWWWX..", "XWWWWWX.", "XWWWWWWX",
        "XWWWXXX.", "XWX.X...", "XX..X...", "X......."
    };
    int x = cursor_state.x;
    int y = cursor_state.y;
    if (x > screen_width - 8) {
        x = screen_width - 8;
    }
    if (y > screen_height - 12) {
        y = screen_height - 12;
    }
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    for (int row = 0; row < 12; ++row) {
        for (int column = 0; column < 8; ++column) {
            if (rows[row][column] == 'X') {
                framebuffer_fill_rect(x + column, y + row, 1, 1, 0x000000);
            } else if (rows[row][column] == 'W') {
                framebuffer_fill_rect(x + column, y + row, 1, 1, 0xFFFFFF);
            }
        }
    }
}

static void render(void) {
    framebuffer_fill(0x101828);
    framebuffer_fill_rect(0, 0, screen_width, 28, 0x175CD3);
    framebuffer_draw_text(12, 9, "LUMOS DESKTOP", 0xFFFFFF, 1);
    for (int position = 0; position < MAX_WINDOWS; ++position) {
        int index = order[position];
        if (!windows[index].visible) {
            continue;
        }
        if (windows[index].type == WINDOW_TERMINAL) {
            draw_terminal_window(&windows[index]);
        } else {
            draw_clock_window(&windows[index]);
        }
    }
    draw_taskbar();
    draw_cursor();
}

int ui_server_init(int width, int height) {
    if (width < 800 || height < 600 || mouse_init(width, height) != 0) {
        return -1;
    }
    screen_width = width;
    screen_height = height;
    windows[WINDOW_TERMINAL] = (struct window){
        .x = 32, .y = 48, .width = 620, .height = 260,
        .title = "TERMINAL", .type = WINDOW_TERMINAL, .visible = 1
    };
    windows[WINDOW_CLOCK] = (struct window){
        .x = width - 332, .y = 48, .width = 300, .height = 150,
        .title = "CLOCK", .type = WINDOW_CLOCK, .visible = 1
    };
    clamp_window(&windows[WINDOW_TERMINAL]);
    clamp_window(&windows[WINDOW_CLOCK]);
    order[0] = WINDOW_TERMINAL;
    order[1] = WINDOW_CLOCK;
    dragged_window = -1;
    previous_buttons = 0;
    terminal_init();
    mouse_get_state(&cursor_state);
    running = 1;
    needs_render = 0;
    last_second = timer_ticks() / 100;
    render();
    terminal_clear_dirty();
    last_render = timer_ticks();
    has_rendered = 1;
    return 0;
}

void ui_server_poll(void) {
    if (!running) {
        return;
    }
    if (terminal_is_dirty()) {
        needs_render = 1;
    }
    struct mouse_state state;
    mouse_get_state(&state);
    cursor_state = state;
    if (state.changed) {
        handle_mouse(&state);
        needs_render = 1;
    }
    uint64_t second = timer_ticks() / 100;
    if (second != last_second) {
        last_second = second;
        needs_render = 1;
    }
    uint64_t now = timer_ticks();
    if (needs_render && (!has_rendered || now - last_render >= RENDER_INTERVAL_TICKS)) {
        render();
        terminal_clear_dirty();
        needs_render = 0;
        last_render = now;
        has_rendered = 1;
    }
}
