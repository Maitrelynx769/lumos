#include "terminal.h"
#include "../kernel/libc.h"

static char cells[TERMINAL_ROWS][TERMINAL_COLS];
static size_t current_row;
static size_t current_column;
static int initialized;
static int dirty;

static void scroll(void) {
    for (size_t row = 1; row < TERMINAL_ROWS; ++row) {
        memcpy(cells[row - 1], cells[row], TERMINAL_COLS);
    }
    memset(cells[TERMINAL_ROWS - 1], ' ', TERMINAL_COLS);
    current_row = TERMINAL_ROWS - 1;
}

void terminal_init(void) {
    initialized = 1;
    terminal_clear();
}

void terminal_clear(void) {
    if (!initialized) {
        return;
    }
    for (size_t row = 0; row < TERMINAL_ROWS; ++row) {
        memset(cells[row], ' ', TERMINAL_COLS);
    }
    current_row = 0;
    current_column = 0;
    dirty = 1;
}

void terminal_putc(char character) {
    if (!initialized) {
        return;
    }
    if (character == '\n') {
        current_column = 0;
        ++current_row;
    } else if (character == '\r') {
        current_column = 0;
    } else if (character == '\b') {
        if (current_column > 0) {
            --current_column;
            cells[current_row][current_column] = ' ';
        } else if (current_row > 0) {
            --current_row;
            current_column = TERMINAL_COLS - 1;
            cells[current_row][current_column] = ' ';
        }
    } else if (character >= 32 && character <= 126) {
        cells[current_row][current_column] = character;
        ++current_column;
        if (current_column >= TERMINAL_COLS) {
            current_column = 0;
            ++current_row;
        }
    } else {
        return;
    }
    if (current_row >= TERMINAL_ROWS) {
        scroll();
    }
    dirty = 1;
}

void terminal_write(const void *data, size_t length) {
    if (data == 0) {
        return;
    }
    const char *bytes = data;
    for (size_t index = 0; index < length; ++index) {
        terminal_putc(bytes[index]);
    }
}

char terminal_get_cell(size_t row, size_t column) {
    if (row >= TERMINAL_ROWS || column >= TERMINAL_COLS) {
        return ' ';
    }
    return cells[row][column];
}

int terminal_is_dirty(void) {
    return initialized && dirty;
}

void terminal_clear_dirty(void) {
    if (initialized) {
        dirty = 0;
    }
}
