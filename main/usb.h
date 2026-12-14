/*
 * ESP32 stand-in for the upstream platforms/common/usb.h.
 *
 * command.c includes "usb.h" when PLATFORM_HAS_SWO is set and reports the
 * SWO endpoint number to the user. This probe has no USB device stack, the
 * SWO data is printed to the GDB console instead (see swo_uart.c).
 */
#ifndef PLATFORMS_ESP32_USB_H
#define PLATFORMS_ESP32_USB_H

#define SWO_ENDPOINT 0U

#endif /* PLATFORMS_ESP32_USB_H */
