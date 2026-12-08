# Cinnabar 0.2.1 — rendering architecture research

Date: 2026-12-08  
Source: user-provided `cinnabar-0.2.1.zip`  
Archive SHA-256: `82cee05d77981a5629132f04a01ecbaa97aec58abfe7a7447bbfeb991d5dd2ef`  
Archive root revision marker: `f87ee9da9cab0943c68cba787a505ec86b9e397e`

This is a source-level architecture study. It is not evidence that Cinnabar code can be loaded into BedrockTools, and no Cinnabar source code has been copied into this repository.

## 1. Graphics API choices — important platform distinction

Cinnabar's backend registry is in `crates/launcher/src/graphics_backend.rs`.

- The internal enum knows Vulkan, DX12, GL and Metal.
- `Backend::AVAILABLE` deliberately exposes only Vulkan, DX12 and Metal.
- The platform policy offers Windows: DX12 then Vulkan; Linux and Android: Vulkan; macOS and iOS: Metal.
- The settings UI derives its choices from the shared registry and filters them for the current platform.
- The source tests explicitly assert that GL is not in the selectable registry and that Android's platform backend list contains Vulkan only.

Therefore the selectable Android options are **Auto and Vulkan**, not Vulkan + DX12 + Metal. DX12 is Windows-only; Metal is Apple-platform-only. GLES is recognized internally and the Android build enables wgpu's `gles` feature, but GL is deliberately omitted from the selectable/automatic backend policy in this version. The code also migrates a legacy saved GL choice back to Auto.

Relevant source:
- `crates/launcher/src/graphics_backend.rs`
- `crates/launcher/src/graphics_backend/tests.rs`
- `crates/launcher/src/menu/settings_options/graphics_api.rs`
- `app/Cargo.toml`

## 2. How renderer startup actually works

The renderer startup implementation is split into:
- `app/src/app/render_setup/device.rs`
- `app/src/app/render_setup/selection.rs`
- `app/src/app/render_setup/guarded.rs`

The implementation does substantially more than select a string from a menu:

1. Creates a wgpu instance restricted to one backend per probe.
2. Enumerates adapters and records real adapter identity and driver information.
3. Filters candidates by requested adapter name, software-adapter preference, platform/driver blocklist and renderer capability requirements.
4. Checks downlevel flags and limits before opening a device. Required capabilities include vertex/fragment storage, base vertex, texture view formats, non-power-of-two mipmapped textures and multisampled shading; storage-buffer capacity is also checked.
5. Ranks eligible hardware according to power preference and platform backend order. Discrete/integrated/virtual/unknown/CPU adapters have explicit ranking.
6. Tries each candidate and continues after a device-creation failure.
7. Uses a startup sentinel around enumeration, device creation and first presentation. Failed starts can be excluded on the next launch rather than causing an endless crash loop.
8. If a saved graphics choice fails, Auto is attempted without that backend when another automatic backend exists. The user receives a reasoned fallback notice.

This is a useful reliability design: a graphics choice is not considered successful merely because instance creation worked; the startup guard also tracks first presentation.

## 3. Driver blocklist and diagnostics

`crates/launcher/src/graphics_backend/blocklist.rs` uses structured rules keyed by platform, vendor, optional device ID, integrated/discrete status, driver substring and numeric driver-version bounds.

Unknown driver versions do not accidentally match bounded rules. Adapter identity is captured from the actual wgpu adapter, rather than guessing hardware from a marketing name. Startup logs include the requested API, chosen API, adapter and failure reason.

Transferable principle for Aether: if we add optional graphics effects or native rendering hooks, log the exact capability/context failure and disable only the failing feature. Do not use broad GPU-name guesses or silently continue after partial initialization.

## 4. Presentation and frame pacing

Cinnabar separates presentation intent, present-mode policy, display timing and frame-rate limits. The window's desired maximum frame latency is selected at startup. It tracks display refresh, focus/occlusion and the effective presentation mode, and has tests for transitions and stale display data.

Platform-specific detail matters:
- The general display query reads the monitor refresh rate.
- The macOS path has a native display timing query.
- The native display-link implementation is compiled for macOS/iOS, not Android.
- Android's display timing in this source reports the monitor refresh rate when available; VRR remains unknown rather than being inferred from refresh rate alone.

