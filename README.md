# BedrockTools

## Introduction

BedrockTools is an open-source native mod for Minecraft Bedrock on Android, made for [LeviLauncher](https://github.com/LiteLDev/LeviLaunchroid). It provides PvP-focused HUD, combat information, visual, player, camera, performance and utility modules, plus a small C++ SDK and event system for native mod development.

The source is public so people can study how a real LeviLauncher mod is structured, learn from it, and use the SDK as a starting point for their own mods.

## Features

- Native C++20 mod built for LeviLauncher and Preloader
- **68 registered modules**, including the Aether Gold feature hub
- Public headers for Minecraft wrappers, offsets, signatures and utilities
- Typed event system with runtime subscriptions for other native mods
- LeviLauncher mod-menu integration and persistent configuration
- Android ARM64 .levipack packaging

## Modules

The list below reflects the modules currently registered in src/modules/ModuleRegistry.cpp. A registered module is not automatically certified for every Minecraft version; version-sensitive features still require runtime testing. Combat automation and local hit feedback are experimental and are not proof of server-side hit confirmation.

**Visual and camera:** Block ESP, Chunk Border, Cinematic Camera, Colored Lights, Connected Glass, Fog Color, FPS Unlocker, Freecam, Fullbright, Glint Color, Hitbox, Light Overlay, Map Preview, Motion Blur, NoFog, Performance Profile, Projectile Trajectory Preview, Shulker Preview, Swing Modifier, Third Person Nametag, TNT Timer, View Model, Zoom.

**HUD and information:** ArmorHUD, Arrow Counter, Break Indicator, Chat Heads, Client Hit Registration, Combo Display, Compass, Debug Menu, FPS Display, Hit Timing, Inventory Supply, Keystrokes, Ping Counter, Player Coords, PotionHUD, Pot Counter, Reach Counter, Session Timer, Target Info, Speed Display, Tablist, Totem Counter, World Time.

**Player and interaction:** Aim Assist, Melee Aimbot, AutoClicker, AutoGG, AutoSprint, Bow Aimbot, KillAura, Nick, Projectile Aimbot, Quick Loot, Skin Stealer, Time Changer, TriggerBot, Weather Changer.

**Miscellaneous:** Chat Timestamps, CPS Limiter, Force Global RP, Hive Utils, No Disconnect, No Touch Border.

**Feature hub:** Gold Aether PvP — an in-launcher feature hub that groups selected registered modules into combat, PvP HUD, utility, camera, visual and performance categories.

## System Requirements

- Android 9 or newer
- 64-bit ARM device (arm64-v8a)
- [LeviLauncher](https://github.com/LiteLDev/LeviLaunchroid)
- A Minecraft Bedrock version supported by the BedrockTools release you are using

## Installation

1. Install LeviLauncher.
2. Download the latest BedrockTools.levipack release.
3. Import the package from LeviLauncher's mod manager and enable it.
4. Launch Minecraft through LeviLauncher.

## Development Setup

Requirements:

- Android NDK r28c
- xmake
- Python 3

Build for Android ARM64:

```sh
xmake f -y -p android -a arm64-v8a -m release --ndk=/path/to/android-ndk-r28c
xmake -y
```

The release build produces libBedrockTools.so and BedrockTools.levipack in the xmake target directory.

Public SDK headers are under include/bedrocktools. Shared runtime code lives under src/core, while features are kept under src/modules by category. Minecraft signatures and offsets are version-specific, so those are the main pieces that normally need updating for a new game build.

Example event subscription from another native mod:

```cpp
#include <bedrocktools/BedrockTools.hpp>

bedrocktools::events::RuntimeListener<bedrocktools::events::LocalPlayerTickEvent> listener(
    [](auto& event) {
        if (!event.player) return;
        auto position = event.player->position();
    }
);
```

## Contributing

Pull requests are highly appreciated. Keep changes focused, preserve the existing project structure, and test changes against the intended Minecraft version before submitting them.

## Usage Guidelines

Do not use LeviLauncher or BedrockTools to violate Mojang or Microsoft's user agreements.

**Disclaimer:** The authors and contributors of BedrockTools and LeviLauncher are not responsible for bans, damages, or issues arising from the use of this software. Use it at your own risk and in accordance with Minecraft's terms of service.

## Credits & Acknowledgements

BedrockTools is made by [RadiantByte](https://github.com/RadiantByte).

Special thanks to [dreamguxiang](https://github.com/dreamguxiang) for helping make the project possible.

The motion blur uses native Android GLES integration inspired by the camera-reprojection shader in [Natural Motion Blur](https://github.com/ItsPasi/natural-motionblur-fabric/tree/1.20.6). It is a rewritten implementation.

Thanks to [Kashifro](https://github.com/Kashifro) for the Shulker Preview and Tablist modules.

Built for [LeviLauncher](https://github.com/LiteLDev/LeviLaunchroid).

## Contact

Discord: [discord.gg/rMgdpTFFVg](https://discord.gg/rMgdpTFFVg)

**Report Issues:** Open an issue in this GitHub repository.

## License

BedrockTools is licensed under the [GNU General Public License v3.0](LICENSE).
