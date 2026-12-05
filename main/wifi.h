#ifndef WIFI_H
#define WIFI_H

#include <stdbool.h>
#include <stddef.h>

/* Start the WiFi driver in the mode selected in menuconfig */
void wifi_init(void);

/*
 * Station mode: block until connected, asking for settings on the serial
 * console if the saved ones don't work. Access point mode: returns at once.
 */
void wifi_wait_connected(void);

/* Handle lost connections and "monitor wifi" requests, never returns */
void wifi_supervise(void);

/* The probe's IP address as text, false if it has none */
bool wifi_get_ip(char *buf, size_t len);

#endif /* WIFI_H */
