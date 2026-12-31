# HeicView

A Lister plugin (WLX) for [Total Commander](https://www.ghisler.com/) that shows HEIC/HEIF photos, such as those from an iPhone, when you press **F3** or **Ctrl+Q**.

It is a single small file. It decodes photos with the codec already installed in Windows, so you don't need IrfanView or any other viewer.

## Requirements

- Total Commander 7.5 or newer, 64-bit or 32-bit
- A HEIC codec in Windows. If the Windows Photos app opens your HEIC files, you most likely have it. Otherwise install one of these:
  - **HEIF Image Extensions** and **HEVC Video Extensions** from the Microsoft Store
  - [wic_heic](https://github.com/prsyahmi/wic_heic), a free codec by another author (not tested with HeicView)

## Installation

1. Download `HeicView.zip` from [Releases](https://github.com/czbird77/HeicView/releases).
2. Find the zip in Total Commander, press **Enter** on it and confirm the installation.
3. Restart Total Commander.

The plugin is not code-signed, so Windows may show a warning.

If HEIC files still open in something else, open Lister's configuration and remove `*.heic` from the additional IrfanView/XnView types and from the view methods set by file type.

## Controls

| Key / mouse | Action |
|---|---|
| Space, Right, Page Down | Next photo in the folder |
| Backspace, Left, Page Up | Previous photo in the folder |
| N / P | Next / previous photo; if you selected several files before F3, moves through those only |
| Mouse wheel | Zoom |
| Drag | Move the zoomed photo |
| Double-click | Switch between 100 % and fit to window |

Browsing goes through HEIC, HEIF, HIF, JPG and PNG files, sorted by name, and wraps around at the end.

The status bar shows the position in the folder, dimensions, format, file size, zoom, date taken, camera model and loading time. Its language is Czech if Total Commander runs in Czech, otherwise English.

## Good to know

- Photos load in the background. If Windows has a cached thumbnail, you see that first and the sharp picture replaces it.
- Decoding a 12 MP HEIC can take around a second. HEVC is much slower to decode than JPEG.
- Colours are converted from the photo's profile (iPhones use Display P3) to sRGB. HDR gain maps are ignored.
- Browsing always sorts by name, even if the Total Commander panel is sorted differently.
- After you move to another photo, commands in Lister's own menu may still apply to the file you opened first.
- If you start on a JPG, another plugin (for example Imagine) may be in charge, and it may skip HEIC files.

## Tested with

64-bit Total Commander 11.01 on Windows with iPhone photos. The 32-bit plugin has only been tested under Wine, with JPEG data.

## Building

Run `./build.sh` on Linux or WSL with MinGW-w64. The result is `build/HeicView.zip`.

## License

[MIT](LICENSE). The code was written with the help of Claude (Anthropic).
