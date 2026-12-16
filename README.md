# WayClicker

A simple autoclicker with global hotkeys for Wayland, written with Qt 6.

## Installation

### Requirements

- A compositor that supports `xx-hotkey-v1`
  ([see compositor support](https://wayland.app/protocols/xx-hotkey-v1#compositor-support)).
  Without it the app still runs, but the global hotkey is unavailable
  (the Start/Stop buttons still work).
- Write access to `/dev/uinput`. Usually this means being in the `input` group
  (you may need a udev rule, and the `uinput` kernel module loaded).
- Qt 6 and the Qt 6 Wayland plugin (`qt6-wayland`)

### Download and install

1. Download the latest build from [GitHub Releases](https://github.com/MarceliGG/WayClicker/releases).
2. Put `WayClicker` somewhere in your `$PATH`.
3. (Optional, recommended) Put `WayClicker.desktop` in
   `~/.local/share/applications` or `/usr/share/applications`.

## Building from source

### Dependencies

- CMake 3.16 or newer
- C and C++20 compilers
- Qt 6.3 or newer (Widgets)
- `pkg-config`
- `wayland-scanner`
- Development headers for `wayland-client` and `xkbcommon`
- Linux kernel headers (`linux/uinput.h`)

### Build
```sh
cmake -B build
cmake --build build
```

The binary is `build/WayClicker`.

