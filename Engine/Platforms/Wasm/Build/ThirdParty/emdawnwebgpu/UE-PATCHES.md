# Local changes to emdawnwebgpu (Dawn chromium/8059)

`README.md` here is upstream's. This package is upstream's emdawnwebgpu package with the changes below; each one is marked
`UE 5.9 change` (or `UE 5.9:`) in the file. Re-apply them when the package is updated, or drop one when upstream has it.
`Docs/THIRD-PARTY.md` lists them too.

| File | Change | Upstream |
|---|---|---|
| `emdawnwebgpu.port.py` | links the kit archive `wasm32/` or `wasm64/libemdawnwebgpu.a` (`Build/BuildThirdParty.py emdawnwebgpu`) when it exists for the link's arch, instead of compiling `webgpu.cpp` into the emsdk cache | UE-only |
| `webgpu/src/library_webgpu.js` | `importJs*`: the parent pointer passed as a pointer argument (a BigInt on wasm64, where a plain number throws) | not reported yet |
| `webgpu/src/library_webgpu.js` | `emwgpuBufferGetMappedRange` (UE-411740): `HEAPU8.fill(0, data, data + mapped.byteLength)`. Upstream passes `mapped.byteLength` as fill's end, so nothing is zeroed and bytes the app did not write in a mapped-for-write range (`mappedAtCreation`, `MapMode.Write`) are copied to the GPU at unmap as stale heap contents instead of zeros | to report at crbug.com component 1570785 |
| `webgpu/src/library_webgpu.js` | `emwgpuBufferGetConstMappedRange` and `emwgpuBufferGetMappedRange` (UE-412032): return NULL when `_memalign` fails (the heap is exhausted), before any heap write. Upstream writes the mapping, the fill and the copy back at unmap from address 0 on, over static data | not reported (upstream has the same missing check) |
