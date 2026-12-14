"""Pack the Little Hippo PNG frames into a Win32 resource script."""

import argparse
from pathlib import Path
from shutil import copyfile

from PIL import Image


CELL_WIDTH = 192
CELL_HEIGHT = 208
SOURCE = Path(__file__).resolve().parent
WORKSPACE = SOURCE.parent
ATLAS = WORKSPACE / "assets/spritesheet.png"
ATLAS_COUNTS = (6, 8, 8, 4, 5, 8, 6, 6, 6, 8, 8)
STRIPS = (
    (WORKSPACE / "LittleHippoDesktop/art/belly-rub.png", 6),
    (SOURCE / "art/stretch.png", 6),
    (SOURCE / "art/sleep.png", 6),
    (SOURCE / "art/typing.png", 8),
)


def read_image(path: Path, columns: int, rows: int) -> Image.Image:
    expected = (columns * CELL_WIDTH, rows * CELL_HEIGHT)
    with Image.open(path) as image:
        if image.format != "PNG" or image.size != expected:
            raise ValueError(f"{path}: expected PNG {expected[0]}x{expected[1]}, got {image.format} {image.size}")
        return image.convert("RGBA")


def read_frames(path: Path, columns: int, row_counts: tuple[int, ...], first_row: int = 0) -> dict[int, Image.Image]:
    art = read_image(path, columns, len(row_counts))
    frames = {}
    for row, count in enumerate(row_counts):
        for column in range(columns):
            x, y = column * CELL_WIDTH, row * CELL_HEIGHT
            cell = art.crop((x, y, x + CELL_WIDTH, y + CELL_HEIGHT))
            alpha = cell.getchannel("A")
            if column >= count:
                if alpha.getbbox():
                    raise ValueError(f"{path}: unused cell {row},{column} must be transparent")
                continue
            if not alpha.getbbox() or alpha.getextrema()[0] != 0:
                raise ValueError(f"{path}: cell {row},{column} needs visible artwork and transparent padding")
            frames[100 + (first_row + row) * 8 + column] = cell
    return frames


def collect_frames() -> dict[int, Image.Image]:
    frames = read_frames(ATLAS, 8, ATLAS_COUNTS)
    for row, (strip, count) in enumerate(STRIPS, start=len(ATLAS_COUNTS)):
        frames.update(read_frames(strip, count, (count,), first_row=row))
    return frames


def write_icon(idle: Image.Image, path: Path) -> None:
    pet = idle.crop(idle.getchannel("A").getbbox())
    size = 224
    scale = size / max(pet.size)
    pet = pet.resize((round(pet.width * scale), round(pet.height * scale)), Image.Resampling.LANCZOS)
    icon = Image.new("RGBA", (256, 256))
    icon.alpha_composite(pet, ((icon.width - pet.width) // 2, (icon.height - pet.height) // 2))
    icon.save(path, sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    try:
        frames = collect_frames()
    except (OSError, ValueError) as error:
        parser.exit(1, f"Cannot pack Little Hippo artwork: {error}\n")

    output = args.output.resolve()
    frame_dir = output / "frames"
    frame_dir.mkdir(parents=True, exist_ok=True)
    write_icon(frames[100], output / "LittleHippoV2.ico")
    copyfile(SOURCE / "app.manifest", output / "LittleHippoV2.manifest")
    copyfile(SOURCE / "settings_dialog.rc", output / "settings_dialog.rc")
    copyfile(SOURCE / "settings_dialog.h", output / "settings_dialog.h")

    script = ['#include "settings_dialog.rc"', '1 ICON "LittleHippoV2.ico"', '1 24 "LittleHippoV2.manifest"']
    for resource_id, cell in frames.items():
        cell.save(frame_dir / f"{resource_id}.png")
        script.append(f'{resource_id} RCDATA "frames/{resource_id}.png"')
    (output / "pet.rc").write_text("\n".join(script) + "\n", encoding="ascii")
    print(f"Packed {len(frames)} transparent PNG frames, the icon, the manifest, and the settings dialog.")


if __name__ == "__main__":
    main()
