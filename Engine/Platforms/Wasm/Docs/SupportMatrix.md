# Wasm support matrix

What the page checks before it downloads anything (`wasm-compat.js`): WebGPU, a cross-origin isolated page
(`SharedArrayBuffer`), 64-bit WebAssembly memory (Memory64), the texture formats the cook needs
(`texture-compression-bc` by default), and the CPU and memory minimums of the project's settings. A player whose browser
fails gets a message, not a broken page.

| Browser | Status | Notes |
|---|---|---|
| Chrome (Windows, desktop) | supported; the reference | both Preview 1 tiers (forward and deferred) |
| Edge (Windows) | supported | Chromium; same as Chrome |
| Chrome (Linux) | works with Vulkan WebGPU | stock Chrome on Linux gives no WebGPU adapter unless started with `--enable-features=Vulkan --use-angle=vulkan` (Linux cloud test hosts run it that way, NVIDIA L4/L40S) |
| Chrome (macOS) | supported and tested | |
| Firefox (Windows, 141 and later) | runs, slower start | WebGPU on Windows only; the forward tier; shaders compile one at a time, so the first start takes longer; the page advises Chrome |
| Safari (macOS) | supported and tested | under investigation: Safari 26.6 does not load a large project's Test build (the JavaScript engine's memory passes about 5 GB and the tab is closed) |
| Safari (iOS) | a phone browser | see Phones and tablets; use a Test or Shipping build (a Development build's code alone holds about 913 MiB and the tab is closed); under investigation: the 3D scene draws black with no WebGPU errors |
| Phones and tablets | `warn` by default | the forward tier; the setting `MobileDevices` (`ue-mobile`) can `block` before the download or `allow` |

| GPU class | Tier the page picks |
|---|---|
| Desktop-class GPUs that pass the GPU check, on a stage cooked with `bTargetMobileDeferredTier=True` | mobile deferred (`SP_WEBGPU_ES3_1_DEFERRED`) |
| Phones, low-end GPUs, and any GPU on a stage cooked without the deferred tier | mobile forward (`SP_WEBGPU_ES3_1`) |

`?tier=forward|deferred` (`mobile` is an alias of `forward`) overrides the pick for a test; the deferred tier still needs
a stage cooked for it and a device that can run it. Thresholds come from the GPU check's milliseconds per draw and are
placeholders until more hardware is measured.

The desktop tier (`SP_WEBGPU_SM5`, with Lumen) is experimental and not part of Preview 1: the page never picks it, and
`?tier=desktop` runs it only on a stage cooked with `bTargetDesktopTier=True` and a GPU with subgroups, clip distances
and texture-formats-tier2.

| Rendering feature | Web (every tier) |
|---|---|
| Nanite | not supported (`bSupportsNanite=false`); meshes render their fallback |
| Virtual shadow maps | not supported: they need Nanite, so shadows render with cascaded shadow maps whatever `r.Shadow.Virtual.Enable` says |
| Hardware ray tracing | not supported |

Preview 1's web needs a C++ project and an engine that has the web libraries: the installed (Launcher) build from this
preview on (it ships the Wasm prebuilt libraries and headers), or a source build. A content-only (Blueprint-only)
project is not supported for the web in this preview and needs one C++ class added. An agent does the work through the
shipped skills.
