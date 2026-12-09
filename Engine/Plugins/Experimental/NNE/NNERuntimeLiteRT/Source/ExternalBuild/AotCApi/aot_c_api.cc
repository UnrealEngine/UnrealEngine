// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// LiteRtAot — C ABI implementation over LiteRT's lower-level plugin API.
//
// Strategy: mirror apply_plugin.cc::Apply() one level BELOW the tool wrapper —
// CompilerPlugin::LoadPlugins (once; the same live instance is described by
// the manifest AND performs the compile), Model::CreateFromBuffer (straight
// from the caller's bytes, no temp file), then internal::ApplyPlugin's phases
// expanded (compatibility -> transform -> partition -> GUARDED compile; the
// guard rejects the zero-partition case upstream crashes on), SerializeModel,
// VerifyFlatbuffer on the exact returned bytes. The tool-level ApplyPluginRun
// is deliberately not used: its Environment member default-initializes via
// LITERT_ASSIGN_OR_ABORT (an uncatchable abort), and its file/stream bridges
// add failure modes this ABI would otherwise have to harden around.
//
// Exception model: the exported functions are no-throw envelopes around *Impl
// functions. Validation, locking and error-string construction all happen
// inside the envelope's try, and the catch-path error setter performs no C++
// allocation, so no exception can cross the C ABI.

#include "litert/tools/aot_c_api/LiteRtAot.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "absl/strings/string_view.h"
#include "litert/c/internal/litert_logging.h"
#include "litert/c/litert_common.h"
#include "litert/c/litert_environment.h"
#include "litert/cc/litert_buffer_ref.h"
#include "litert/cc/litert_environment.h"
#include "litert/cc/litert_environment_options.h"
#include "litert/cc/litert_model.h"
#include "litert/cc/litert_options.h"
#include "litert/compiler/plugin/compiler_plugin.h"
#include "litert/core/model/model_serialize.h"
#include "litert/core/util/flatbuffer_tools.h"

namespace {

constexpr char kWrapperVersion[] =
    "LiteRtAot 2 / LiteRT-2.1.5";
constexpr char kLiteRtVersion[] = "2.1.5";

// Sanity caps on plugin-reported metadata: a defective plugin should fail
// cleanly, not drive an implausible allocation. Not a security boundary. The
// SoC cap is the header's contract bound (consumers check it too).
constexpr size_t kMaxManifestSocModels = LITERT_AOT_MAX_MANIFEST_SOC_MODELS;
constexpr size_t kMaxManifestStringBytes = size_t{1} << 20;
constexpr size_t kMaxErrorDetailBytes = 4096;

std::mutex g_aot_mutex;

// SAME-THREAD reentrancy detection only: vendor plugin code calling back into
// this ABI on the calling thread would self-deadlock on g_aot_mutex, so the
// envelopes check this flag BEFORE locking and fail instead. A callback from
// a vendor-SPAWNED thread still blocks on the mutex (documented deadlock).
thread_local bool t_in_call = false;

class ScopedCallGuard {
 public:
  ScopedCallGuard() { t_in_call = true; }
  ~ScopedCallGuard() { t_in_call = false; }
  ScopedCallGuard(const ScopedCallGuard&) = delete;
  ScopedCallGuard& operator=(const ScopedCallGuard&) = delete;
};

// Log threshold for the LiteRT and vendor SDK loggers; guarded by g_aot_mutex.
uint32_t g_min_log_severity = kLiteRtAotLogInfo;

LiteRtLogSeverity MapLiteRtLogSeverity(uint32_t min_severity) {
  switch (min_severity) {
    case kLiteRtAotLogInfo:
      return kLiteRtLogSeverityInfo;
    case kLiteRtAotLogWarning:
      return kLiteRtLogSeverityWarning;
    default:
      return kLiteRtLogSeverityError;
  }
}

litert::qualcomm::QualcommOptions::LogLevel MapQualcommLogLevel(
    uint32_t min_severity) {
  switch (min_severity) {
    case kLiteRtAotLogInfo:
      return litert::qualcomm::QualcommOptions::LogLevel::kInfo;
    case kLiteRtAotLogWarning:
      return litert::qualcomm::QualcommOptions::LogLevel::kWarn;
    default:
      return litert::qualcomm::QualcommOptions::LogLevel::kError;
  }
}

// Heap-copies msg into *out_error (caller frees via LiteRtAot_FreeString).
// Frees a previously set error before overwriting.
void SetError(char** out_error, const std::string& msg) {
  if (!out_error) {
    return;
  }
  std::free(*out_error);
  *out_error = nullptr;
  char* copy = static_cast<char*>(std::malloc(msg.size() + 1));
  if (copy) {
    std::memcpy(copy, msg.c_str(), msg.size() + 1);
    *out_error = copy;
  }
}

// Catch-path error setter: performs no C++ allocation, so it can never throw.
// prefix and optional detail are concatenated into the one malloc'd result.
void SetErrorNoAlloc(char** out_error, const char* prefix,
                     const char* detail) noexcept {
  if (!out_error) {
    return;
  }
  std::free(*out_error);
  *out_error = nullptr;
  const size_t prefix_len = std::strlen(prefix);
  size_t detail_len = detail ? std::strlen(detail) : 0;
  if (detail_len > kMaxErrorDetailBytes) {
    detail_len = kMaxErrorDetailBytes;
  }
  char* copy = static_cast<char*>(std::malloc(prefix_len + detail_len + 1));
  if (!copy) {
    return;
  }
  std::memcpy(copy, prefix, prefix_len);
  if (detail_len) {
    std::memcpy(copy + prefix_len, detail, detail_len);
  }
  copy[prefix_len + detail_len] = '\0';
  *out_error = copy;
}

// Manifests are a single malloc block (see AllocManifest); ownership inside
// the DLL is held through this deleter so no error or unwind path can leak or
// double-free one.
struct ManifestDeleter {
  void operator()(const LiteRtAotManifest* manifest) const {
    std::free(const_cast<LiteRtAotManifest*>(manifest));
  }
};
using ManifestPtr = std::unique_ptr<const LiteRtAotManifest, ManifestDeleter>;

struct FreeDeleter {
  void operator()(uint8_t* p) const { std::free(p); }
};
using BufferPtr = std::unique_ptr<uint8_t, FreeDeleter>;

#if defined(_WIN32)
// Strict UTF-8 -> UTF-16 (the ABI contract is UTF-8; the *A APIs would
// reinterpret the bytes in the ANSI code page). Empty on invalid input.
std::wstring Utf8ToWide(const char* utf8) {
  const int chars =
      MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, nullptr, 0);
  if (chars <= 1) {
    return std::wstring();
  }
  std::wstring wide(static_cast<size_t>(chars), L'\0');
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, &wide[0],
                          chars) != chars) {
    return std::wstring();
  }
  wide.resize(static_cast<size_t>(chars) - 1);  // drop the terminator
  return wide;
}

