// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNERuntimeLiteRTAotCompiler.h"

#if WITH_NNE_LITERT_AOT_HOST

#include "Containers/StringConv.h"
#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

#include "Interfaces/IPluginManager.h"
#include "LiteRtAot.h"
#include "NNERuntimeLiteRTLog.h"
#include "NNERuntimeLiteRTModelData.h"
#include "NNERuntimeLiteRTNpuVendor.h"

#if PLATFORM_WINDOWS
struct HINSTANCE__;
#endif // PLATFORM_WINDOWS

namespace UE::NNERuntimeLiteRT::Private
{
#if PLATFORM_WINDOWS
	// GetModuleHandleW/GetModuleFileNameW without pulling in windows.h: UE's
	// Windows wrappers undef TRUE/FALSE for the rest of the unity chunk, which
	// breaks vendored LiteRT headers compiled in sibling TUs. Same trick as
	// MinimalWindowsApi.h's MSVC branch -- C linkage in a namespace maps to the
	// same imported symbols. The signatures must byte-match the real (STRICT)
	// libloaderapi.h declarations in case another TU in the chunk includes them;
	// clang-cl merges the declarations and enforces that match, MSVC just links.
	namespace WindowsModuleApi
	{
		extern "C" __declspec(dllimport) HINSTANCE__* __stdcall GetModuleHandleW(const WIDECHAR* ModuleName);
		extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameW(HINSTANCE__* Module, WIDECHAR* Filename, unsigned long Size);
	}
#endif // PLATFORM_WINDOWS

	namespace AotCompilerDetail
	{
		// C-ABI of LiteRtAot.dll (explicit-load; no link/import). decltype binds the pointer types to
		// the LiteRtAot.h declarations (signature drift = compile error) without ODR-using the
		// dllimport functions, so no import library is needed; the DLL/binary pairing is still
		// confirmed at runtime by the ABI handshake.
		using AbiVersionFn = decltype(&LiteRtAot_GetAbiVersion);
		using CompileFn = decltype(&LiteRtAot_Compile);
		using PluginManifestFn = decltype(&LiteRtAot_GetPluginManifest);
		using FreeBufferFn = decltype(&LiteRtAot_FreeBuffer);
		using FreeManifestFn = decltype(&LiteRtAot_FreeManifest);
		using FreeStringFn = decltype(&LiteRtAot_FreeString);
		using VersionFn = decltype(&LiteRtAot_GetVersion);
		using SetMinLogSeverityFn = decltype(&LiteRtAot_SetMinLogSeverity);

		// Serializes both DLL load and each wrapper call (QNN host compiler reentrancy not
		// assumed). Also load-bearing for path safety: the wrapper uses the
		// process-global SetDllDirectory during every compile, so DLL load and
		// every wrapper call must stay inside this lock -- do not shrink its scope.
		FCriticalSection GAotCriticalSection;

		// <plugin>/Binaries/ThirdParty/<ModuleName>/<host platform>; empty when the plugin is unresolved.
		FString ResolveHostBinariesDirectory(const FString& ModuleName)
		{
			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin("NNERuntimeLiteRT");
			if (!Plugin.IsValid())
			{
				return {};
			}
			const FString BaseDir = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir());
			return FPaths::Combine(BaseDir, TEXT("Binaries/ThirdParty"), ModuleName, FPlatformProcess::GetBinariesSubdirectory());
		}

		FString ResolveLiteRTAotDirectory()
		{
			return ResolveHostBinariesDirectory(TEXT("NNELiteRTAotHost"));
		}

		FString ResolveVendorAotDirectory(const FNpuVendorIdentity& Vendor)
		{
			return ResolveHostBinariesDirectory(FString::Printf(TEXT("NNELiteRTNpu%s"), Vendor.VendorTag));
		}

		// "LiteRt" -> LiteRt.dll on Windows, libLiteRt.so/.dylib on POSIX hosts.
		FString SharedLibraryFileName(const TCHAR* BaseName)
		{
			return FString::Printf(TEXT("%s%s.%s"), FPlatformProcess::GetModulePrefix(), BaseName, FPlatformProcess::GetModuleExtension());
		}

		// Host toolchain presence/health.
		enum class EAotToolchainStatus : uint8
		{
			FilesMissing,   // host DLLs not on disk (or their directories unresolved)
			LoadFailed,     // on disk but failed to load, resolve exports, or pass the ABI handshake
			Loaded
		};

