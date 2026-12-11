# Zero IMX (CardputerZero app)

The device app of **Zero IMX**, a photo-sharing network made only for the **M5Stack CardputerZero**: every photo on it was taken with the device's own IMX219 camera.

This repository is the app that runs on the CardputerZero. The server and the website aren't part of it.

Install it from the CardputerZero app store, or build it yourself (below).

## Features

- **Camera:** fast viewfinder with a timer, then an editor (brightness, contrast, colour, warmth, ready-made looks).
- **Feed:** flip through photos, open details, like, comment, zoom.
- **People:** search, follow, a following-only feed.
- **Messages:** private messages with people who follow you; block and report built in.
- **Codes:** show or scan a QR code to add a friend, or to sign in on the website without typing a key.
- **Badges:** name colours, Kickstarter badges, and a daily drop of animated pixel badges.

## How it finds the server

The server address isn't built in. The app reads it from [zero-imx-address](https://github.com/zedward856-spec/zero-imx-address) (`server.txt`), so the server can move without an app update. A package can also carry a fixed address in `/etc/zero-imx-server.conf` (`IMX_SERVER=<url>` when building). Your sign-in key is kept only in `~/.config/zero-imx/auth` (mode 0600).

## Building

```sh
VERSION=0.13.2 ZIG=<zig 0.13> tools/build-deb.sh
```

A desktop build with SDL runs on a PC:

```sh
cmake --preset linux-x86-64 && cmake --build build/linux-x86-64
```

## Licences

- Zero IMX app: MIT ([LICENSE](LICENSE)). Based on the [CardputerZero Template](https://github.com/CardputerZero/Template) (MIT).
- QR code generator by Project Nayuki (MIT), miniaudio (public domain or MIT-0).
- Fonts in `assets/fonts/`: see [assets/fonts/LICENSE.txt](assets/fonts/LICENSE.txt).