// The plugin directory this process loaded the vendor stack from; guarded by
// g_aot_mutex, empty until the first successful plugin load pins it.
std::wstring g_pinned_plugin_dir;

// Canonical absolute form for the per-process pin comparison.
std::wstring CanonicalDir(const std::wstring& dir) {
  const DWORD needed = GetFullPathNameW(dir.c_str(), 0, nullptr, nullptr);
  if (needed == 0) {
    return std::wstring();
  }
  std::wstring full(needed, L'\0');
  const DWORD written = GetFullPathNameW(dir.c_str(), needed, &full[0], nullptr);
  if (written == 0 || written >= needed) {
    return std::wstring();
  }
  full.resize(written);
  return full;
}
#endif

// Windows plugin-dir policy: absolute + ASCII (LiteRT's downstream directory
// scanner and library loader are ANSI — fail here with a clear error instead
// of deep inside the loader), and ONE directory per process — the Windows
// loaded-module list makes switching SDK directories ineffective
// (already-loaded same-name DLLs win over a new search path), so a second
// directory is refused instead of silently half-honored. Caller holds
// g_aot_mutex; plugin_dir is already known non-null/non-empty.
int ValidatePluginDir(const char* api_name, const char* plugin_dir,
                      std::wstring& out_canonical, std::string& error) {
#if defined(_WIN32)
  for (const char* p = plugin_dir; *p; ++p) {
    if (static_cast<unsigned char>(*p) >= 0x80) {
      error = std::string(api_name) +
              ": plugin_dir must be an ASCII path on Windows (LiteRT's "
              "loader is ANSI); got '" + plugin_dir + "'";
      return kLiteRtAotInvalidArgs;
    }
  }
  const bool drive_absolute =
      ((plugin_dir[0] >= 'A' && plugin_dir[0] <= 'Z') ||
       (plugin_dir[0] >= 'a' && plugin_dir[0] <= 'z')) &&
      plugin_dir[1] == ':' && (plugin_dir[2] == '\\' || plugin_dir[2] == '/');
  const bool unc_absolute = (plugin_dir[0] == '\\' || plugin_dir[0] == '/') &&
                            (plugin_dir[1] == '\\' || plugin_dir[1] == '/');
  if (!drive_absolute && !unc_absolute) {
    error = std::string(api_name) +
            ": plugin_dir must be an absolute path; got '" + plugin_dir + "'";
    return kLiteRtAotInvalidArgs;
  }
  const std::wstring wide = Utf8ToWide(plugin_dir);
  out_canonical = wide.empty() ? std::wstring() : CanonicalDir(wide);
  if (out_canonical.empty()) {
    error = std::string(api_name) + ": cannot canonicalize plugin_dir '" +
            plugin_dir + "'";
    return kLiteRtAotSetupError;
  }
  if (!g_pinned_plugin_dir.empty() &&
      _wcsicmp(out_canonical.c_str(), g_pinned_plugin_dir.c_str()) != 0) {
    error = std::string(api_name) + ": plugin_dir '" + plugin_dir +
            "' differs from the directory this process already loaded the "
            "vendor stack from; one SDK directory per process (use a "
            "separate process for another SDK)";
    return kLiteRtAotSetupError;
  }
#else
  (void)api_name;
  (void)plugin_dir;
  (void)out_canonical;
  (void)error;
#endif
  return kLiteRtAotOk;
}

