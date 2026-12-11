"""Pack the shared Little Hippo artwork into a macOS app's Resources folder."""

import argparse
from io import BytesIO
from pathlib import Path
from runpy import run_path
from struct import pack

from PIL import Image


WINDOWS_PACKER = Path(__file__).resolve().parents[1] / "LittleHippoNative" / "pack_art.py"

# PNG-backed ICNS records for the macOS iconset's standard and Retina sizes.
ICON_RECORDS = (
    (b"icp4", 16), (b"ic11", 32),
    (b"icp5", 32), (b"ic12", 64),
    (b"ic07", 128), (b"ic13", 256),
    (b"ic08", 256), (b"ic14", 512),
    (b"ic09", 512), (b"ic10", 1024),
)


def collect_frames() -> dict[int, Image.Image]:
    shared = run_path(str(WINDOWS_PACKER))
    read_frames = shared["read_frames"]
    row_counts = shared["ATLAS_COUNTS"]
    frames = read_frames(shared["ATLAS"], 8, row_counts)
    for row, strip in enumerate(shared["STRIPS"], start=len(row_counts)):
        frames.update(read_frames(strip, 6, (6,), first_row=row))
    return frames


def icon_png(pet: Image.Image, size: int) -> bytes:
    scale = (size * 7 / 8) / max(pet.size)
    resized = pet.resize((round(pet.width * scale), round(pet.height * scale)), Image.Resampling.LANCZOS)
    canvas = Image.new("RGBA", (size, size))
    canvas.alpha_composite(resized, ((size - resized.width) // 2, (size - resized.height) // 2))
    stream = BytesIO()
    canvas.save(stream, format="PNG", optimize=True)
    return stream.getvalue()


def write_icon(idle: Image.Image, path: Path) -> None:
    pet = idle.crop(idle.getchannel("A").getbbox())
    images = {size: icon_png(pet, size) for size in sorted({size for _, size in ICON_RECORDS})}
    headers = [pack(">4sI", tag, 8 + len(images[size])) for tag, size in ICON_RECORDS]
    table = b"".join(headers)
    records = b"".join(header + images[size] for header, (_, size) in zip(headers, ICON_RECORDS))
    contents = pack(">4sI", b"TOC ", 8 + len(table)) + table + records
    path.write_bytes(pack(">4sI", b"icns", 8 + len(contents)) + contents)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True, help="Path to the app's Contents/Resources folder.")
    args = parser.parse_args()

    try:
        frames = collect_frames()
        output = args.output.resolve()
        frame_dir = output / "frames"
        frame_dir.mkdir(parents=True, exist_ok=True)
        for resource_id, cell in frames.items():
            cell.save(frame_dir / f"{resource_id}.png")
        write_icon(frames[100], output / "LittleHippo.icns")
        idle = frames[100].crop(frames[100].getchannel("A").getbbox())
        (output / "MenuIcon.png").write_bytes(icon_png(idle, 36))
    except (OSError, ValueError) as error:
        parser.exit(1, f"Cannot pack Little Hippo artwork: {error}\n")

    print(f"Packed {len(frames)} transparent PNG frames and LittleHippo.icns.")


if __name__ == "__main__":
    main()
