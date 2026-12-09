// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// LiteRtAot — minimal C ABI over LiteRT's AOT (apply_plugin) flow.
//
// Purpose: let a UE editor/cook module drive vendor NPU AOT compilation of a
// .tflite without ever including LiteRT / TFLite / abseil C++ headers (which
// would trip the cross-module symbol-boundary problem). LiteRT, TFLite and
// abseil are statically linked inside LiteRtAot.dll behind this C ABI; the
// vendor stack (compiler plugin + the SDK DLLs it dlopens + the shared
// LiteRt.dll it imports) is loaded at run time from caller-supplied locations.
//
// This header is the ONLY thing a consumer includes. It is standalone C/C++.
//
// ===========================================================================
// ABI CONTRACT (version 2)
// ===========================================================================
// Versioning:
//   - LITERT_AOT_ABI_VERSION identifies this contract. Consumers MUST resolve
//     LiteRtAot_GetAbiVersion first and refuse the DLL on any mismatch BEFORE
//     calling anything else. A DLL predating version 2 does not export
//     LiteRtAot_GetAbiVersion; treat a missing export as a mismatch.
//   - The handshake requires loading the DLL explicitly (LoadLibrary +
//     GetProcAddress); do NOT link the import library, or a mismatched DLL
//     fails at load instead of being refused. The declarations below build
//     the DLL and pin the exported signatures for consumers, which take
//     pointer types from them via decltype without ODR-using the symbols.
//     Enforced by construction: the import library is deliberately never
//     staged or distributed, so a TU that calls these functions directly
//     fails to link (unresolved __imp_*) instead of silently importing.
//   - Structs crossing the ABI carry a struct_size field. Caller-filled
//     structs (LiteRtAotCompileRequest) are rejected by the DLL when
//     struct_size differs from the DLL's sizeof. DLL-filled structs
//     (LiteRtAotManifest) carry the DLL's sizeof for the consumer to verify.
//     struct_size is a same-version DRIFT check, not a version gate: its
//     field offsets are only meaningful after the GetAbiVersion handshake
//     passed (a refused DLL never yields a struct to inspect).
// Calling convention: all functions are __cdecl (LITERT_AOT_CALL).
// Platform: Windows x64 is the only supported host (this ABI backs the UE
//   Android cook step, which is Windows-only). Non-Windows builds compile but
//   do not implement the plugin_dir_utf8 DLL-search-path mechanism.
// String encoding: all strings crossing the ABI are NUL-terminated UTF-8.
// Plugin directory (Windows, ENFORCED):
//   - plugin_dir_utf8 must be an absolute ASCII path (LiteRT's downstream
//     directory scanner and library loader are ANSI); violations fail with
//     kLiteRtAotInvalidArgs before any vendor code runs.
//   - ONE plugin directory per process: the first successful plugin load pins
//     it, and later calls naming a different directory fail with
//     kLiteRtAotSetupError. The Windows loaded-module list makes an SDK
//     switch ineffective anyway (already-loaded same-name DLLs win); use a
//     separate process for another SDK.
//   - Host precondition: the wrapper temporarily installs the directory via
//     SetDllDirectoryW and afterwards restores the previously captured value,
//     or "" when none was captured — "" (current directory removed from the
//     search order) is the UE host's steady state. Restoration is checked;
//     failure fails the call with kLiteRtAotSetupError.
//   - The vendor plugin IMPORTS the shared LiteRt.dll staged beside
//     LiteRtAot.dll (it is not inside LiteRtAot.dll): the consumer must make
//     it resolvable before the first compile — preload it from its home, or
//     co-locate it with the plugin (the flat dev-stage layout does).
//   - Vendor initialization permanently prepends its SDK directory to the
//     process PATH and sets ADSP_LIBRARY_PATH; only the SetDllDirectoryW
//     state is restored. Treat compile calls as mutating that process state.
// Ownership / lifetimes:
//   - Output buffers (LiteRtAot_Compile out_buf) are owned by the caller and
//     released with LiteRtAot_FreeBuffer, exactly once.
//   - Manifests are owned by the caller and released with
//     LiteRtAot_FreeManifest, exactly once. All pointers inside a manifest
//     (strings, the soc_models array) live inside that single allocation and
//     die with it; copy out anything that must outlive the manifest.
//   - Error strings (out_error_utf8) are owned by the caller and released
//     with LiteRtAot_FreeString, exactly once. On success *out_error_utf8 is
//     set to NULL and nothing needs freeing. On failure it receives the error
//     text when possible; it may stay NULL if even that allocation failed.
//   - All free functions ignore NULL. Buffers, manifests and error strings
//     may be freed from any thread, in any order.
//   - The string returned by LiteRtAot_GetVersion is static; never free it.
//   - All input pointers (the request, its model bytes and strings) must stay
//     valid and unchanged for the duration of the call (the model is parsed
//     directly from the caller's buffer).
//   - Output pointer locations must be writable, distinct, and must not
//     alias the request or the input model bytes.
//   - The DLL must remain loaded until every buffer, manifest and error
//     string it returned has been freed and no LiteRtAot_GetVersion pointer
//     is still dereferenced (the free functions live in the DLL).
// Thread safety: LiteRtAot_Compile and LiteRtAot_GetPluginManifest are
//   serialized on an internal mutex (per loaded copy of the DLL); concurrent
//   callers block. LiteRtAot_GetAbiVersion / LiteRtAot_GetVersion and the
//   free functions are lock-free and callable from any thread. Calls are NOT
//   reentrant: a SAME-THREAD callback from vendor plugin code is detected and
//   fails with kLiteRtAotInvalidArgs instead of deadlocking; a callback from
//   a vendor-spawned second thread blocks on the internal mutex held by its
//   parent call and deadlocks. Serialization is per loaded copy of the DLL.
//   Returned objects are immutable and may be read from any thread without
//   synchronization.
// Timeouts: this ABI provides NO cancellation or crash isolation. A hung or
//   crashing vendor compiler hangs or crashes the calling process; any
//   timeout a consumer applies around these calls is a best-effort diagnostic
//   only. True isolation requires an out-of-process worker.