// RAII: add the plugin dir to the DLL search path for the whole compile. The
// vendor plugin's own runtime loads resolve QNN libraries BY BARE NAME
// (e.g. QnnHtp.dll lazily loading HtpPrepare.dll), which only the process
// DLL-search path can redirect — per-call LoadLibraryEx flags on our loads
// cannot scope loads made from inside vendor code, so SetDllDirectory is
// load-bearing here. The previous directory is captured and restored on
// destruction.
class ScopedDllDir {
 public:
  explicit ScopedDllDir(const char* dir) {
#if defined(_WIN32)
    if (!dir || !*dir) {
      return;
    }
    requested_ = true;
    const DWORD needed = GetDllDirectoryW(0, nullptr);
    if (needed > 0) {
      previous_.resize(needed);
      const DWORD written = GetDllDirectoryW(needed, &previous_[0]);
      previous_.resize(written < needed ? written : 0);
    }
    const std::wstring wide = Utf8ToWide(dir);
    active_ = !wide.empty() && SetDllDirectoryW(wide.c_str()) != 0;
#else
    (void)dir;
#endif
  }
  ~ScopedDllDir() {
    (void)Restore();  // best-effort fallback; callers check Restore() directly
  }
  ScopedDllDir(const ScopedDllDir&) = delete;
  ScopedDllDir& operator=(const ScopedDllDir&) = delete;

  // Explicit, checked restoration of the previous search path. Returns false
  // when the process loader state could not be reinstated — callers fail the
  // operation on that instead of returning success with altered state.
  // GetDllDirectoryW cannot distinguish "" (current directory REMOVED from
  // the search order — UE's steady state via PopDllDirectory) from never-set;
  // "" is restored for both: it matches the UE host, and for a never-set
  // process it only removes the CWD — the safe direction.
  bool Restore() noexcept {
#if defined(_WIN32)
    if (!active_) {
      return true;
    }
    if (SetDllDirectoryW(previous_.c_str()) == 0) {
      return false;
    }
    active_ = false;
#endif
    return true;
  }

  // True when a directory was requested but could not be installed (invalid
  // UTF-8 or SetDllDirectoryW failure). Callers fail the operation on this
  // instead of continuing into a misleading plugin-load error.
  bool Failed() const {
#if defined(_WIN32)
    return requested_ && !active_;
#else
    return false;
#endif
  }

 private:
#if defined(_WIN32)
  bool requested_ = false;
  bool active_ = false;
  std::wstring previous_;
#endif
};

// Lays the manifest out in a SINGLE malloc block:
//   [LiteRtAotManifest][soc_models pointer array][string bytes]
// so LiteRtAot_FreeManifest is one free and interior pointers can never leak
// separately. Returns null on allocation failure or implausible metadata.
ManifestPtr AllocManifest(const std::string& soc_manufacturer,
                          const std::string& plugin_api_version,
                          const std::string& plugin_sdk_version,
                          const std::vector<std::string>& soc_models) {
  const std::string wrapper_version = kWrapperVersion;
  const std::string litert_version = kLiteRtVersion;

  size_t string_bytes = wrapper_version.size() + 1 + litert_version.size() + 1 +
                        soc_manufacturer.size() + 1 + plugin_api_version.size() + 1 +
                        plugin_sdk_version.size() + 1;
  if (soc_models.size() > kMaxManifestSocModels ||
      string_bytes > kMaxManifestStringBytes) {
    return nullptr;
  }
  for (const std::string& soc : soc_models) {
    string_bytes += soc.size() + 1;
    if (string_bytes > kMaxManifestStringBytes) {
      return nullptr;
    }
  }

  const size_t array_offset = sizeof(LiteRtAotManifest);
  const size_t strings_offset = array_offset + soc_models.size() * sizeof(const char*);
  const size_t total = strings_offset + string_bytes;

  char* block = static_cast<char*>(std::malloc(total));
  if (!block) {
    return nullptr;
  }

  auto* manifest = reinterpret_cast<LiteRtAotManifest*>(block);
  auto** soc_array = reinterpret_cast<const char**>(block + array_offset);
  char* cursor = block + strings_offset;

  const auto put_string = [&cursor](const std::string& s) {
    char* at = cursor;
    std::memcpy(at, s.c_str(), s.size() + 1);
    cursor += s.size() + 1;
    return at;
  };

  manifest->struct_size = sizeof(LiteRtAotManifest);
  manifest->abi_version = LITERT_AOT_ABI_VERSION;
  manifest->wrapper_version = put_string(wrapper_version);
  manifest->litert_version = put_string(litert_version);
  manifest->soc_manufacturer = put_string(soc_manufacturer);
  manifest->plugin_api_version = put_string(plugin_api_version);
  manifest->plugin_sdk_version = put_string(plugin_sdk_version);
  manifest->soc_model_count = soc_models.size();
  manifest->soc_models = soc_array;
  for (size_t i = 0; i < soc_models.size(); ++i) {
    soc_array[i] = put_string(soc_models[i]);
  }
  return ManifestPtr(manifest);
}

