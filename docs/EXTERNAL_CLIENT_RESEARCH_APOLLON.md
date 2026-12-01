# External client research — Apollon

Date: 2026-11-25

## Repositories inspected

- `Miraniskoo/Apollon-Client-Minecraft-Bedrock-Edition`: a one-file README mirror; repository metadata reports no declared licence and no source tree.
- `TheChuan1503/apollon-client-for-minecraft-pe`: contains an Android application and native C++/JNI sources, including an ImGui Android/OpenGL UI, embedded image assets, configuration code, hook utilities, and version-specific offsets.
- `flarialmc/dll-oss`: a substantial public Bedrock client codebase under AGPL-3.0. Its README describes a contribution model where some important portions remain private and version signatures/offsets may deliberately lag current Minecraft releases. It is primarily a Windows Bedrock client, not a drop-in Android/LeviLauncher mod.
- `AtlasClientMC`: the official organisation is public, but its visible repositories are translations, a retired website, and a Dobby hook-library fork; no full Atlas client implementation was found in the public organisation repositories.

The Apollon source repository's README explicitly says the repository creator did not write the code and attributes the source to ZEFF. Its root has no LICENSE file, and GitHub reports no detected licence. Public visibility is not permission to copy, modify, redistribute, or bundle the code/assets.

## What is useful to study

Apollon's source demonstrates broad architectural patterns worth evaluating independently:

- A native in-game UI rendered through an Android/OpenGL backend.
- A central menu with categories, reusable controls, icons, and resolution scaling.
- JSON-backed user configuration.
- Native module state separated from UI rendering.
- Embedded image/font assets and lazy GPU texture creation.

Flarial is useful as a larger reference for feature organisation, documentation, and a public contribution workflow. Its AGPL-3.0 terms must be reviewed before any code reuse; its Windows-specific platform integration is not directly portable to Android. Atlas is useful as a product reference for a clearly QoL-focused feature set, but no reusable client source was located.

These are architectural observations only. Do not copy Apollon source files, compiled assets, icons, fonts, branding, or distinctive UI artwork into AetherPvP unless the original rights holder provides a compatible licence or explicit written permission. Do not copy Flarial code unless its AGPL obligations and compatibility with the combined distribution are deliberately accepted.

## Risks and incompatibilities

- Apollon's source repository has no declared project licence and disclaims authorship.
- Apollon contains hard-coded, build-specific ARM64/ARMv7 offsets and native hooks. These are not portable compatibility data for the current Minecraft build.
- Its Android application package and platform integration are not the LeviLauncher native-mod interface.
- Its source includes modules intended to automate combat, alter movement/reach, reveal hidden entities/blocks, or interfere with servers. Those are excluded from AetherPvP's legitimate public-server feature scope.
- A second independent ImGui/OpenGL overlay would risk duplicate contexts, input conflicts, texture lifetime issues, and rendering instability alongside LeviLauncher/BedrockTools.
- Flarial's AGPL-3.0 licence and Windows-first codebase create separate legal and technical integration costs.

## AetherPvP integration decision

Keep LeviLauncher as the launcher and its existing mod manager/preloader as the loading path. Keep BedrockTools as the native module/runtime base. Recreate any desired menu layout independently inside the existing UI integration rather than importing Apollon's UI implementation.

Prioritise independently implemented, read-only or practice-oriented features: equipment/effect HUD, CPS and keystroke display, inventory counters, coordinates, ping display, combo/hit statistics, and local practice tools. Each native feature must have explicit version/dependency checks and be verified in an offline test world before release.

## Licensing item still open

BedrockTools' README currently identifies GPL-3.0, while its checked-in LICENSE text is MIT. Resolve this inconsistency with the actual upstream rights holder before publishing a combined redistribution. Keep all third-party notices and dependency licences intact.

## Additional fork and archive audit

Date: 2026-12-01

The following user-accessible forks were checked at their current default branches, along with the uploaded `Apollon_Client_ImGui_v4.62_1.21.111.zip` archive.

| Source | Licence / status found | Useful material | Integration decision |
|---|---|---|---|
| Uploaded Apollon ImGui archive | No root licence found; README credits ZEFF and says 1.21.50 while the archive name says 1.21.111 | Android NDK/JNI, C++17, ImGui/OpenGL ES layout, category/module organisation | Study concepts only. Its offsets and hooks are version-specific and cannot be trusted on the current Bedrock build. No source/assets copied. |
| `Xelo-Client` | GPL-3.0 | Android app with native overlay code and modules for FPS, zoom, motion blur, nametag, CPS and hotbar overlays | Useful Android-native feature reference. Its overlay/launcher architecture is not a drop-in BedrockTools module. Any direct code reuse would require GPL-3.0 compliance and notices. |
| `selaura` | GPL-3.0 | Small C++ runtime/framework, event system, hooks, Minecraft renderer API wrappers | Useful API/runtime reference, but the inspected tree is small and mainly exposes Windows platform code; not a ready Android module collection. |
| `CaramelClient` | Apache-2.0 | Pure trajectory and hit-timing solvers, camera projection helpers, readiness/self-test and overlay lifecycle patterns | Best source for isolated, testable algorithm/design ideas. Its Java overlay/launcher modules are not directly loadable by BedrockTools; preserve Apache notices for any copied code. |
| `WClient` | GPL-3.0; README describes the repository as a legacy archive | Kotlin modules for crosshair, target HUD, minimap, network info, coordinates, speed, keystrokes and world state | Good feature inventory; Kotlin implementation does not plug into the C++ native module runtime. Avoid its automated combat/movement modules. |
| `LuminaClient` | GPL-3.0 | Large protocol/network stack, relay code, Android ImGui/native hook components | More useful for understanding proxy/network architecture than for adding in-process HUD modules. Not a safe drop-in. |
| `Baritone-bedrock` | Includes `LICENSE-Baritone` and third-party notices | C++ pathfinding/navigation project | Separate scope from a PvP HUD client; do not fold it into public-server features. |
| `minecraft-bedrock-hacked-client` | No root licence file found in the inspected tree | Windows PowerShell training/dashboard concept with session stats and profiles | Not Android native client code; concepts only unless a licence is clarified. |

### Cross-check applied to Projectile Trajectory Preview

CaramelClient's Apache-2.0 `TrajectorySolver` provided a useful independent reference for per-projectile physics and bounded trajectory sampling. BedrockTools' existing native preview was adjusted to distinguish the steeper snowball/egg arc from the pearl arc, apply gravity before drag in each tick, and stop tracing after a 96-block flight distance. The Aether Gold description now explicitly says that the preview assumes full bow/crossbow charge and does not model entity collisions or exact charge state.

This is still an estimate, not a game-verified trajectory model. The current native interface does not expose the live bow draw value, and the current collision pass samples solid-block occupancy rather than exact projectile/entity collision shapes. Runtime testing on the target Minecraft build remains required.

### Candidate strategy

1. Keep BedrockTools as the native runtime/module base and leave the existing LeviLauncher host alone.
2. Prefer isolated algorithms from clearly licensed sources, ported into BedrockTools' existing C++ event/render/config APIs with required notices.
3. Treat GPL-3.0 sources as references unless the project intentionally adopts compatible GPL distribution terms.
4. Do not copy Apollon code, assets, icons, fonts, branding or distinctive UI artwork without permission from the original rights holder.
5. Prioritise read-only HUDs, local practice/trajectory feedback, performance diagnostics and configuration reliability. Do not import automated attacks or server-evasion features.