Do not copy Cinnabar's frame-pacing logic into a BedrockTools frame callback. Cinnabar owns its application loop, window, renderer and presentation queue. BedrockTools is an injected native mod running inside the existing Minecraft/LeviLauncher process and does not own those scheduling boundaries.

## 5. Comparison with the current Aether/BedrockTools rendering surface

The reviewed Aether branch is `aetherpvp/planned-hacks-batch-2`.

Current project facts:
- `xmake.lua` links Android EGL and GLESv2/GLESv3.
- Motion Blur uses GLES 3 shaders and hooks existing render/clear paths. Its `GlState` guard snapshots and restores framebuffer, program, VAO, active texture, renderbuffer, unpack buffer, viewport, color mask, capability flags, textures and samplers.
- Colored Lights is installed through its own feature implementation and receives client-instance updates.
- The FPS Unlocker is intentionally disabled. Its constructor explains that the previous EGL swap-interval override and callback sleep caused unstable Android frame pacing. `onFrame()` is currently a no-op and the UI explicitly says no FPS cap is applied.
- Low Graphics Profile currently snapshots four modules (Motion Blur, Colored Lights, Light Overlay and Map Preview), disables those that were enabled, then restores the recorded states when disabled.

The key architectural difference is ownership. Cinnabar creates the graphics device and swapchain. BedrockTools observes and extends an already-running renderer. A mod cannot safely replace Minecraft's Vulkan/GLES device, change the engine's wgpu backend, or independently own presentation just because Cinnabar can do those things.

### What is realistically transferable

| Cinnabar idea | Aether relevance | Decision |
| --- | --- | --- |
| Capability checks before enabling a renderer feature | High | Add per-feature GL/EGL capability checks and fail closed when prerequisites are absent. |
| Detailed adapter/driver diagnostics | Medium | Record GL vendor, renderer, version and extension strings when the GL context is current; avoid hard-coded device-name assumptions. |
| RAII-style graphics-state restoration | High | Continue the Motion Blur state-guard approach; audit every touched GL binding/state and restore it on all exits. |
| First-frame / context-loss recovery | High | Track EGL context/surface changes and recreate feature-owned GL resources only on a valid current context. |
| Whole-renderer backend selector | None for this mod architecture | Do not add Vulkan/DX12/Metal choices to BedrockTools. |
| Own frame pacing and swapchain policy | Low / unsafe in current plugin boundary | Keep FPS Unlocker disabled until a documented host-owned pacing API exists. |
| Performance profile | High | Preserve reversible snapshots, but audit interactions when users toggle affected modules while the profile is active. |

## 6. Follow-up audit items for Aether

1. **EGL context lifecycle:** inspect the hook installation/removal path and confirm feature-owned GL objects are recreated after context loss or surface replacement. A raw GL object name is not valid across context recreation.
2. **Motion Blur state completeness:** compare every GL state changed by the effect against the `GlState` snapshot/restore list. Verify early-return and shader-failure paths still restore state.
3. **Hook thread/context assumptions:** establish which thread invokes render hooks and whether the expected EGL context is current before any GL call. Do not assume `onFrame()` and render hooks share a thread.
4. **Performance Profile conflict behavior — confirmed by static inspection:** `onEnable()` records each module's `masterEnabled` value and turns previously enabled modules off. `onDisable()` unconditionally writes the saved value back. There is no profile-owned override layer or change tracking in this implementation. Consequently, a module toggle made while the profile is active can be overwritten when the profile is disabled. This is a real state-ownership limitation in the code, although its user-visible reach depends on whether the launcher menu permits toggling those modules during the profile. A robust fix needs a defined policy: lock those controls, track user intent separately, or use a reversible override layer.\n5. **FPS controls:** do not revive the old `eglSwapInterval` override or callback sleep. A safe FPS limiter must be coordinated with the host's frame scheduler and display timing, not implemented as an arbitrary sleep in a mod callback.

The Performance Profile state-ownership limitation is confirmed by static inspection. The EGL context-lifecycle, GL-state completeness and hook-thread assumptions still require focused runtime evidence on Android.

## 7. Licensing and reuse boundary

Cinnabar declares PolyForm Noncommercial 1.0.0. This research records architecture and behavior only. Do not copy Cinnabar source files, shaders, tests or substantial code into this GPL-3.0 BedrockTools repository without a separate license review and permission from the relevant rights holders. Third-party dependencies in Cinnabar have their own licenses as well.

## 8. Verification status