// Owns the LiteRT environment/options preamble (mirrors apply_plugin.cc) and
// the loaded plugin vector for the duration of fn — the plugin instances fn
// receives must not outlive this scope. Caller holds g_aot_mutex and the
// ScopedDllDir. fn: int(std::vector<CompilerPlugin>&).
template <typename Fn>
int WithLoadedPlugins(const char* plugin_dir, std::string& error, Fn&& fn) {
  const std::vector<litert::EnvironmentOptions::Option> environment_option_list{
      {litert::EnvironmentOptions::Tag::kMinLoggerSeverity,
       static_cast<int64_t>(MapLiteRtLogSeverity(g_min_log_severity))}};
  auto environment = litert::Environment::Create(
      litert::EnvironmentOptions(environment_option_list));
  if (!environment) {
    error = "LiteRtAot: Environment::Create failed: " +
            environment.Error().Message();
    return kLiteRtAotSetupError;
  }
  auto options = litert::Options::Create();
  if (!options) {
    error = "LiteRtAot: Options::Create failed";
    return kLiteRtAotSetupError;
  }
  auto qualcomm_options = options->GetQualcommOptions();
  if (qualcomm_options) {
    qualcomm_options->SetLogLevel(MapQualcommLogLevel(g_min_log_severity));
  }
  auto options_ptr = litert::internal::LiteRtOptionsPtrBuilder::Build(
      *options, environment->GetHolder());
  if (!options_ptr) {
    error = "LiteRtAot: options build failed: " + options_ptr.Error().Message();
    return kLiteRtAotSetupError;
  }
  LiteRtEnvironmentOptions environment_options = nullptr;
  if (LiteRtGetEnvironmentOptions(environment->GetHolder().handle,
                                  &environment_options) != kLiteRtStatusOk) {
    error = "LiteRtAot: LiteRtGetEnvironmentOptions failed";
    return kLiteRtAotSetupError;
  }

  const std::vector<absl::string_view> search_paths{plugin_dir};
  auto plugins = litert::internal::CompilerPlugin::LoadPlugins(
      search_paths, environment_options, options_ptr->get());
  if (!plugins) {
    error = std::string("LiteRtAot: plugin load failed in '") + plugin_dir +
            "': " + plugins.Error().Message();
    return kLiteRtAotPluginNotFound;
  }
  return fn(*plugins);
}

// Selects the plugin matching soc_manufacturer — EXACTLY one must match; an
// ambiguous directory is a setup defect, never a pick-the-first situation.
// out_plugin points into plugins and is valid for plugins' lifetime. Only
// SocManufacturer() is queried here (a static string): metadata that would
// initialize the QNN backend must wait until after the compile — see
// BuildManifestFromPlugin.
int SelectPlugin(std::vector<litert::internal::CompilerPlugin>& plugins,
                 const char* soc_manufacturer, const char* plugin_dir,
                 litert::internal::CompilerPlugin*& out_plugin,
                 std::string& error) {
  out_plugin = nullptr;

  for (litert::internal::CompilerPlugin& plugin : plugins) {
    if (plugin.SocManufacturer() != soc_manufacturer) {
      continue;
    }
    if (out_plugin) {
      error = std::string("LiteRtAot: multiple compiler plugins for "
                          "manufacturer '") +
              soc_manufacturer + "' in '" + plugin_dir +
              "'; refusing the ambiguity";
      return kLiteRtAotSetupError;
    }
    out_plugin = &plugin;
  }
  if (!out_plugin) {
    error = std::string("LiteRtAot: no compiler plugin for manufacturer '") +
            soc_manufacturer + "' in '" + plugin_dir + "'";
    return kLiteRtAotPluginNotFound;
  }
  return kLiteRtAotOk;
}

