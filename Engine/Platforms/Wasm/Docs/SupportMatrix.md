# Wasm support matrix

What the page checks before it downloads anything (`wasm-compat.js`): WebGPU, a cross-origin isolated page
(`SharedArrayBuffer`), 64-bit WebAssembly memory (Memory64), the texture formats the cook needs
(`texture-compression-bc` by default), and the CPU and memory minimums of the project's settings. A player whose browser
fails gets a message, not a broken page.

| Browser | Status | Notes |
|---|---|---|
| Chrome (Windows, desktop) | supported; the reference | both renderer tiers |
| Edge (Windows) | supported | Chromium; same as Chrome |
| Chrome (Linux) | works with Vulkan WebGPU | stock Chrome on Linux gives no WebGPU adapter unless started with `--enable-features=Vulkan --use-angle=vulkan` (Linux cloud test hosts run it that way, NVIDIA L4/L40S) |
| Chrome (macOS) | not verified by 5.9 runs | BC textures are not on Apple GPUs: such a cook stops with a message |
| Firefox (Windows, 141 and later) | runs, slower start | WebGPU on Windows only; no subgroups, so the mobile tier only; shaders compile one at a time, so the first start takes longer; the page advises Chrome |
| Safari (macOS, iOS) | not supported | no Memory64 |
| Phones and tablets | `warn` by default | the setting `MobileDevices` (`ue-mobile`) can `block` before the download or `allow` |

| GPU class | Tier the page picks |
|---|---|
| Fast discrete GPUs with subgroups, clip distances, texture-formats-tier2 (for example RTX 5080, L40S, L4) | desktop (Medium) |
| Slower GPUs (for example L4) and GPUs without those features | mobile (Low on first start; High on fast GPUs) |

`?tier=desktop|mobile` overrides the pick for a test (the desktop tier still needs a stage cooked for it and a GPU with
those features). Thresholds come from the GPU check's milliseconds per draw and are
placeholders until more hardware is measured.
