# Boox Picco: refuse `pio run -t upload`. PlatformIO would write its own
# bootloader and partition table and put the app at the first app slot,
# which on the Picco is Boox's recovery app ("safeboot"). Sami goes only into
# the stock `app` slot at 0xE0000, written on its own:
#
#   esptool.py --chip esp32s3 write_flash 0xE0000 .pio/build/esp32s3-picco/firmware.bin
Import("env")


def refuse_upload(source, target, env):
    print(
        "\n[picco] Not uploading: on the Picco only the app slot may be written.\n"
        "        esptool.py --chip esp32s3 write_flash 0xE0000 "
        + env.subst("$BUILD_DIR/${PROGNAME}.bin")
        + "\n"
    )
    env.Exit(1)


env.AddPreAction("upload", refuse_upload)