		struct FLiteRTAotDll
		{
			// LiteRt.dll is preloaded before LiteRtAot.dll and both stay loaded for
			// process lifetime; declaration order matches that load order.
			void* LiteRTHandle = nullptr;
			void* Handle = nullptr;
			CompileFn Compile = nullptr;
			PluginManifestFn PluginManifest = nullptr;
			FreeBufferFn FreeBuffer = nullptr;
			FreeManifestFn FreeManifest = nullptr;
			FreeStringFn FreeString = nullptr;
			SetMinLogSeverityFn SetMinLogSeverity = nullptr;
			FString LiteRTDirectory;
			// The wrapper allows ONE plugin directory per process (see LiteRtAot.h). Pinned on the
			// first ATTEMPT, before crossing the ABI: return codes cannot prove that no vendor code
			// ran (kLiteRtAotPluginNotFound is selection failing AFTER plugins loaded), so a second
			// directory is refused host-side even when the first attempt failed.
			FString PinnedVendorDirectory;
			EAotToolchainStatus Status = EAotToolchainStatus::FilesMissing;
			FString StatusDetail;
			bool bTriedLoad = false;

			// Caller holds GAotCriticalSection. Loads once; a known-bad result is not retried per cook item.
			EAotToolchainStatus EnsureLoaded()
			{
				if (bTriedLoad)
				{
					return Status;
				}
				bTriedLoad = true;
				Status = LoadOnce(StatusDetail);
				if (Status != EAotToolchainStatus::Loaded)
				{
					UE_LOGF(LogNNERuntimeLiteRT, Warning, "%ls", *StatusDetail);
				}
				return Status;
			}

