# PlatformIO post-build step: write $BUILD_DIR/firmware-merged.bin, one image
# with bootloader, partition table and app that is flashed at offset 0x0
# (e.g. with https://espressif.github.io/esptool-js/ from a Chromebook).
Import("env")


def merge_bin(source, target, env):
    args = []
    for offset, path in env.get("FLASH_EXTRA_IMAGES", []):
        args += [env.subst(str(offset)), '"%s"' % env.subst(path)]
    args += [env.subst("$ESP32_APP_OFFSET"), '"%s"' % env.subst("$BUILD_DIR/${PROGNAME}.bin")]
    board = env.BoardConfig()
    env.Execute(
        " ".join(
            [
                '"$PYTHONEXE"',
                '"$OBJCOPY"',
                "--chip", board.get("build.mcu"),
                "merge_bin",
                "-o", '"$BUILD_DIR/firmware-merged.bin"',
                "--flash_mode", "dio",
                "--flash_size", board.get("upload.flash_size", "4MB"),
            ]
            + args
        )
    )


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", merge_bin)
