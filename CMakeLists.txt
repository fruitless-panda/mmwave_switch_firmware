cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(mmwave_zephyr)

target_sources(app PRIVATE
  src/main.c
  src/relay.c
  src/touch.c
  src/radar.c
  src/radar_frame.c
  src/calibration.c
  src/presence.c
  src/intrusion.c
  src/wifi.c
  src/portal.c
  src/form.c
  src/cloud.c
  src/command.c
)

generate_inc_file_for_target(app certs/ca.pem ${ZEPHYR_BINARY_DIR}/include/generated/ca.pem.inc)

# Portal web pages registered with HTTP_RESOURCE_DEFINE()
zephyr_linker_sources(SECTIONS sections-rom.ld)