		private:
			EAotToolchainStatus LoadOnce(FString& OutDetail)
			{
				LiteRTDirectory = ResolveLiteRTAotDirectory();
				if (LiteRTDirectory.IsEmpty())
				{
					OutDetail = TEXT("AOT host library directory unresolved (plugin not found)");
					return EAotToolchainStatus::FilesMissing;
				}

				const FString LiteRTPath = FPaths::Combine(LiteRTDirectory, SharedLibraryFileName(TEXT("LiteRt")));
				const FString AotPath = FPaths::Combine(LiteRTDirectory, SharedLibraryFileName(TEXT("LiteRtAot")));
				if (!FPaths::FileExists(AotPath) || !FPaths::FileExists(LiteRTPath))
				{
					OutDetail = FString::Printf(TEXT("AOT host libraries not found: %s, %s"), *AotPath, *LiteRTPath);
					return EAotToolchainStatus::FilesMissing;
				}

#if PLATFORM_WINDOWS
				// The vendor compiler plugin imports LiteRt.dll by name and the loader
				// binds that against the already-loaded module list first. Fail fast if
				// a different LiteRt.dll won that race, then preload ours by absolute
				// path so the later in-compile plugin load binds to it. POSIX hosts will
				// need their own guard (dlopen binds by soname, not the module list).
				if (HINSTANCE__* ExistingLiteRT = WindowsModuleApi::GetModuleHandleW(TEXT("LiteRt.dll")))
				{
					WIDECHAR ExistingPath[4096] = { 0 };
					WindowsModuleApi::GetModuleFileNameW(ExistingLiteRT, ExistingPath, UE_ARRAY_COUNT(ExistingPath) - 1);
					if (!FPaths::IsSamePath(FPaths::ConvertRelativePathToFull(FString(ExistingPath)), LiteRTPath))
					{
						OutDetail = FString::Printf(TEXT("A different LiteRt.dll is already loaded (%s); refusing to AOT-compile against it (expected %s)"), ExistingPath, *LiteRTPath);
						return EAotToolchainStatus::LoadFailed;
					}
				}
#endif // PLATFORM_WINDOWS

				// Load and resolve into locals; commit to members only after every check passes, so
				// a failed load leaves no module pinned in the process and no partial state cached.
				FPlatformProcess::PushDllDirectory(*LiteRTDirectory);
				void* LocalLiteRTHandle = FPlatformProcess::GetDllHandle(*LiteRTPath);
				void* LocalAotHandle = LocalLiteRTHandle ? FPlatformProcess::GetDllHandle(*AotPath) : nullptr;
				FPlatformProcess::PopDllDirectory(*LiteRTDirectory);

				const auto FreeLoadedHandles = [&LocalLiteRTHandle, &LocalAotHandle]()
				{
					if (LocalAotHandle)
					{
						FPlatformProcess::FreeDllHandle(LocalAotHandle);
					}
					if (LocalLiteRTHandle)
					{
						FPlatformProcess::FreeDllHandle(LocalLiteRTHandle);
					}
				};

				if (!LocalLiteRTHandle)
				{
					OutDetail = FString::Printf(TEXT("Failed to preload the LiteRT host library: %s"), *LiteRTPath);
					return EAotToolchainStatus::LoadFailed;
				}
				if (!LocalAotHandle)
				{
					FreeLoadedHandles();
					OutDetail = FString::Printf(TEXT("Failed to load the LiteRtAot host library: %s"), *AotPath);
					return EAotToolchainStatus::LoadFailed;
				}

				// ABI version gate before any other export is used (the LiteRtAot.h handshake):
				// the DLL is a submitted binary rebuilt only by its pipeline, this consumer
				// rebuilds from source on every sync -- an ABI rev that changes a signature under
				// an unchanged export name must be refused here, never called. Struct layouts are
				// guarded per request (struct_size) and per manifest (ConvertAotManifest).
				const AbiVersionFn LocalAbiVersion = (AbiVersionFn)FPlatformProcess::GetDllExport(LocalAotHandle, TEXT("LiteRtAot_GetAbiVersion"));
				if (!LocalAbiVersion)
				{
					FreeLoadedHandles();
					OutDetail = FString::Printf(TEXT("LiteRtAot has no LiteRtAot_GetAbiVersion export; refusing: %s"), *AotPath);
					return EAotToolchainStatus::LoadFailed;
				}
				const uint32 DllAbiVersion = LocalAbiVersion();
				if (DllAbiVersion != LITERT_AOT_ABI_VERSION)
				{
					FreeLoadedHandles();
					OutDetail = FString::Printf(TEXT("LiteRtAot ABI version mismatch (library %u, module %u); refusing: %s"), DllAbiVersion, LITERT_AOT_ABI_VERSION, *AotPath);
					return EAotToolchainStatus::LoadFailed;
				}

				const CompileFn LocalCompile = (CompileFn)FPlatformProcess::GetDllExport(LocalAotHandle, TEXT("LiteRtAot_Compile"));
				const PluginManifestFn LocalPluginManifest = (PluginManifestFn)FPlatformProcess::GetDllExport(LocalAotHandle, TEXT("LiteRtAot_GetPluginManifest"));
				const FreeBufferFn LocalFreeBuffer = (FreeBufferFn)FPlatformProcess::GetDllExport(LocalAotHandle, TEXT("LiteRtAot_FreeBuffer"));
				const FreeManifestFn LocalFreeManifest = (FreeManifestFn)FPlatformProcess::GetDllExport(LocalAotHandle, TEXT("LiteRtAot_FreeManifest"));
				const FreeStringFn LocalFreeString = (FreeStringFn)FPlatformProcess::GetDllExport(LocalAotHandle, TEXT("LiteRtAot_FreeString"));
				const VersionFn LocalVersion = (VersionFn)FPlatformProcess::GetDllExport(LocalAotHandle, TEXT("LiteRtAot_GetVersion"));
				const SetMinLogSeverityFn LocalSetMinLogSeverity = (SetMinLogSeverityFn)FPlatformProcess::GetDllExport(LocalAotHandle, TEXT("LiteRtAot_SetMinLogSeverity"));
				if (!LocalCompile || !LocalPluginManifest || !LocalFreeBuffer || !LocalFreeManifest || !LocalFreeString || !LocalVersion || !LocalSetMinLogSeverity)
				{
					FreeLoadedHandles();
					OutDetail = FString::Printf(TEXT("LiteRtAot is missing required exports: %s"), *AotPath);
					return EAotToolchainStatus::LoadFailed;
				}

				LiteRTHandle = LocalLiteRTHandle;
				Handle = LocalAotHandle;
				Compile = LocalCompile;
				PluginManifest = LocalPluginManifest;
				FreeBuffer = LocalFreeBuffer;
				FreeManifest = LocalFreeManifest;
				FreeString = LocalFreeString;
				SetMinLogSeverity = LocalSetMinLogSeverity;

				// Vendor/toolchain chatter follows this log category: full at Verbose, warnings otherwise.
				SetMinLogSeverity(UE_LOG_ACTIVE(LogNNERuntimeLiteRT, Verbose) ? kLiteRtAotLogInfo : kLiteRtAotLogWarning);

				const char* VersionString = LocalVersion();
				UE_LOGF(LogNNERuntimeLiteRT, Display, "LiteRtAot host library loaded (%hs, abi=%u), aot dir=%ls, LiteRt=%ls",
					VersionString ? VersionString : "?", DllAbiVersion, *LiteRTDirectory, *LiteRTPath);
				return EAotToolchainStatus::Loaded;
			}
		};

