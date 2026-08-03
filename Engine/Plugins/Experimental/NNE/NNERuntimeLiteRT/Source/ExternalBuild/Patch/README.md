# LiteRT in-source CMake patches

`git apply`-able patches BuildLiteRT.bat applies to the freshly-cloned LiteRT tree
(`%WORKING_DIR%\litert-org`) before any from-source configure. They make the
upstream CMake path — which is POSIX-shaped, since Windows is Bazel-only upstream —
build under MSVC / clang-cl (Win64-from-source and clang-cl console substrates) and
cross-compile hosts. They are applied on every platform's
from-source build; each is a no-op where its guard (`MSVC`/`WIN32`/`LITERT_ENABLE_GPU`)
doesn't fire — except 06, a deliberate all-platform policy change (no implicit
vendor-SDK fetch).

| # | LiteRT target | What |
|---|---------------|------|
| 01 | `litert/CMakeLists.txt` | Guard clang-only warning flags behind `if(NOT MSVC)`; add `NOMINMAX NOGDI _USE_MATH_DEFINES` on WIN32 (windows.h min/max macros break `std::min/max` in shared headers). |
| 02 | `litert/core/CMakeLists.txt` | On WIN32, compile `dynamic_loading_windows.cc` and mark the POSIX `dynamic_loading.cc` header-only — mirrors the Bazel `select()` upstream CMake omitted. |
| 03 | `litert/runtime/CMakeLists.txt` | Gate `open_cl_*.cc` (need `CL/cl.h`) behind `LITERT_ENABLE_GPU` so the CPU-only build needs no OpenCL headers. |
| 04 | `litert/core/model/CMakeLists.txt` | Prefer a host `flatc.exe` over the no-extension `flatc` (a Windows cross-host can't `cmd /C` an extension-less path). |
| 05 | `litert/vendors/CMakeLists.txt` | Same host-`flatc.exe` preference as 04 for the vendor dispatch-library path (`_litert_add_dispatch_so`, MediaTek schema generation). |
| 06 | `litert/vendors/CMakeLists.txt` | Drop upstream's implicit vendor-SDK fetches (configure-time downloads of the Qualcomm QAIRT zip, MediaTek NeuroPilot archive, and Samsung LiteCore tarball whenever the matching `*_HEADERS_DIR` is unset), and default `LITERT_ENABLE_SAMSUNG` to OFF like Qualcomm. SDK headers must be provided explicitly; without them every vendor target stays off. |

These are upstream-patch candidates. Pins: see `../VersionManifest.txt`
(`LiteRT.GitTag` / `LiteRT.GitCommitSha`) — patches are authored against that
commit and re-verify on clone. If a bump shifts surrounding lines, regenerate the
hunk headers/context.

## AotHost patches (`Aot/`)

Applied **only when an AOT token (`AotHost` / `AotHostQualcomm`) is requested**
(the subdir keeps them out of the base `0*.patch` glob). They make the NPU compiler path — which the CPU-only
runtime builds never compile — build under MSVC, and add the `LiteRtAot` C-ABI
DLL target (sources versioned at `../AotCApi/`, copied into the clone's
`litert/tools/aot_c_api/` by `:prepare_source`). File-disjoint from the base set;
every hunk is `_WIN32`/`WIN32`/`LITERT_ENABLE_NPU`-guarded, so Linux/Android
output is byte-identical and a shared clone stays valid for console builds in the
same invocation.

| # | LiteRT target | What |
|---|---------------|------|
| 01 | `litert/c/CMakeLists.txt` | WIN32 link branch: export the C API via the curated `windows_exported_symbols.def` (MSVC has no `--whole-archive`), generating the `LiteRt.lib` import lib transitive consumers link against. |
| 02 | `litert/vendors/qualcomm/compiler/CMakeLists.txt` | WIN32 link branch for `qnn_compiler_plugin` (upstream had only APPLE/UNIX), mirroring the APPLE set via the `LiteRt.dll` import lib. |
| 03 | `litert/vendors/qualcomm/qnn_manager.cc` | `_WIN32` POSIX `setenv` shim (`_putenv_s`) for the `ADSP_LIBRARY_PATH` call sites. |
| 04 | `litert/vendors/qualcomm/compiler/qnn_compose_graph.cc` | Portable `alloca` include: `<malloc.h>` on `_WIN32` (defines `alloca` as `_alloca`), `<alloca.h>` elsewhere. `alloca` is currently unused in the file. |
| 05 | `litert/cc/internal/litert_shared_library_windows.h` | `DlOpen`: also try the `.dll` candidate with the `lib` prefix stripped — QAIRT's Windows DLLs drop it (`QnnSystem.dll`, not `libQnnSystem.dll`). |
| 06 | `litert/tools/CMakeLists.txt` | Add the `LiteRtAot` SHARED C-ABI target (same link set as `apply_plugin_main`), gated on `LITERT_ENABLE_NPU`. |

## Vendored-header patches (`VendoredHeaders/`)

Applied to the **extracted `litert_cc_sdk.zip` tree** (manifest `LiteRT.CcSdk.Url`)
before its headers are copied into `Source/ThirdParty/` — not to the cloned litert
source, so they are deliberately outside BuildLiteRT.bat's `0*.patch` glob.
Re-apply with `git apply <patch>` from the extracted SDK root whenever the
vendored headers are refreshed; skipping this silently reverts the delta.

| File | What |
|------|------|
| `litert_any-drop-any-include.patch` | Drop the stray `#include <any>` from `litert/cc/litert_any.h` — `LiteRtAny` maps to a `std::variant`; `std::any` is never instantiated, but the include trips some STL implementations' `<any>` RTTI static_assert on `-fno-rtti` builds. Upstream candidate. |

## Known-unbuildable vendored headers (kept for faithful vendoring)

Three `NNELiteRTCxx/litert/cc/internal/` headers ship in the SDK but include
dependencies we deliberately don't vendor. Nothing includes them today; a future
include fails loudly at compile time, never silently:

- `litert_op_options.h` — needs `flatbuffers/flexbuffers.h` + non-vendored `litert/c/litert_builder.h`
- `litert_tflite_error_status_builder.h` — needs `tflite/c/c_api_types.h`
- `litert_shared_library.h` — on Win64 (`LITERT_WINDOWS_OS=1`) includes the non-vendored `litert_shared_library_windows.h`

Kept verbatim so the vendored tree stays diff-clean against the SDK zip (the only
content delta is the VendoredHeaders patch above). If a wrapper starts needing one
of these, vendor its missing dependencies then.