#ifndef LITERT_TOOLS_AOT_C_API_LITERT_AOT_H_
#define LITERT_TOOLS_AOT_C_API_LITERT_AOT_H_

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#if defined(LITERT_AOT_BUILD_DLL)
#define LITERT_AOT_API __declspec(dllexport)
#else
#define LITERT_AOT_API __declspec(dllimport)
#endif
#define LITERT_AOT_CALL __cdecl
#else
#define LITERT_AOT_API __attribute__((visibility("default")))
#define LITERT_AOT_CALL
#endif

#define LITERT_AOT_ABI_VERSION 2u

// C++ consumers/implementations get a machine-checked no-throw contract; the
// envelope in the DLL guarantees it (does not cover aborts or native crashes).
#ifdef __cplusplus
#define LITERT_AOT_NOEXCEPT noexcept
#else
#define LITERT_AOT_NOEXCEPT
#endif

#ifdef __cplusplus
extern "C" {
#endif

// Stable return codes. Failure details are in out_error_utf8 when provided.
typedef enum LiteRtAotStatus {
  kLiteRtAotOk = 0,
  kLiteRtAotInvalidArgs = 1,       // NULL/empty/malformed required argument, or reentrant call
  kLiteRtAotAbiMismatch = 2,       // caller struct_size != DLL struct_size
  kLiteRtAotIoError = 3,           // unused since the buffer-based flow; retained for ABI stability
  kLiteRtAotSetupError = 4,        // a setup step failed: LiteRT environment/options creation,
                                   // the plugin directory (canonicalization, pin, DLL search
                                   // path restore), or plugin resolution/version queries
  kLiteRtAotPluginNotFound = 5,    // no vendor plugin for soc_manufacturer in plugin_dir
  kLiteRtAotCompileError = 6,      // vendor compile (ApplyPlugin) failed
  kLiteRtAotEmptyOutput = 7,       // compile reported success but produced no bytes
  kLiteRtAotOutOfMemory = 8,
  kLiteRtAotException = 9,         // C++ exception caught at the ABI boundary
} LiteRtAotStatus;

// Process-wide log threshold for the in-process compile stack (LiteRT's own
// logger and the vendor SDK loggers). Messages below the threshold are
// suppressed on subsequent LiteRtAot_* calls; errors always pass. Optional —
// never calling LiteRtAot_SetMinLogSeverity leaves the stack at its upstream
// default (INFO).
typedef enum LiteRtAotLogSeverity {
  kLiteRtAotLogInfo = 0,     // upstream parity: full toolchain and vendor chatter
  kLiteRtAotLogWarning = 1,  // warnings and errors
  kLiteRtAotLogError = 2,    // errors only (values above are treated as this)
} LiteRtAotLogSeverity;

// Contract bound on manifest soc_model_count: the DLL never emits a manifest
// reporting more SoC models than this (enforced at manifest construction);
// consumers may reject a larger count as corrupt.
#define LITERT_AOT_MAX_MANIFEST_SOC_MODELS 4096

// Identity of the wrapper and the vendor compiler plugin it resolved. For
// LiteRtAot_Compile the manifest describes the exact loaded plugin instance
// that performs the compile (resolved once from the plugin directory; exactly
// one plugin per manufacturer may exist there). The ABI does not hash the
// plugin binary — binary identity is pinned by the staging pipeline.
// DLL-filled; single allocation; release with LiteRtAot_FreeManifest.
typedef struct LiteRtAotManifest {
  size_t struct_size;                 // sizeof(LiteRtAotManifest) in the DLL
  uint32_t abi_version;               // LITERT_AOT_ABI_VERSION the DLL was built with
  const char* wrapper_version;        // wrapper build provenance (what it was built and tested
                                      // against), e.g. "LiteRtAot 2 / LiteRT-2.1.5";
                                      // the live plugin identity is in the plugin_* fields
  const char* litert_version;         // LiteRT source version, e.g. "2.1.5"
  const char* soc_manufacturer;       // manufacturer the vendor plugin reports, e.g. "Qualcomm"
  const char* plugin_api_version;     // vendor plugin API version, "major.minor.patch" (query failure fails the call)
  const char* plugin_sdk_version;     // vendor SDK build id reported by the plugin ("" only when the
                                      // plugin successfully reports an empty id; query failure fails the call)
  size_t soc_model_count;
  const char* const* soc_models;      // SoC tags the plugin can target, e.g. "SM8850"
} LiteRtAotManifest;

// One AOT compile request. Caller fills every field; struct_size must be
// sizeof(LiteRtAotCompileRequest) or the call fails with kLiteRtAotAbiMismatch.
typedef struct LiteRtAotCompileRequest {
  size_t struct_size;
  const uint8_t* tflite;              // input model bytes (a plain .tflite)
  size_t tflite_len;
  const char* soc_manufacturer_utf8;  // vendor manufacturer tag, e.g. "Qualcomm"
  const char* soc_model_utf8;         // SoC tag, e.g. "SM8850"
  const char* plugin_dir_utf8;        // absolute ASCII path (enforced; see "Plugin directory"
                                      // above) of the directory containing the vendor compiler
                                      // plugin (LiteRtCompilerPlugin_<Vendor>.dll) and its
                                      // dependent DLLs; added to the DLL search path for the
                                      // duration of the call; one directory per process
} LiteRtAotCompileRequest;

// ABI handshake. Resolve and check this FIRST; see the contract above.
LITERT_AOT_API uint32_t LITERT_AOT_CALL LiteRtAot_GetAbiVersion(void) LITERT_AOT_NOEXCEPT;

// Set the process-wide log threshold (a LiteRtAotLogSeverity value) for
// subsequent calls. Thread-safe; a no-op when called from a vendor callback.
LITERT_AOT_API void LITERT_AOT_CALL LiteRtAot_SetMinLogSeverity(uint32_t min_severity) LITERT_AOT_NOEXCEPT;

// AOT-compile request->tflite for request->soc_model_utf8.
//
// The vendor plugin is resolved and validated from plugin_dir_utf8 before the
// compile regardless of out_manifest, so plugin-setup failures return their
// specific status (e.g. kLiteRtAotPluginNotFound) rather than a generic
// compile error. Exactly one plugin for soc_manufacturer_utf8 may exist in
// the directory — an ambiguous directory fails with kLiteRtAotSetupError.
// The SAME loaded plugin instance then performs the compile.
//
// out_buf/out_len       : on success, the AOT .tflite bytes; release with
//                         LiteRtAot_FreeBuffer. Set to NULL/0 on failure.
// out_manifest          : optional (may be NULL). On success, receives the
//                         identity of the plugin instance that performed this
//                         compile; release with LiteRtAot_FreeManifest. Set to
//                         NULL on failure.
// out_error_utf8        : optional (may be NULL). On failure, receives the
//                         error text; release with LiteRtAot_FreeString.
//
// Returns kLiteRtAotOk on success.
LITERT_AOT_API int LITERT_AOT_CALL LiteRtAot_Compile(
    const LiteRtAotCompileRequest* request,
    uint8_t** out_buf, size_t* out_len,
    const LiteRtAotManifest** out_manifest,
    char** out_error_utf8) LITERT_AOT_NOEXCEPT;

// Query the identity of the vendor compiler plugin for soc_manufacturer_utf8
// found in plugin_dir_utf8, without compiling anything. This loads and runs
// vendor plugin code (and its dependent DLLs) on the calling thread, and may
// initialize the vendor backend with the plugin's DEFAULT target — it is not
// a passive file inspection. Output semantics match LiteRtAot_Compile's
// out_manifest/out_error_utf8, except out_manifest is REQUIRED here: NULL
// fails with kLiteRtAotInvalidArgs before any vendor code is loaded.
LITERT_AOT_API int LITERT_AOT_CALL LiteRtAot_GetPluginManifest(
    const char* soc_manufacturer_utf8,
    const char* plugin_dir_utf8,
    const LiteRtAotManifest** out_manifest,
    char** out_error_utf8) LITERT_AOT_NOEXCEPT;

// Release functions. NULL is ignored; each object is released exactly once.
LITERT_AOT_API void LITERT_AOT_CALL LiteRtAot_FreeBuffer(uint8_t* buf) LITERT_AOT_NOEXCEPT;
LITERT_AOT_API void LITERT_AOT_CALL LiteRtAot_FreeManifest(const LiteRtAotManifest* manifest) LITERT_AOT_NOEXCEPT;
LITERT_AOT_API void LITERT_AOT_CALL LiteRtAot_FreeString(char* str) LITERT_AOT_NOEXCEPT;

// Static wrapper-build provenance string for cook logs; the same value as a
// manifest's wrapper_version, e.g. "LiteRtAot 2 / LiteRT-2.1.5". It carries
// NO vendor identity -- the vendor stack loads at run time, so the SDK that
// compiles is reported only by a manifest's plugin_* fields.
// Static lifetime; never free.
LITERT_AOT_API const char* LITERT_AOT_CALL LiteRtAot_GetVersion(void) LITERT_AOT_NOEXCEPT;

#ifdef __cplusplus
}  // extern "C"
#endif

#endif  // LITERT_TOOLS_AOT_C_API_LITERT_AOT_H_
