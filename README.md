# Little Hippo

Little Hippo is a native desktop pet for Windows and Apple silicon Macs. Both versions use the same artwork and gestures.

## Settings

Open **Settings…** from the Little Hippo icon in the Windows system tray or the Mac menu bar. Shift-right-click the pet to open its menu directly.

- Enter a custom percentage (for example, `137.5`) and choose **Apply** or press Enter. You can use up to two decimal places. The **−** and **+** buttons adjust the size by one percentage point, and **Reset to 100%** restores the default. The displayed pet always fits the available screen area.
- Change **Keep on top**, **Mouse gestures**, **Pause idle motion**, or **Start at login**. Turning off mouse gestures disables belly rub and stretch gestures. You can still play those moves from the menu. Pausing idle motion leaves click actions and sleep animations available.
- Select **Hide Pet** to free up space. Use the tray or menu bar icon to show it again. The pet remembers where you dragged it, and **Reset Position** returns it to the default corner.

On Windows, an existing startup entry for an earlier portable copy transfers to the new copy when it opens successfully. On Mac, the login toggle uses the system login item service introduced in macOS 13. On macOS 11 and 12, add Little Hippo to Login Items from System Preferences.

## Controls

| Action | Input |
| --- | --- |
| Wave, then roll | Click |
| Jump | Double-click |
| Rub belly | Move the pointer back and forth across the belly |
| Stretch | Move the pointer up from the lower belly |
| Sleep with bubbles or wake | Right-click |
| Wave | Shift-click |
| Play all moves | Ctrl-click on Windows or Command-click on Mac |
| Move the pet | Hold and drag |
| Open the pet menu | Shift-right-click |

Use the **Moves** submenu to play individual actions or choose **Play All Moves** for the full sequence. Hiding the pet stops its animation and releases cached frames. Size, behavior settings, and desktop position are saved per device.

## Work Mode

Toggle **Work Mode** in the pet menu to keep Little Hippo typing in its round glasses. It pauses with a tuft of frazzled fur, then gets back to the keyboard. The pet also returns to its keyboard after a move, a drag, or waking from sleep. Work Mode lasts for the current session. Choose **Moves → Preview Typing** to play the animation once.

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
