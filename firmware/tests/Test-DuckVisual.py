"""Render the exact indexed art used by the firmware, without an LCD."""

import argparse
import hashlib
from pathlib import Path
import re
import struct
import zlib
from zipfile import ZipFile


def extract(archive, name):
    entry = next(item for item in archive.namelist() if item.replace("\\", "/").rsplit("/", 1)[-1] == name)
    return archive.read(entry)


def function(source, name):
    start = source.index("{", source.index(name + "("))
    count = 1
    end = start + 1
    while count:
        count += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def palette_index(symbol, face):
    if symbol.isdigit():
        return int(symbol)
    slot = ord(symbol) - ord("a") if symbol.islower() else 26 + ord(symbol) - ord("A")
    return int(face[slot])


def raster(pose, face):
    return [[palette_index(pose[(2 * y + 1) // 3][(2 * x + 1) // 3], face)
             for x in range(60)] for y in range(60)]


def chunk(kind, payload):
    return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload))


def make_png(path, columns):
    # The nine original foreground colors and the original Custard background.
    colors = [0xfff4d3, 0x292923, 0xfffdf4, 0xc9c8b8, 0xffc94c, 0xd98a2d, 0xf59a36, 0xc56828, 0xffeb92, 0x70acb9]
    gap = 8
    size = 60
    width = len(columns) * (size + gap) + gap
    height = len(columns[0]) * (size + gap) + gap
    canvas = [bytearray(width) for _ in range(height)]
    for column, frames in enumerate(columns):
        x = gap + column * (size + gap)
        for row, frame in enumerate(frames):
            y = gap + row * (size + gap)
            for i, pixels in enumerate(frame):
                canvas[y + i][x:x + size] = bytes(pixels)
    rows = b"".join(b"\0" + row for row in canvas)
    header = struct.pack(">IIBBBBB", width, height, 8, 3, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                     chunk(b"PLTE", b"".join(c.to_bytes(3, "big") for c in colors)) +
                     chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("reference", type=Path, help="Packaged 1.2.6 firmware source ZIP")
    parser.add_argument("--preview", type=Path)
    args = parser.parse_args()
    source = Path(__file__).resolve().parents[1] / "src"
    artist = (source / "DuckDashboard.cpp").read_text(encoding="utf-8")
    art = (source / "DuckSprite.inc").read_bytes()
    with ZipFile(args.reference) as release:
        original = extract(release, "DuckDashboard.cpp").decode("utf-8").replace("\r\n", "\n")
        previousMain = extract(release, "main.cpp").decode("utf-8").replace("\r\n", "\n")
        assert art == extract(release, "DuckSprite.inc"), "The underlying sprite asset changed"
        for name in ("RadioPolicy.cpp", "PassiveWifi.cpp", "BleSurvey.cpp", "LiveLearning.cpp",
                     "LearningEngine.cpp", "RewardContract.h", "PerformanceEvaluator.cpp",
                     "AutonomousController.cpp", "EnvironmentContext.cpp", "RouteTrack.cpp", "Movement.cpp", "BrainCodec.cpp"):
            assert (source / name).read_bytes() == extract(release, name), name
        assert function(previousMain, "readKeys") == function((source / "main.cpp").read_text(encoding="utf-8"), "readKeys")
    for renderer in ("duckRowY", "drawDuck", "drawDrivingDuck", "drawSleepingDuck", "setDashboardTheme"):
        assert function(original, renderer) == function(artist, renderer), renderer
    for declaration in ("constexpr int width", "constexpr int poseCount", "constexpr int idlePoses",
                        "constexpr char sleepingFace", "uint32_t palette[]", "constexpr ThemeColors themes[]",
                        "constexpr ThemeColors chargingColors"):
        old = original[original.index(declaration):].split(";", 1)[0]
        new = artist[artist.index(declaration):].split(";", 1)[0]
        assert old == new, declaration
    assert "(animationNow / 350) % 4" in artist and "(animationNow / 80) % walkPoses" in artist
    assert "drawDuck(out, 28, 29, pose, face)" in artist
    assert "!personality || (state.cosmeticOptions & waddleLife::motionBit) ? state.now : 0" in artist

    rows = art.decode("ascii").splitlines()
    frames = [row for row in rows if len(row) == 40]
    faces = [row for row in rows if len(row) == 52]
    assert len(faces) == 5 and len(frames) == 440
    poses = [frames[i:i + 40] for i in range(0, 440, 40)]
    rules = function((source / "WaddleMood.cpp").read_text(encoding="utf-8"), "applyEyeOverlay")
    expressions = ["Original", "Bright", "Relaxed", "Closed", "Concerned"]
    eye_symbols = "bcdeghi"
    swatches = {}
    for eyes in expressions:
        body = rules.split("case Eyes::" + eyes + ":", 1)[1].split("break;", 1)[0]
        pairs = re.findall(r"face\['([a-z])'\s*-\s*'a'\]\s*=\s*'([12])'", body)
        assert set(symbol for symbol, shade in pairs).issubset(eye_symbols)
        swatches[eyes] = pairs

    def update(face, eyes):
        changed = list(face)
        for symbol, shade in swatches[eyes]:
            changed[ord(symbol) - ord("a")] = shade
        return "".join(changed)

    max_changes = 0
    for pose in poses:
        eye_rows = sorted({y for y, row in enumerate(pose) if any(symbol in row for symbol in eye_symbols)})
        assert eye_rows[-1] - eye_rows[0] <= 4
        for face in faces:
            for eyes in expressions:
                new = update(face, eyes)
                changed = 0
                for row in pose:
                    for symbol in row:
                        a, b = palette_index(symbol, face), palette_index(symbol, new)
                        if a != b:
                            assert symbol in eye_symbols and a != 0 and b != 0, "A change escaped the opaque eye mask"
                            changed += 1
                if eyes == "Original":
                    assert not changed
                max_changes = max(max_changes, changed)
    if args.preview:
        # The two neutral columns are the legacy export and the current neutral path.
        columns = [[raster(pose, faces[2]) for pose in poses]]
        columns.extend([[raster(pose, update(faces[2], eyes)) for pose in poses] for eyes in expressions])
        make_png(args.preview, columns)
    print(f"Verified {len(poses)} poses, {len(faces)} food faces and {len(expressions)} eye layers.")
    print(f"Base SHA-256 {hashlib.sha256(art).hexdigest()}, at most {max_changes} changed source pixels per pose.")


if __name__ == "__main__":
    main()