// The plugin's SocModels() mirrors its SoC table verbatim, including the
// sentinel row backing runtime SoC detection ("UNKNOWN_SDM", DspArch::NONE
// in soc_table.cc, pinned at index 0 by the plugin's own tests) — never a
// compilable target. Every supported-set view this ABI exposes excludes it;
// if a future table drops the row, the filter is a harmless no-op.
std::vector<std::string> SupportedSocModels(
    const litert::internal::CompilerPlugin& plugin) {
  std::vector<std::string> soc_models = plugin.SocModels();
  soc_models.erase(
      std::remove(soc_models.begin(), soc_models.end(), "UNKNOWN_SDM"),
      soc_models.end());
  return soc_models;
}

// Builds the manifest from a live plugin instance. Version-query failures are
// FATAL, never empty manifest fields — a manifest that merely looks
// unversioned would defeat its provenance purpose.
//
// ORDERING CONSTRAINT: on an instance that will compile, call this only
// AFTER PartitionModel/ApplyPluginWithPartition have run. A vendor plugin
// may create its compiler backend lazily: the compile path initializes it
// for the REQUESTED SoC, but SdkVersion() can initialize one pinned to the
// plugin's DEFAULT target — querying first silently retargets the compile.
int BuildManifestFromPlugin(litert::internal::CompilerPlugin& plugin,
                            ManifestPtr& out_manifest, std::string& error) {
  out_manifest.reset();

  const auto api_version = plugin.ApiVersion();
  if (!api_version) {
    error = "LiteRtAot: plugin API version query failed: " +
            api_version.Error().Message();
    return kLiteRtAotSetupError;
  }
  char api_text[64];
  std::snprintf(api_text, sizeof(api_text), "%d.%d.%d", api_version->major,
                api_version->minor, api_version->patch);

  const auto sdk_version = plugin.SdkVersion();
  if (!sdk_version) {
    error = "LiteRtAot: plugin SDK version query failed: " +
            sdk_version.Error().Message();
    return kLiteRtAotSetupError;
  }

  ManifestPtr manifest = AllocManifest(std::string(plugin.SocManufacturer()),
                                       api_text, *sdk_version,
                                       SupportedSocModels(plugin));
  if (!manifest) {
    error = "LiteRtAot: manifest allocation failed (out of memory or "
            "implausible plugin metadata)";
    return kLiteRtAotOutOfMemory;
  }
  out_manifest = std::move(manifest);
  return kLiteRtAotOk;
}

// The manifest query; runs inside LiteRtAot_GetPluginManifest's no-throw
// envelope with g_aot_mutex held.
int GetPluginManifestImpl(const char* soc_manufacturer_utf8,
                          const char* plugin_dir_utf8,
                          const LiteRtAotManifest** out_manifest,
                          char** out_error_utf8) {
  if (!out_manifest || !soc_manufacturer_utf8 || !*soc_manufacturer_utf8 ||
      !plugin_dir_utf8 || !*plugin_dir_utf8) {
    SetError(out_error_utf8, "LiteRtAot_GetPluginManifest: invalid arguments");
    return kLiteRtAotInvalidArgs;
  }

  std::string error;
  std::wstring canonical_dir;
  const int dir_status = ValidatePluginDir("LiteRtAot_GetPluginManifest",
                                           plugin_dir_utf8, canonical_dir,
                                           error);
  if (dir_status != kLiteRtAotOk) {
    SetError(out_error_utf8, error);
    return dir_status;
  }

  ManifestPtr manifest;
  int status = kLiteRtAotOk;
  {
    ScopedDllDir dll_dir(plugin_dir_utf8);
    if (dll_dir.Failed()) {
      SetError(out_error_utf8,
               std::string("LiteRtAot_GetPluginManifest: cannot set the DLL "
                           "search path to '") +
                   plugin_dir_utf8 +
                   "' (invalid UTF-8, or SetDllDirectoryW failed)");
      return kLiteRtAotSetupError;
    }
    status = WithLoadedPlugins(
        plugin_dir_utf8, error,
        [&](std::vector<litert::internal::CompilerPlugin>& plugins) {
          litert::internal::CompilerPlugin* plugin = nullptr;
          const int selected = SelectPlugin(plugins, soc_manufacturer_utf8,
                                            plugin_dir_utf8, plugin, error);
          if (selected != kLiteRtAotOk) {
            return selected;
          }
          // Query-only instance: SdkVersion's default-target backend side
          // effect is harmless here because nothing compiles on it.
          return BuildManifestFromPlugin(*plugin, manifest, error);
        });
    // Vendor objects are gone (WithLoadedPlugins scope); reinstate the
    // process search path CHECKED before reporting success.
    if (!dll_dir.Restore() && status == kLiteRtAotOk) {
      error = "LiteRtAot_GetPluginManifest: failed to restore the process "
              "DLL search path after the vendor operations";
      status = kLiteRtAotSetupError;
    }
  }
  if (status != kLiteRtAotOk) {
    SetError(out_error_utf8, error);
    return status;
  }
#if defined(_WIN32)
  g_pinned_plugin_dir = canonical_dir;  // first successful load pins the dir
#endif
  *out_manifest = manifest.release();
  return kLiteRtAotOk;
}