		FLiteRTAotDll& Dll()
		{
			static FLiteRTAotDll Instance;
			return Instance;
		}

		// Caller holds GAotCriticalSection.
		FString ConsumeErrorString(char* ErrorUtf8)
		{
			if (!ErrorUtf8)
			{
				return FString(TEXT("(no error detail)"));
			}
			FString Result((const UTF8CHAR*)ErrorUtf8);
			Dll().FreeString(ErrorUtf8);
			return Result;
		}

		// Caller holds GAotCriticalSection. First attempt pins the process directory regardless
		// of the eventual result (see PinnedVendorDirectory).
		bool CheckAndPinVendorDirectory(const FString& VendorDirectory, FString& OutError)
		{
			if (Dll().PinnedVendorDirectory.IsEmpty())
			{
				Dll().PinnedVendorDirectory = VendorDirectory;
				return true;
			}
			if (!FPaths::IsSamePath(Dll().PinnedVendorDirectory, VendorDirectory))
			{
				OutError = FString::Printf(TEXT("the process is pinned to vendor host-tools directory %s (the wrapper allows one plugin directory per process); cannot use %s"),
					*Dll().PinnedVendorDirectory, *VendorDirectory);
				return false;
			}
			return true;
		}

		bool ValidateAotAbiHandshake(uint32 DllAbiVersion, uint64 DllManifestStructSize, FString& OutError)
		{
			OutError.Reset();
			if (DllAbiVersion != LITERT_AOT_ABI_VERSION)
			{
				OutError = FString::Printf(TEXT("LiteRtAot ABI version mismatch: DLL %u, module %u"), DllAbiVersion, LITERT_AOT_ABI_VERSION);
				return false;
			}
			if (DllManifestStructSize != sizeof(LiteRtAotManifest))
			{
				OutError = FString::Printf(TEXT("LiteRtAot manifest struct size mismatch: DLL %llu, module %llu"),
					(unsigned long long)DllManifestStructSize, (unsigned long long)sizeof(LiteRtAotManifest));
				return false;
			}
			return true;
		}