- Inspected the complete archive listing (11,444 entries; 127,623,152 uncompressed bytes) and extracted source for targeted static review.
- Read the backend registry, platform policy, settings option generation/tests, adapter/device requirements, selection/fallback logic, driver blocklist, Android build workflow and frame-pacing implementation.
- Compared those findings with the current BedrockTools branch's build configuration, Motion Blur, FPS Unlocker, Colored Lights and Low Graphics Profile.
- No Cinnabar code was copied.
- No BedrockTools production code was changed in this research pass.
- No Android build, Minecraft launch or runtime graphics test was performed.


## 9. Second-pass Motion Blur audit — shared GL error state

A focused read of `src/modules/visual/motionblur.cpp` found an additional integration risk: the module calls `glGetError()` at several points in the render hook (projection validation, shader/program initialization, framebuffer allocation, the start of the effect, color/depth blits and after drawing).

OpenGL ES error flags belong to the current context, not to an individual module. `glGetError()` returns and clears the oldest pending error. Because BedrockTools is running inside Minecraft's renderer, an error left by the host or another renderer component can be consumed by Motion Blur and mistaken for a failure in Motion Blur's own work. This can also make the effect intermittently skip frames for unrelated engine errors and hide diagnostics from the component that generated them.

This is a static integration concern, not proof that the current build visibly fails. It is especially relevant to an injected mod because Cinnabar owns its renderer and can establish clearer error-checking boundaries, while BedrockTools shares the host's GL context and error queue.

Recommended remediation before changing production code:
1. Prefer explicit status APIs already available for the operation: shader compile/link status, framebuffer completeness, EGL context/surface validity, and validated dimensions.
2. Avoid consuming a pre-existing host GL error as a feature-local success/failure signal.
3. If error checks remain, document that they consume the context's shared error queue and ensure diagnostics do not attribute an arbitrary pending error to the immediately preceding Motion Blur operation.
4. Test with deliberate GL errors generated by a separate test hook before Motion Blur runs, and verify the feature does not claim that unrelated errors came from its own draw path.

### Rechecked GL-state coverage

The current `GlState` guard snapshots/restores the framebuffer bindings, current program, VAO, active texture, renderbuffer, pixel-unpack buffer, viewport, color mask, eight enable flags, and 2D texture/sampler bindings for units 0–2. The render path changes those corresponding state categories and manually restores the read-buffer selection after its blit setup. No unsupported claim is made that the guard captures every possible GL state; this review was scoped to state touched by the current implementation.

### Evidence and scope

- Source reviewed: `src/modules/visual/motionblur.cpp` at blob `414267b68708683154409d11638b9fd8cbf8ea1f`.
- `glGetError()` call sites found at source lines 324, 435, 468, 653, 685, 689 and 713 at the time of review.
- No production Motion Blur code changed in this pass. A safe fix requires a deliberate error-reporting design rather than blindly deleting checks or clearing the host's error queue.
- No Android build or in-game GL instrumentation test was run.


## 10. Event-listener lifetime audit — production cleanup applied

A follow-up scan found that both `MotionBlurModule::onInit()` and `ColoredLightsModule::onInit()` registered `ClientInstanceUpdateEvent` callbacks capturing `this`, but discarded the returned EventBus subscription ID. Their destructors therefore had no way to unregister those callbacks. If either module object were destroyed while the EventBus remained active, a later event could invoke a callback holding a dangling module pointer.

Applied source-level cleanup on this branch:
- `src/modules/visual/motionblur.hpp/.cpp`: store the subscription ID, avoid duplicate registration, unsubscribe and clear the ID in the destructor before tearing down the remaining module hooks.
- `src/modules/visual/coloredlights.hpp/.cpp`: same subscription ownership and destructor cleanup.

This follows the existing EventBus API: `subscribe()` returns a `Subscription`, and `unsubscribe(id)` removes that listener from future listener snapshots.

**Concurrency caveat:** EventBus publication copies callbacks into a snapshot before invoking them. Unsubscribing removes the registered listener but does not cancel a callback that was already copied by a concurrent publisher. These module destructors are expected to run outside concurrent event dispatch; fully synchronized destruction would require a separate in-flight callback/lifetime mechanism.

Verification:
- All four edited source/header files were fetched again from the draft branch and matched the submitted content.
- No compilation or Android runtime test was performed, per the batch workflow.
- This cleanup does not establish correctness of the target Bedrock ABI or graphics context lifecycle.
