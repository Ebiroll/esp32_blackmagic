#ifndef CONSOLE_H
#define CONSOLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* True if lines can be read from the ESP32's serial console */
bool console_available(void);

/*
 * Read a line from the ESP32's serial console with echo and basic editing.
 * Returns false if nothing was typed for timeout_ms (0 waits forever).
 * When hide is set, typed characters are echoed as '*'.
 */
bool console_read_line(char *buf, size_t len, uint32_t timeout_ms, bool hide);

#endif /* CONSOLE_H */
