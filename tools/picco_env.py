# Boox Picco build settings that platformio.ini can't express.
#
# 1. Size check: the Picco's table (picco_16MB.csv) has two app slots, Boox's
#    small recovery app ("safeboot", 768 KB) and the `app` slot Sami goes
#    into (14.4 MB). PlatformIO may measure the firmware against the first;
#    measure it against `app`.
#
# 2. Refuse `pio run -t upload`. PlatformIO would write its own bootloader
#    and partition table and put the app at the first app slot, over Boox's
#    recovery app. Sami goes only into the `app` slot at 0xE0000, on its own:
#
#      esptool.py --chip esp32s3 write_flash 0xE0000 .pio/build/esp32s3-picco/firmware.bin
Import("env")

PICCO_APP_SLOT_SIZE = 0xE70000

env.BoardConfig().update("upload.maximum_size", PICCO_APP_SLOT_SIZE)


def refuse_upload(source, target, env):
    print(
        "\n[picco] Not uploading: on the Picco only the app slot may be written.\n"
        "        esptool.py --chip esp32s3 write_flash 0xE0000 "
        + env.subst("$BUILD_DIR/${PROGNAME}.bin")
        + "\n"
    )
    env.Exit(1)


env.AddPreAction("upload", refuse_upload)
