<p align="center" width="100%"><img src="docs/logo.png" height=128 alt="Nanosaur 2"></p>

# Nanosaur II: Hatchling

This is a port of Pangea Software’s 2004 game **Nanosaur II** to modern operating systems.

**Download current builds from this fork (macOS, Windows, Linux, Android, iOS, tvOS):** https://github.com/jm2/Nanosaur2/releases

Nanosaur II: Hatchling is a continuation of the original [Nanosaur](https://github.com/jorio/Nanosaur) storyline, only this time you get to fly a pterodactyl who’s loaded with hi-tech weaponry. In addition to the three level adventure mode where you blast enemy dinos and save eggs, there are also six two-player levels including racing, capture-the-flag, and battle.

This is a port of the original Mac version of the game to modern operating systems, made under permission from Pangea Software, Inc.

![Nanosaur 2 Screenshot](screenshot.webp)

## About this fork

This repository builds on [Iliyas Jorio’s modern source port](https://github.com/jorio/Nanosaur2). On top of the desktop versions, this fork maintains:

- **Android, iOS and tvOS builds**, from the same source and the same pinned SDL3 as the desktop versions.
- **Touch controls** for phones, tablets and desktop touchscreens. They appear when you touch the screen and step aside when you pick up a keyboard, mouse or gamepad. Tap through menus; fly with an on-screen stick plus Fire, Jetpack, Next Weapon and Drop buttons. Adjust them in **Settings > Controls > Touch Controls**.
- **A modern renderer:** the game's original fixed-function OpenGL drawing now runs on OpenGL 3.3 core, OpenGL ES 3.0, and ANGLE (Metal) on iOS.

The iOS and tvOS downloads are unsigned: re-sign them (e.g. with AltStore or Sideloadly) to install them on a device.

### System requirements

- **Windows / Linux:** a GPU and driver with OpenGL 3.3 core profile
- **macOS:** 10.13 or later
- **Android:** 7.0 or later, with OpenGL ES 3.0
- **iOS / tvOS:** 13.0 or later

## Documentation

- Original instruction manual:
    [English](docs/Instructions-EN.pdf) -
    [Dutch](docs/Instructions-NL.pdf) -
    [French](docs/Instructions-FR.pdf) -
    [German](docs/Instructions-DE.pdf) -
    [Italian](docs/Instructions-IT.pdf) -
    [Japanese](docs/Instructions-JA.pdf) -
    [Spanish](docs/Instructions-ES.pdf)    
- [BUILD](BUILD.md) - How to build the game from source
- [CHANGELOG](CHANGELOG.md) - Nanosaur 2 version history
- [LICENSE](LICENSE.md) (CC-BY-NC-SA 4.0)
- [THIRD-PARTY LICENSES](THIRD-PARTY-LICENSES.md) - Notices for bundled libraries and data
- [SECRETS](SECRETS.md) - Cheat codes, etc.

## Legal info

Nanosaur II: Hatchling © 2004-2008 Pangea Software, Inc. Nanosaur is a registered trademark of Pangea Software, Inc. This version was made and re-released here (https://github.com/jorio/Nanosaur2) under permission from Pangea Software, Inc.

This version is licensed under [CC-BY-NC SA 4.0](LICENSE.md).

## More Pangea stuff!

Check out my ports of other Pangea classics:
- [Billy Frontier](https://github.com/jorio/BillyFrontier)
- [Bugdom](https://github.com/jorio/Bugdom)
- [Cro-Mag Rally](https://github.com/jorio/CroMagRally)
- [Mighty Mike (Power Pete)](https://github.com/jorio/MightyMike)
- [Nanosaur 1](https://github.com/jorio/Nanosaur)
- [Nanosaur 2](https://github.com/jorio/Nanosaur2)
- [Otto Matic](https://github.com/jorio/OttoMatic)

All ports are free of charge! If you’d like to support the development of Pangea game ports, feel free to visit https://jorio.itch.io and name your own price for any of the games there. Much appreciated! 😊
