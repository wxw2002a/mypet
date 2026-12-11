# Little Hippo

Little Hippo is a native Windows and Apple silicon Mac desktop pet. It uses a shared animation atlas and gesture logic. Click to wave and roll, double-click to jump, stroke the belly sideways to rub it, or stroke upwards to stretch. Right-click to sleep or wake. Drag the pet to move it.

The Windows tray icon and the Mac menu bar icon give access to the controls, all moves, and an optional login startup setting. Shift-right-click the pet to open the same menu.

Choose **Pet Size…** in that menu to open the size controls. Use the **−** and **+** buttons to move through 75%, 100%, 125%, 150%, and 200%. The pet resizes immediately and remembers the chosen size on the current device.

## Build on Windows

Install the Visual Studio C++ x64 build tools and Python 3 with Pillow, then run these commands from the repository root.

```powershell
python -m pip install Pillow
& .\LittleHippoNative\build.ps1
```

The build writes `Pets/Little-Hippo/desktop-v2/LittleHippoV2.exe`. The previous WPF implementation is available under `LittleHippoDesktop`.

## Build on Mac

Use an Apple silicon Mac with the Apple Command Line Tools or Xcode, plus Python 3 with Pillow.

```sh
python3 -m venv .venv
. .venv/bin/activate
python -m pip install Pillow
sh LittleHippoMac/build-mac.sh
```

The build writes `Little Hippo.app` and an archive to `Pets/Little-Hippo/macos-apple-silicon`. The application targets macOS 11 or later and is signed locally by the build script.

The shared sprite sheet is in `assets/`. The build keeps generated executables and archives outside the tracked source.
