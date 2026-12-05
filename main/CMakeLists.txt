# Black Magic Debug for ESP32 as an ESP-IDF component.
#
# The Black Magic Debug core lives directly in this directory and the debug
# targets in target/, both synced from upstream with scripts/sync_upstream.sh.
# The ESP32 platform layer is main.c, platform.[ch], gdb_if.c, swo_uart.c,
# usb.h and stm32flash/.

file(GLOB bmd_core_sources ${CMAKE_CURRENT_LIST_DIR}/*.c)
file(GLOB bmd_target_sources ${CMAKE_CURRENT_LIST_DIR}/target/*.c)
file(GLOB stm32flash_sources ${CMAKE_CURRENT_LIST_DIR}/stm32flash/*.c)

# The generic TAP drivers are only for platforms without their own low-level
# routines; we use the bit-banged jtagtap.c/swdptap.c. The Cortex-A ARMv8 and
# CoreSight CTI support are only built into BMDA upstream (weak no-op probes
# are used otherwise).
# RTT needs a platform backend (rtt_if.h) which this port does not have yet.
list(FILTER bmd_core_sources EXCLUDE REGEX "/rtt\\.c$")
list(FILTER bmd_target_sources EXCLUDE REGEX "/(jtagtap_generic|swdptap_generic|cortexa_armv8|arm_coresight_cti)\\.c$")

idf_component_register(
	SRCS ${bmd_core_sources} ${bmd_target_sources} ${stm32flash_sources}
	INCLUDE_DIRS "." "target" "stm32flash"
	REQUIRES driver esp_wifi esp_event esp_netif esp_timer nvs_flash lwip
)

# Firmware version string, as upstream generates it with meson
execute_process(
	COMMAND git describe --always --dirty --tags
	WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
	OUTPUT_VARIABLE BMD_GIT_VERSION
	OUTPUT_STRIP_TRAILING_WHITESPACE
	ERROR_QUIET
)
if(NOT BMD_GIT_VERSION)
	set(BMD_GIT_VERSION "unknown")
endif()

target_compile_definitions(${COMPONENT_LIB} PRIVATE
	CONFIG_BMDA=0
	NO_LIBOPENCM3=1
	BMD_ESP32_GIT_VERSION="${BMD_GIT_VERSION}"
	# Architectures
	CONFIG_CORTEXM=1
	CONFIG_CORTEXAR=1
	CONFIG_RISCV=1
	CONFIG_RISCV_ACCEL=1
	# Target families (same set as an upstream build with all targets enabled)
	CONFIG_APOLLO3=1
	CONFIG_AT32=1
	CONFIG_CH32=1
	CONFIG_CH579=1
	CONFIG_EFM32=1
	CONFIG_GD32=1
	CONFIG_HC32=1
	CONFIG_HPM=1
	CONFIG_LATTICE=1
	CONFIG_LPC=1
	CONFIG_MM32=1
	CONFIG_NRF=1
	CONFIG_NXP=1
	CONFIG_PUYA=1
	CONFIG_RA=1
	CONFIG_RZ=1
	CONFIG_RP=1
	CONFIG_SAM=1
	CONFIG_STM=1
	CONFIG_TI=1
	CONFIG_TI_ICEPICK=1
	CONFIG_XILINX=1
)

target_compile_options(${COMPONENT_LIB} PRIVATE
	-Wno-error
	-Wno-char-subscripts
	-Wno-unused-parameter
)