// The full compile flow; runs inside LiteRtAot_Compile's no-throw envelope
// with g_aot_mutex held.
int CompileImpl(const LiteRtAotCompileRequest* request, uint8_t** out_buf,
                size_t* out_len, const LiteRtAotManifest** out_manifest,
                char** out_error_utf8) {
  if (!request || !out_buf || !out_len) {
    SetError(out_error_utf8, "LiteRtAot_Compile: invalid arguments");
    return kLiteRtAotInvalidArgs;
  }
  if (request->struct_size != sizeof(LiteRtAotCompileRequest)) {
    SetError(out_error_utf8,
             "LiteRtAot_Compile: request struct_size mismatch (caller " +
                 std::to_string(request->struct_size) + ", DLL " +
                 std::to_string(sizeof(LiteRtAotCompileRequest)) +
                 "); rebuild the consumer against this DLL's LiteRtAot.h");
    return kLiteRtAotAbiMismatch;
  }
  if (!request->tflite || request->tflite_len == 0 ||
      !request->soc_manufacturer_utf8 || !*request->soc_manufacturer_utf8 ||
      !request->soc_model_utf8 || !*request->soc_model_utf8 ||
      !request->plugin_dir_utf8 || !*request->plugin_dir_utf8) {
    SetError(out_error_utf8, "LiteRtAot_Compile: invalid arguments");
    return kLiteRtAotInvalidArgs;
  }

  std::string error;
  std::wstring canonical_dir;
  const int dir_status = ValidatePluginDir("LiteRtAot_Compile",
                                           request->plugin_dir_utf8,
                                           canonical_dir, error);
  if (dir_status != kLiteRtAotOk) {
    SetError(out_error_utf8, error);
    return dir_status;
  }

  ManifestPtr manifest;
  BufferPtr output;
  size_t output_len = 0;
  int status = kLiteRtAotOk;
  {
    ScopedDllDir dll_dir(request->plugin_dir_utf8);
    if (dll_dir.Failed()) {
      SetError(out_error_utf8,
               std::string("LiteRtAot_Compile: cannot set the DLL search path "
                           "to '") +
                   request->plugin_dir_utf8 +
                   "' (invalid UTF-8, or SetDllDirectoryW failed)");
      return kLiteRtAotSetupError;
    }
    status = WithLoadedPlugins(
        request->plugin_dir_utf8, error,
        [&](std::vector<litert::internal::CompilerPlugin>& plugins) -> int {
          // 1. Select the vendor plugin. The SAME live instance compiles
          //    below and the manifest is captured from it AFTER the compile
          //    (step 6) — see BuildManifestFromPlugin's ordering constraint.
          litert::internal::CompilerPlugin* plugin = nullptr;
          const int selected = SelectPlugin(plugins,
                                            request->soc_manufacturer_utf8,
                                            request->plugin_dir_utf8, plugin,
                                            error);
          if (selected != kLiteRtAotOk) {
            return selected;
          }

          // 2. Enforce the requested-SoC invariant against the plugin's own
          //    capability list (cached at load, no backend init) before any
          //    target-sensitive operation — a plugin that ignores an unknown
          //    target would otherwise compile for its default.
          const std::vector<std::string> soc_models =
              SupportedSocModels(*plugin);
          if (std::find(soc_models.begin(), soc_models.end(),
                        request->soc_model_utf8) == soc_models.end()) {
            error = std::string("LiteRtAot_Compile: SoC '") +
                    request->soc_model_utf8 +
                    "' is not in the selected plugin's supported set";
            return kLiteRtAotCompileError;
          }

          // 3. Model straight from the caller's bytes — no temp file. The
          //    ABI requires the request to stay valid for the whole call,
          //    which satisfies CreateFromBuffer's buffer-lifetime rule.
          auto model = litert::Model::CreateFromBuffer(
              litert::BufferRef<uint8_t>(request->tflite,
                                         request->tflite_len));
          if (!model) {
            error = "LiteRtAot_Compile: model parse failed: " +
                    model.Error().Message();
            return kLiteRtAotCompileError;
          }
          auto& model_ref = *model->Get();

          // 4. internal::ApplyPlugin's phases, expanded so the empty
          //    partition case can be rejected: upstream
          //    CompilerPlugin::Compile returns a SUCCESS result with a null
          //    handle for a non-partitioned model, and the vendor's
          //    NumByteCodeModules dereferences it (access violation, not
          //    catchable here). The guard turns "no supported partitions"
          //    into a clean error.
          const absl::string_view target(request->soc_model_utf8);
          if (const auto compatibility =
                  plugin->CheckCompilerCompatibility(target);
              !compatibility) {
            error = "LiteRtAot_Compile: compiler compatibility check "
                    "failed: " +
                    compatibility.Error().Message();
            return kLiteRtAotCompileError;
          }
          if (const auto transformed = litert::internal::TransformModel(
                  *plugin, model_ref, target);
              !transformed) {
            error = "LiteRtAot_Compile: model transformation failed: " +
                    transformed.Error().Message();
            return kLiteRtAotCompileError;
          }
          auto partitions =
              litert::internal::PartitionModel(*plugin, model_ref, target);
          if (!partitions) {
            error = "LiteRtAot_Compile: model partitioning failed: " +
                    partitions.Error().Message();
            return kLiteRtAotCompileError;
          }
          const size_t dispatch_op_count = partitions->first.size();
          const size_t subgraph_count = partitions->second.Subgraphs().size();
          if (dispatch_op_count == 0 || subgraph_count == 0) {
            error = std::string("LiteRtAot_Compile: the '") +
                    request->soc_manufacturer_utf8 +
                    "' plugin selected no supported partitions in this "
                    "model; nothing to compile for the NPU";
            return kLiteRtAotCompileError;
          }
          // Upstream guards this correspondence only with a debug assert,
          // then indexes its bytecode mapping with plugin-provided indices —
          // check it in release builds instead of assuming it.
          if (dispatch_op_count != subgraph_count) {
            error = "LiteRtAot_Compile: inconsistent partition result (" +
                    std::to_string(dispatch_op_count) + " dispatch ops vs " +
                    std::to_string(subgraph_count) + " compiled subgraphs)";
            return kLiteRtAotCompileError;
          }
          if (const auto applied = litert::internal::ApplyPluginWithPartition(
                  *plugin, model_ref, std::move(*partitions), target);
              !applied) {
            error = "LiteRtAot_Compile: ApplyPluginWithPartition failed: " +
                    applied.Error().Message();
            return kLiteRtAotCompileError;
          }

          // 5. Serialize, then verify the EXACT bytes handed to the caller.
          auto serialized =
              litert::internal::SerializeModel(std::move(model_ref));
          if (!serialized) {
            error = "LiteRtAot_Compile: serialization failed: " +
                    serialized.Error().Message();
            return kLiteRtAotCompileError;
          }
          if (!litert::internal::VerifyFlatbuffer(serialized->Span())) {
            error = "LiteRtAot_Compile: serialized model failed flatbuffer "
                    "verification";
            return kLiteRtAotCompileError;
          }
          if (serialized->Size() == 0) {
            error = "LiteRtAot_Compile: empty output";
            return kLiteRtAotEmptyOutput;
          }

          // 6. Manifest from the instance that just compiled (its compiler
          //    backend now carries the requested SoC), built unconditionally
          //    so error classification does not depend on out_manifest.
          const int manifested = BuildManifestFromPlugin(*plugin, manifest,
                                                         error);
          if (manifested != kLiteRtAotOk) {
            return manifested;
          }

          // 7. Stage the output (freed by the caller via
          //    LiteRtAot_FreeBuffer); committed after cleanup below.
          output.reset(static_cast<uint8_t*>(std::malloc(serialized->Size())));
          if (!output) {
            error = "LiteRtAot_Compile: out of memory";
            return kLiteRtAotOutOfMemory;
          }
          std::memcpy(output.get(), serialized->Data(), serialized->Size());
          output_len = serialized->Size();
          return kLiteRtAotOk;
        });
    // Vendor objects are gone (WithLoadedPlugins scope); reinstate the
    // process search path CHECKED before reporting success.
    if (!dll_dir.Restore() && status == kLiteRtAotOk) {
      error = "LiteRtAot_Compile: failed to restore the process DLL search "
              "path after the vendor operations";
      status = kLiteRtAotSetupError;
    }
  }
  if (status != kLiteRtAotOk) {
    SetError(out_error_utf8, error);
    return status;
  }
#if defined(_WIN32)
  g_pinned_plugin_dir = canonical_dir;  // first successful load pins the dir
#endif
  // Commit only after every internal operation and cleanup step succeeded.
  *out_len = output_len;
  *out_buf = output.release();
  if (out_manifest) {
    *out_manifest = manifest.release();
  }
  return kLiteRtAotOk;
}

}  // namespace

