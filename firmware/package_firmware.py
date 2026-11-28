from pathlib import Path
from shutil import copyfile
from subprocess import run

Import("env")


def make_flash_images(source, target, env):
    build_dir = Path(env.subst("$BUILD_DIR"))
    app = build_dir / (env.subst("$PROGNAME") + ".bin")
    merged = build_dir / "WarWaddler-CardputerADV-usb.bin"
    command = [
        env.subst("$PYTHONEXE"), env.subst("$OBJCOPY").strip('"'),
        "--chip", "esp32s3", "merge_bin",
        "--flash_size", env.BoardConfig().get("upload.flash_size"),
        "-o", str(merged),
    ]
    for address, path in env["FLASH_EXTRA_IMAGES"]:
        command.extend((env.subst(str(address)), env.subst(str(path)).strip('"')))
    app_offset = env.subst("$ESP32_APP_OFFSET")
    command.extend((app_offset, str(app)))
    run(command, check=True)
    copyfile(app, build_dir / "WarWaddler-CardputerADV-app.bin")


env.AddCustomTarget(
    "flash_images",
    "$BUILD_DIR/${PROGNAME}.bin",
    make_flash_images,
    title="Build WarWaddler flash images",
    description="Package the Cardputer ADV USB and application images without flashing a device.",
)
