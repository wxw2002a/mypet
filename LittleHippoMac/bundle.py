"""Sign and archive the Apple silicon Little Hippo app bundle."""

import argparse
from pathlib import Path
import plistlib
from stat import S_IFDIR, S_IFREG
from struct import unpack_from
import subprocess
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo


MACHO64 = 0xFEEDFACF
MH_EXECUTE = 0x2
LC_CODE_SIGNATURE = 0x1D
LC_BUILD_VERSION = 0x32
LC_MAIN = 0x80000028
SIGNED_BLOB = 0xFADE0CC0
CPU_ARM64 = 0x0100000C


def verify_executable(data: bytes, require_signature: bool) -> None:
    if len(data) < 32:
        raise ValueError("Mach-O slice header is truncated")
    magic, cpu, _, kind, ncmds, command_bytes = unpack_from("<IiiIII", data)
    if magic != MACHO64 or cpu != CPU_ARM64 or kind != MH_EXECUTE:
        raise ValueError("Expected a thin Apple silicon Mach-O executable")

    offset = 32
    end = offset + command_bytes
    if end > len(data):
        raise ValueError("Mach-O load commands are truncated")
    signed = False
    target = False
    entry_point = False
    for _ in range(ncmds):
        if offset + 8 > end:
            raise ValueError("Mach-O load command header is truncated")
        command, size = unpack_from("<II", data, offset)
        if size < 8 or offset + size > end:
            raise ValueError("Mach-O load command has an invalid size")
        if command == LC_CODE_SIGNATURE and size >= 16:
            start, length = unpack_from("<II", data, offset + 8)
            signed = end <= start and length >= 12 and start + length <= len(data) and (
                unpack_from(">I", data, start)[0] == SIGNED_BLOB
            )
        elif command == LC_BUILD_VERSION and size >= 24:
            platform, minimum = unpack_from("<II", data, offset + 8)
            target = platform == 1 and minimum == 0x000B0000
        elif command == LC_MAIN and size >= 24:
            entry_point = end <= unpack_from("<Q", data, offset + 8)[0] < len(data)
        offset += size
    if not target or not entry_point:
        raise ValueError("The Apple silicon executable needs a valid macOS 11 target and entry point")
    if require_signature and not signed:
        raise ValueError("The Apple silicon executable is missing a valid code-signature blob")


def archive_app(app: Path, executable: Path, output: Path) -> None:
    with ZipFile(output, "w", compression=ZIP_DEFLATED) as archive:
        for file in [app, *sorted(app.rglob("*"))]:
            name = file.relative_to(app.parent).as_posix()
            directory = file.is_dir()
            entry = ZipInfo(name + "/" if directory else name)
            entry.create_system = 3
            mode = S_IFDIR | 0o755 if directory else S_IFREG | (0o755 if file == executable else 0o644)
            entry.external_attr = mode << 16 | (0x10 if directory else 0)
            archive.writestr(entry, b"" if directory else file.read_bytes(), compress_type=ZIP_DEFLATED)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--arm64", type=Path, required=True)
    parser.add_argument("--app", type=Path, required=True)
    parser.add_argument("--zip", type=Path, required=True)
    parser.add_argument("--signer", type=Path, required=True, help="rcodesign.exe for ad-hoc bundle signing.")
    args = parser.parse_args()
    try:
        contents = args.app / "Contents"
        with (contents / "Info.plist").open("rb") as manifest:
            executable_name = plistlib.load(manifest)["CFBundleExecutable"]
        if not executable_name or Path(executable_name).name != executable_name:
            raise ValueError("CFBundleExecutable must be a single filename")
        executable = contents / "MacOS" / executable_name
        executable.parent.mkdir(parents=True, exist_ok=True)
        data = args.arm64.read_bytes()
        verify_executable(data, require_signature=False)
        executable.write_bytes(data)
        subprocess.run([args.signer, "sign", args.app], check=True)
        verify_executable(executable.read_bytes(), require_signature=True)
        if not (contents / "_CodeSignature" / "CodeResources").is_file():
            raise ValueError("The signed app is missing its resource seal")
        archive_app(args.app, executable, args.zip)
    except (ValueError, OSError, KeyError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Cannot package Little Hippo for macOS: {error}\n")
    print(f"Packed Apple silicon into {args.zip}.")


if __name__ == "__main__":
    main()