		bool ConvertAotManifest(const LiteRtAotManifest* Manifest, FAotToolchainManifest& Out, FString& OutError)
		{
			OutError.Reset();
			if (!Manifest)
			{
				OutError = TEXT("wrapper returned success without a manifest");
				return false;
			}
			if (!ValidateAotAbiHandshake(Manifest->abi_version, Manifest->struct_size, OutError))
			{
				return false;
			}
			// The contract sets every string on success; a violation is a wrapper defect the cook
			// must survive as an error, not a crash.
			if (!Manifest->wrapper_version || !Manifest->litert_version || !Manifest->soc_manufacturer
				|| !Manifest->plugin_api_version || !Manifest->plugin_sdk_version)
			{
				OutError = TEXT("manifest has a null required string");
				return false;
			}
			if (Manifest->soc_model_count > 0 && !Manifest->soc_models)
			{
				OutError = TEXT("manifest soc_models is null");
				return false;
			}
			if (Manifest->soc_model_count > LITERT_AOT_MAX_MANIFEST_SOC_MODELS)
			{
				OutError = FString::Printf(TEXT("manifest soc_model_count %" UINT64_FMT " exceeds the contract cap %" UINT64_FMT),
					(uint64)Manifest->soc_model_count, (uint64)LITERT_AOT_MAX_MANIFEST_SOC_MODELS);
				return false;
			}

			// Fill a local and commit on success only, so a failed conversion never leaves Out partial.
			FAotToolchainManifest Converted;
			Converted.WrapperVersion = FString((const UTF8CHAR*)Manifest->wrapper_version);
			Converted.LiteRTVersion = FString((const UTF8CHAR*)Manifest->litert_version);
			Converted.SocManufacturer = FString((const UTF8CHAR*)Manifest->soc_manufacturer);
			Converted.PluginApiVersion = FString((const UTF8CHAR*)Manifest->plugin_api_version);
			Converted.PluginSdkVersion = FString((const UTF8CHAR*)Manifest->plugin_sdk_version);
			Converted.SocModels.Reset(static_cast<int32>(Manifest->soc_model_count));
			for (size_t Index = 0; Index < Manifest->soc_model_count; ++Index)
			{
				if (!Manifest->soc_models[Index])
				{
					OutError = FString::Printf(TEXT("manifest soc_models[%" UINT64_FMT "] is null"), (uint64)Index);
					return false;
				}
				Converted.SocModels.Add(FString((const UTF8CHAR*)Manifest->soc_models[Index]));
			}
			Converted.SocModels = CanonicalizeSocModels(Converted.SocModels);   // canonical at the source, like the INI list
			Out = MoveTemp(Converted);
			return true;
		}
	}

	bool GetAotToolchainManifest(const FNpuVendorIdentity& Vendor, FAotToolchainManifest& OutManifest, FString& OutError)
	{
		using namespace AotCompilerDetail;

		OutManifest = FAotToolchainManifest();
		OutError.Reset();

		const FString VendorDirectory = ResolveVendorAotDirectory(Vendor);
		if (VendorDirectory.IsEmpty())
		{
			OutError = FString::Printf(TEXT("vendor host-tools directory unresolved for %s"), Vendor.VendorTag);
			return false;
		}

		FScopeLock Lock(&GAotCriticalSection);
		if (Dll().EnsureLoaded() != EAotToolchainStatus::Loaded)
		{
			OutError = FString::Printf(TEXT("LiteRtAot host library unavailable: %s"), *Dll().StatusDetail);
			return false;
		}
		if (!CheckAndPinVendorDirectory(VendorDirectory, OutError))
		{
			return false;
		}

		const auto ManufacturerUtf8 = StringCast<UTF8CHAR>(Vendor.ManufacturerTag);
		const auto DirUtf8 = StringCast<UTF8CHAR>(*VendorDirectory);

		const LiteRtAotManifest* Manifest = nullptr;
		char* ErrorUtf8 = nullptr;

		const int Rc = Dll().PluginManifest((const char*)ManufacturerUtf8.Get(), (const char*)DirUtf8.Get(), &Manifest, &ErrorUtf8);

		if (Rc != 0)
		{
			OutError = FString::Printf(TEXT("LiteRtAot_GetPluginManifest rc=%d: %s"), Rc, *ConsumeErrorString(ErrorUtf8));
			Dll().FreeManifest(Manifest);
			return false;
		}
		Dll().FreeString(ErrorUtf8);   // null on success per contract; freed unconditionally

		const bool bConverted = ConvertAotManifest(Manifest, OutManifest, OutError);
		Dll().FreeManifest(Manifest);
		if (!bConverted)
		{
			return false;
		}
		if (!OutManifest.SocManufacturer.Equals(Vendor.ManufacturerTag, ESearchCase::CaseSensitive))
		{
			OutError = FString::Printf(TEXT("toolchain manifest reports manufacturer '%s', expected '%s'"), *OutManifest.SocManufacturer, Vendor.ManufacturerTag);
			OutManifest = FAotToolchainManifest();
			return false;
		}
		return true;
	}

	bool CompileTfliteForNpu(TConstArrayView64<uint8> InTflite, const FNpuVendorIdentity& Vendor, const FString& SocModel, TArray64<uint8>& OutAot, FAotToolchainManifest* OutToolchain, FString& OutError)
	{
		using namespace AotCompilerDetail;

		OutError.Reset();
		OutAot.Reset();
		if (OutToolchain)
		{
			*OutToolchain = FAotToolchainManifest();
		}
		if (InTflite.Num() == 0 || SocModel.IsEmpty())
		{
			OutError = TEXT("invalid arguments");
			return false;
		}

		const FString VendorDirectory = ResolveVendorAotDirectory(Vendor);
		if (VendorDirectory.IsEmpty())
		{
			OutError = FString::Printf(TEXT("vendor host-tools directory unresolved for %s"), Vendor.VendorTag);
			return false;
		}

		FScopeLock Lock(&GAotCriticalSection);
		if (Dll().EnsureLoaded() != EAotToolchainStatus::Loaded)
		{
			OutError = FString::Printf(TEXT("LiteRtAot host library unavailable: %s"), *Dll().StatusDetail);
			return false;
		}
		if (!CheckAndPinVendorDirectory(VendorDirectory, OutError))
		{
			return false;
		}

		// The vendor directory (resolved per vendor) is the wrapper's single DLL-search dir
		// for the in-compile dlopen chain (compiler plugin + vendor host libraries); the
		// wrapper installs and restores it itself, so the host must not push it -- a host
		// push would become the wrapper's capture-and-restore target. The plugin's LiteRt
		// import binds to the module preloaded in EnsureLoaded.
		const auto ManufacturerUtf8 = StringCast<UTF8CHAR>(Vendor.ManufacturerTag);
		const auto SocUtf8 = StringCast<UTF8CHAR>(*SocModel);
		const auto DirUtf8 = StringCast<UTF8CHAR>(*VendorDirectory);

		LiteRtAotCompileRequest Request = {};
		Request.struct_size = sizeof(LiteRtAotCompileRequest);
		Request.tflite = InTflite.GetData();
		Request.tflite_len = (size_t)InTflite.Num();
		Request.soc_manufacturer_utf8 = (const char*)ManufacturerUtf8.Get();
		Request.soc_model_utf8 = (const char*)SocUtf8.Get();
		Request.plugin_dir_utf8 = (const char*)DirUtf8.Get();

		uint8* Buf = nullptr;
		size_t Len = 0;
		const LiteRtAotManifest* Manifest = nullptr;
		char* ErrorUtf8 = nullptr;

		const int Rc = Dll().Compile(&Request, &Buf, &Len, &Manifest, &ErrorUtf8);

		if (Rc != 0 || !Buf || Len == 0)
		{
			OutError = FString::Printf(TEXT("LiteRtAot_Compile rc=%d: %s"), Rc, *ConsumeErrorString(ErrorUtf8));
			if (Buf) { Dll().FreeBuffer(Buf); }
			Dll().FreeManifest(Manifest);
			return false;
		}
		Dll().FreeString(ErrorUtf8);   // null on success per contract; freed unconditionally
		if (Len > static_cast<size_t>(MAX_int64))
		{
			OutError = TEXT("LiteRtAot_Compile returned an unrepresentable output length");
			Dll().FreeBuffer(Buf);
			Dll().FreeManifest(Manifest);
			return false;
		}

		// The toolchain identity is validated on every compile (not only when the caller wants a
		// copy) and bound to the requested vendor and SoC; a mismatch indicates a stale or
		// substituted library. Fail closed: a variant whose identity can't be trusted must not be
		// stored.
		FAotToolchainManifest Converted;
		if (!ConvertAotManifest(Manifest, Converted, OutError))
		{
			Dll().FreeBuffer(Buf);
			Dll().FreeManifest(Manifest);
			return false;
		}
		if (!Converted.SocManufacturer.Equals(Vendor.ManufacturerTag, ESearchCase::CaseSensitive))
		{
			OutError = FString::Printf(TEXT("toolchain manifest reports manufacturer '%s', expected '%s'"), *Converted.SocManufacturer, Vendor.ManufacturerTag);
			Dll().FreeBuffer(Buf);
			Dll().FreeManifest(Manifest);
			return false;
		}
		const bool bSocListed = Converted.SocModels.ContainsByPredicate([&SocModel](const FString& Candidate)
		{
			return Candidate.Equals(SocModel, ESearchCase::CaseSensitive);
		});
		if (!bSocListed)
		{
			OutError = FString::Printf(TEXT("toolchain manifest for %s does not list the requested SoC %s"), Vendor.ManufacturerTag, *SocModel);
			Dll().FreeBuffer(Buf);
			Dll().FreeManifest(Manifest);
			return false;
		}

		OutAot.Append(Buf, (int64)Len);
		Dll().FreeBuffer(Buf);
		Dll().FreeManifest(Manifest);
		if (OutToolchain)
		{
			*OutToolchain = MoveTemp(Converted);
		}
		return true;
	}
}

#endif // WITH_NNE_LITERT_AOT_HOST
