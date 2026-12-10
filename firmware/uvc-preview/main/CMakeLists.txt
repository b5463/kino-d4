idf_component_register(
  SRCS "main.c"
  INCLUDE_DIRS "."
  # The pin map is camnode's, not a copy of it: one file owns every XIAO GPIO.
  PRIV_INCLUDE_DIRS "../../camnode/main"
  REQUIRES esp32-camera usb_device_uvc esp_driver_gpio esp_driver_usb_serial_jtag
)

file(READ "${CMAKE_CURRENT_LIST_DIR}/../../VERSION" KINO_FW_VERSION)
string(STRIP "${KINO_FW_VERSION}" KINO_FW_VERSION)
# file(READ) is configure-time: without this a VERSION edit in an existing
# build dir ships the old banner (camnode/main/CMakeLists.txt has the same).
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_LIST_DIR}/../../VERSION")
target_compile_definitions(${COMPONENT_LIB} PRIVATE KINO_FW_VERSION="${KINO_FW_VERSION}")