extern "C" {

LITERT_AOT_API uint32_t LITERT_AOT_CALL LiteRtAot_GetAbiVersion(void) LITERT_AOT_NOEXCEPT {
  return LITERT_AOT_ABI_VERSION;
}

LITERT_AOT_API const char* LITERT_AOT_CALL LiteRtAot_GetVersion(void) LITERT_AOT_NOEXCEPT {
  return kWrapperVersion;
}

LITERT_AOT_API void LITERT_AOT_CALL LiteRtAot_SetMinLogSeverity(uint32_t min_severity) LITERT_AOT_NOEXCEPT {
  if (t_in_call) {
    return;  // reentrant vendor callback; taking g_aot_mutex would self-deadlock
  }
  std::lock_guard<std::mutex> lock(g_aot_mutex);
  g_min_log_severity = min_severity;
}

LITERT_AOT_API void LITERT_AOT_CALL LiteRtAot_FreeBuffer(uint8_t* buf) LITERT_AOT_NOEXCEPT {
  std::free(buf);
}

LITERT_AOT_API void LITERT_AOT_CALL LiteRtAot_FreeManifest(
    const LiteRtAotManifest* manifest) LITERT_AOT_NOEXCEPT {
  std::free(const_cast<LiteRtAotManifest*>(manifest));
}

LITERT_AOT_API void LITERT_AOT_CALL LiteRtAot_FreeString(char* str) LITERT_AOT_NOEXCEPT {
  std::free(str);
}

LITERT_AOT_API int LITERT_AOT_CALL LiteRtAot_GetPluginManifest(
    const char* soc_manufacturer_utf8, const char* plugin_dir_utf8,
    const LiteRtAotManifest** out_manifest, char** out_error_utf8) LITERT_AOT_NOEXCEPT {
  // Null every output before any validation: the contract promises NULL
  // outputs on every failure, including invalid-argument failures.
  if (out_manifest) {
    *out_manifest = nullptr;
  }
  if (out_error_utf8) {
    *out_error_utf8 = nullptr;
  }
  if (t_in_call) {
    SetErrorNoAlloc(out_error_utf8,
                    "LiteRtAot_GetPluginManifest: reentrant call from within "
                    "another LiteRtAot call; not supported",
                    nullptr);
    return kLiteRtAotInvalidArgs;
  }
  try {
    ScopedCallGuard call_guard;
    std::lock_guard<std::mutex> lock(g_aot_mutex);
    return GetPluginManifestImpl(soc_manufacturer_utf8, plugin_dir_utf8,
                                 out_manifest, out_error_utf8);
  } catch (const std::bad_alloc&) {
    SetErrorNoAlloc(out_error_utf8, "LiteRtAot_GetPluginManifest: out of memory",
                    nullptr);
    return kLiteRtAotOutOfMemory;
  } catch (const std::exception& e) {
    SetErrorNoAlloc(out_error_utf8, "LiteRtAot_GetPluginManifest: exception: ",
                    e.what());
    return kLiteRtAotException;
  } catch (...) {
    SetErrorNoAlloc(out_error_utf8,
                    "LiteRtAot_GetPluginManifest: unknown exception", nullptr);
    return kLiteRtAotException;
  }
}

LITERT_AOT_API int LITERT_AOT_CALL LiteRtAot_Compile(
    const LiteRtAotCompileRequest* request,
    uint8_t** out_buf, size_t* out_len,
    const LiteRtAotManifest** out_manifest,
    char** out_error_utf8) LITERT_AOT_NOEXCEPT {
  if (out_buf) {
    *out_buf = nullptr;
  }
  if (out_len) {
    *out_len = 0;
  }
  if (out_manifest) {
    *out_manifest = nullptr;
  }
  if (out_error_utf8) {
    *out_error_utf8 = nullptr;
  }
  if (t_in_call) {
    SetErrorNoAlloc(out_error_utf8,
                    "LiteRtAot_Compile: reentrant call from within another "
                    "LiteRtAot call; not supported",
                    nullptr);
    return kLiteRtAotInvalidArgs;
  }
  try {
    ScopedCallGuard call_guard;
    std::lock_guard<std::mutex> lock(g_aot_mutex);
    return CompileImpl(request, out_buf, out_len, out_manifest, out_error_utf8);
  } catch (const std::bad_alloc&) {
    SetErrorNoAlloc(out_error_utf8, "LiteRtAot_Compile: out of memory",
                    nullptr);
    return kLiteRtAotOutOfMemory;
  } catch (const std::exception& e) {
    SetErrorNoAlloc(out_error_utf8, "LiteRtAot_Compile: exception: ", e.what());
    return kLiteRtAotException;
  } catch (...) {
    SetErrorNoAlloc(out_error_utf8, "LiteRtAot_Compile: unknown exception",
                    nullptr);
    return kLiteRtAotException;
  }
}

}  // extern "C"
