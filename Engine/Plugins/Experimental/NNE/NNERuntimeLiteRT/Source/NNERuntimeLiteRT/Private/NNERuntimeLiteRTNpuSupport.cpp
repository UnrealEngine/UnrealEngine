// Copyright Epic Games, Inc. All Rights Reserved.

#include "NNERuntimeLiteRTNpuSupport.h"

#if WITH_NNE_RUNTIME_LITERT

#if WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID

#include "Android/AndroidApplication.h"
#include "Android/AndroidJavaEnv.h"
#include "Android/AndroidPlatformMisc.h"
#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "NNERuntimeLiteRTLog.h"
#include "NNERuntimeLiteRTNpuResolve.h"

#include <cerrno>
#include <cstdlib>
#include <dirent.h>
#include <jni.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <unistd.h>

namespace UE::NNERuntimeLiteRT::Private
{
	namespace FileSystemHelpers
	{
		// Raw POSIX throughout: these are absolute /data paths outside UE's deployment directory, which UE's Android
		// file layer filters (and refuses under ANDROID_DISALLOW_LOCAL_FILESYSTEM); UE also has no symlink API.

		// A symlink to a regular file counts (stat follows it).
		bool IsRegularFile(const FString& Path)
		{
			const auto PathUtf8 = StringCast<UTF8CHAR>(*Path);
			struct stat Stat = {};
			return stat((const char*)PathUtf8.Get(), &Stat) == 0 && S_ISREG(Stat.st_mode);
		}

		bool EnsureDirectory(const FString& Directory)
		{
			const auto DirectoryConversion = StringCast<UTF8CHAR>(*Directory);
			const char* DirectoryUtf8 = (const char*)DirectoryConversion.Get();
			if (mkdir(DirectoryUtf8, 0700) == 0)
			{
				return true;
			}
			if (errno != EEXIST)
			{
				return false;
			}
			// lstat: a symlink to a directory must not pass as the curation directory.
			struct stat Stat = {};
			return lstat(DirectoryUtf8, &Stat) == 0 && S_ISDIR(Stat.st_mode);
		}

		// Symlinks are unlinked as links, never followed: following one would delete the installed .so it targets.
		bool RemovePathRecursively(const FString& Path)
		{
			const auto PathConversion = StringCast<UTF8CHAR>(*Path);
			const char* PathUtf8 = (const char*)PathConversion.Get();

			struct stat RootStat = {};
			if (lstat(PathUtf8, &RootStat) != 0)
			{
				return errno == ENOENT;
			}
			if (!S_ISDIR(RootStat.st_mode))
			{
				return unlink(PathUtf8) == 0 || errno == ENOENT;
			}

			bool bRemoved = true;
			if (DIR* Handle = opendir(PathUtf8))
			{
				for (;;)
				{
					errno = 0;
					const dirent* Entry = readdir(Handle);
					if (!Entry)
					{
						bRemoved = bRemoved && errno == 0;
						break;
					}

					const FString Name((const UTF8CHAR*)Entry->d_name);
					if (Name == TEXT(".") || Name == TEXT(".."))
					{
						continue;
					}

					bRemoved = RemovePathRecursively(Path / Name) && bRemoved;
				}

				closedir(Handle);
			}
			else
			{
				bRemoved = false;
			}

			return (rmdir(PathUtf8) == 0 || errno == ENOENT) && bRemoved;
		}

		// Non-recursive: every directory scanned here is flat.
		TArray<FString> ListSharedLibraries(const FString& Directory, const TCHAR* Prefix)
		{
			TArray<FString> Result;
			const auto DirectoryUtf8 = StringCast<UTF8CHAR>(*Directory);
			DIR* Handle = opendir((const char*)DirectoryUtf8.Get());
			if (!Handle)
			{
				return Result;
			}
			while (const dirent* Entry = readdir(Handle))
			{
				const FString Name((const UTF8CHAR*)Entry->d_name);
				if (Name.StartsWith(Prefix) && Name.EndsWith(TEXT(".so")) && IsRegularFile(Directory / Name))
				{
					Result.Add(Name);
				}
			}
			closedir(Handle);
			return Result;
		}

		bool IsLibraryPresent(const FString& Directory, const TCHAR* LibraryName)
		{
			return IsRegularFile(Directory / LibraryName);
		}

		// Symlink only, no copy fallback: the loaded ELF stays the installed read-only library.
		bool ExposeShim(const FString& NativeLibraryDir, const FString& Leaf, const TCHAR* LibraryName)
		{
			const FString Source = NativeLibraryDir / LibraryName;
			const FString Destination = Leaf / LibraryName;
			const auto SourceConversion = StringCast<UTF8CHAR>(*Source);
			const auto DestinationConversion = StringCast<UTF8CHAR>(*Destination);
			if (symlink((const char*)SourceConversion.Get(), (const char*)DestinationConversion.Get()) == 0)
			{
				return true;
			}
			UE_LOGF(LogNNERuntimeLiteRT, Warning, "NPU shim: symlink '%ls' -> '%ls' failed (errno=%d)", *Destination, *Source, errno);
			return false;
		}

	} // namespace FileSystemHelpers

	namespace NpuSupportHelpers
	{
		// Empty if the property does not exist.
		FString ReadSystemProperty(const char* Name)
		{
			const prop_info* Property = __system_property_find(Name);
			if (!Property)
			{
				return FString();
			}

			auto ReadValue = [](void* Cookie, const char*, const char* Value, uint32_t)
			{
				*static_cast<FString*>(Cookie) = FString((const UTF8CHAR*)Value);
			};

			FString Result;
			__system_property_read_callback(Property, ReadValue, &Result);

			return Result;
		}

		// ro.soc.manufacturer ("QTI") is the API 31 signal; ro.hardware ("qcom") covers OEMs that populate it loosely.
		// Any positive signal qualifies.
		bool IsQualcommSoc()
		{
			const FString SocManufacturer = ReadSystemProperty("ro.soc.manufacturer").TrimStartAndEnd();
			if (SocManufacturer.Equals(TEXT("QTI"), ESearchCase::IgnoreCase) ||
				SocManufacturer.Contains(TEXT("Qualcomm"), ESearchCase::IgnoreCase))
			{
				return true;
			}
			return ReadSystemProperty("ro.hardware").Contains(TEXT("qcom"), ESearchCase::IgnoreCase);
		}

		// The getters are injected into GameActivity by NNERuntimeLiteRT_UPL.xml (UE exposes no native accessor for
		// these paths). Must run on a JVM-attached thread. Empty on any JNI failure.
		FString CallActivityStringMethod(const char* MethodName)
		{
			JNIEnv* JavaEnv = FAndroidApplication::GetJavaEnv();
			jobject Activity = FAndroidApplication::GetGameActivityThis();
			if (!JavaEnv || !Activity)
			{
				return FString();
			}

			jclass ActivityClass = JavaEnv->GetObjectClass(Activity);
			jmethodID Method = ActivityClass
				? JavaEnv->GetMethodID(ActivityClass, MethodName, "()Ljava/lang/String;")
				: nullptr;

			FString Result;
			if (Method)
			{
				jstring Value = static_cast<jstring>(JavaEnv->CallObjectMethod(Activity, Method));
				if (JavaEnv->ExceptionCheck())
				{
					JavaEnv->ExceptionClear();
				}
				else
				{
					Result = FJavaHelper::FStringFromLocalRef(JavaEnv, Value);
				}
			}
			else if (JavaEnv->ExceptionCheck())
			{
				JavaEnv->ExceptionClear();
			}

			if (ActivityClass)
			{
				JavaEnv->DeleteLocalRef(ActivityClass);
			}
			return Result;
		}

		FString GetNativeLibraryDir()
		{
			return CallActivityStringMethod("AndroidThunkJava_GetNativeLibraryDir");
		}

		FString GetCodeCacheDir()
		{
			return CallActivityStringMethod("AndroidThunkJava_GetCodeCacheDir");
		}

#if !UE_BUILD_SHIPPING
		void LogDeviceIdentity()
		{
			UE_LOGF(LogNNERuntimeLiteRT, Display, "NPU device probe - device: make='%ls' model='%ls' product='%ls'",
				*FAndroidMisc::GetDeviceMake(), *FAndroidMisc::GetDeviceModel(), *FAndroidMisc::GetProductName());
			UE_LOGF(LogNNERuntimeLiteRT, Display, "NPU device probe - cpu: vendor='%ls' brand='%ls' chipset='%ls'",
				*FAndroidMisc::GetCPUVendor(), *FAndroidMisc::GetCPUBrand(), *FAndroidMisc::GetCPUChipset());
			UE_LOGF(LogNNERuntimeLiteRT, Display, "NPU device probe - gpu: primary='%ls' family='%ls'",
				*FAndroidMisc::GetPrimaryGPUBrand(), *FAndroidMisc::GetGPUFamily());
			UE_LOGF(LogNNERuntimeLiteRT, Display, "NPU device probe - props: ro.soc.manufacturer='%ls' ro.soc.model='%ls' ro.board.platform='%ls' ro.hardware='%ls' ro.product.board='%ls'",
				*ReadSystemProperty("ro.soc.manufacturer"), *ReadSystemProperty("ro.soc.model"),
				*ReadSystemProperty("ro.board.platform"), *ReadSystemProperty("ro.hardware"),
				*ReadSystemProperty("ro.product.board"));
		}
#endif // !UE_BUILD_SHIPPING

		// Shim filenames curated into the dispatch directory. The vendor runtime libraries (QNN runtime, DSP skel) are
		// not curated; they stay in nativeLibraryDir and the shim dlopens them through the app linker namespace.
		struct FNpuVendor
		{
			const TCHAR* Name; // also the leaf subdirectory name
			const TCHAR* DispatchLibrary; // required for any NPU use
			const TCHAR* CompilerPluginLibrary; // JIT compiler set, optional
			const TCHAR* JitPrepareLibrary; // JIT compiler set, optional
			const char* DspLibraryPathEnvironmentVariable; // searched by the vendor's DSP-side loader; null if none
		};

		static const FNpuVendor GQualcommVendor =
		{
			TEXT("Qualcomm"),
			TEXT("libLiteRtDispatch_Qualcomm.so"),
			TEXT("libLiteRtCompilerPlugin_Qualcomm.so"),
			TEXT("libQnnHtpPrepare.so"),
			"ADSP_LIBRARY_PATH" // the cDSP loads the Hexagon skel through this, not the host linker
		};

		const FNpuVendor* ResolveActiveVendor()
		{
			if (IsQualcommSoc())
			{
				return &GQualcommVendor;
			}
			return nullptr;
		}

		// Fall back to the flat nativeLibraryDir only where LiteRT's pick there is unambiguous; otherwise disable NPU
		// rather than let it load an arbitrary vendor's shim.
		TOptional<FNpuDispatchSetup> FallBackOrDisableNpu(const FNpuVendor& Vendor, const FString& NativeLibraryDir, const TCHAR* Reason)
		{
			using namespace FileSystemHelpers;

			const TArray<FString> Dispatch = ListSharedLibraries(NativeLibraryDir, TEXT("libLiteRtDispatch"));
			const bool bDispatchUnambiguous = Dispatch.Num() == 1 && Dispatch[0] == Vendor.DispatchLibrary;
			const TArray<FString> Plugins = ListSharedLibraries(NativeLibraryDir, TEXT("libLiteRtCompilerPlugin"));
			const bool bPluginMatches = Plugins.Num() == 1 && Plugins[0] == Vendor.CompilerPluginLibrary;
			const bool bPluginUnambiguous = Plugins.Num() == 0 || bPluginMatches;

			if (bDispatchUnambiguous && bPluginUnambiguous)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Warning, "NPU dispatch curation failed (%ls); using single-vendor nativeLibraryDir '%ls'", Reason, *NativeLibraryDir);
				const bool bJitCompilerPresent = bPluginMatches && IsLibraryPresent(NativeLibraryDir, Vendor.JitPrepareLibrary);
				return FNpuDispatchSetup{ NativeLibraryDir, bJitCompilerPresent };
			}

			UE_LOGF(LogNNERuntimeLiteRT, Warning, "NPU disabled: dispatch curation failed (%ls) and nativeLibraryDir holds multiple vendor libraries", Reason);
			return {};
		}

	} // namespace NpuSupportHelpers

	FString GetDeviceSocModel()
	{
		using namespace NpuSupportHelpers;

		const FString SocModel = ReadSystemProperty("ro.soc.model");
		const FString VendorSocModel = ReadSystemProperty("ro.vendor.soc.model");

		UE_LOGF(LogNNERuntimeLiteRT, Display,
			"NPU SoC probe: ro.soc.model='%ls' ro.vendor.soc.model='%ls' ro.board.platform='%ls' ro.product.board='%ls'",
			*SocModel, *VendorSocModel, *ReadSystemProperty("ro.board.platform"), *ReadSystemProperty("ro.product.board"));

		const FString Candidates[] = { SocModel, VendorSocModel };
		const FString Resolved = ReconcileDeviceSoc(TConstArrayView<FString>(Candidates, UE_ARRAY_COUNT(Candidates)));

		UE_LOGF(LogNNERuntimeLiteRT, Display, "NPU SoC probe: canonical soc='%ls'%ls",
			*Resolved, Resolved.IsEmpty() ? TEXT(" (unresolved; AOT variants will not match)") : TEXT(""));

		return Resolved;
	}

	TOptional<FNpuDispatchSetup> PrepareNpuDispatchDirectory()
	{
		using namespace FileSystemHelpers;
		using namespace NpuSupportHelpers;

#if !UE_BUILD_SHIPPING
		LogDeviceIdentity();
#endif

		const FNpuVendor* Vendor = ResolveActiveVendor();
		if (!Vendor)
		{
			UE_LOGF(LogNNERuntimeLiteRT, Display, "NPU not enabled: no supported NPU vendor for this SoC (manufacturer='%ls', model='%ls', hardware='%ls')",
				*ReadSystemProperty("ro.soc.manufacturer"), *ReadSystemProperty("ro.soc.model"), *ReadSystemProperty("ro.hardware"));
			return {};
		}

		const FString NativeLibraryDir = GetNativeLibraryDir();
		if (NativeLibraryDir.IsEmpty())
		{
			UE_LOGF(LogNNERuntimeLiteRT, Display, "NPU not enabled (%ls): could not resolve nativeLibraryDir", Vendor->Name);
			return {};
		}

		// Only the dispatch shim is required; without the JIT compiler set the deployment is AOT-only.
		if (!IsLibraryPresent(NativeLibraryDir, Vendor->DispatchLibrary))
		{
			UE_LOGF(LogNNERuntimeLiteRT, Display, "NPU not enabled (%ls): vendor libraries not found in nativeLibraryDir '%ls'", Vendor->Name, *NativeLibraryDir);
			return {};
		}
		const bool bJitCompilerPresent = IsLibraryPresent(NativeLibraryDir, Vendor->CompilerPluginLibrary)
			&& IsLibraryPresent(NativeLibraryDir, Vendor->JitPrepareLibrary);

		// The DSP-side loader finds the accelerator libraries via this variable; set before any NPU-enabled return.
		if (Vendor->DspLibraryPathEnvironmentVariable)
		{
			const auto NativeLibraryDirUtf8 = StringCast<UTF8CHAR>(*NativeLibraryDir);
			setenv(Vendor->DspLibraryPathEnvironmentVariable, (const char*)NativeLibraryDirUtf8.Get(), /*overwrite=*/1);
		}

		// LiteRT loads the first dispatch library its glob finds, so a multi-vendor directory is non-deterministic.
		// Curate a single-vendor directory in codeCacheDir, which is exec-capable (external storage is noexec).
		const FString CodeCacheDir = GetCodeCacheDir();
		if (CodeCacheDir.IsEmpty())
		{
			return FallBackOrDisableNpu(*Vendor, NativeLibraryDir, TEXT("could not resolve codeCacheDir"));
		}

		// Recreate the leaf every launch so only this launch's shims exist. Fail closed on a partial wipe: LiteRT's
		// dispatch scan is recursive and would find a stranded nested library.
		const FString Leaf = CodeCacheDir / TEXT("NNERuntimeLiteRT") / TEXT("Npu") / Vendor->Name;
		if (!RemovePathRecursively(Leaf))
		{
			return FallBackOrDisableNpu(*Vendor, NativeLibraryDir, TEXT("could not reset the leaf directory"));
		}
		if (!EnsureDirectory(CodeCacheDir / TEXT("NNERuntimeLiteRT")) ||
			!EnsureDirectory(CodeCacheDir / TEXT("NNERuntimeLiteRT") / TEXT("Npu")) ||
			!EnsureDirectory(Leaf))
		{
			return FallBackOrDisableNpu(*Vendor, NativeLibraryDir, TEXT("could not create the leaf directory"));
		}

		bool bExposed = ExposeShim(NativeLibraryDir, Leaf, Vendor->DispatchLibrary);
		if (bExposed && bJitCompilerPresent)
		{
			bExposed = ExposeShim(NativeLibraryDir, Leaf, Vendor->CompilerPluginLibrary);
		}
		if (!bExposed)
		{
			return FallBackOrDisableNpu(*Vendor, NativeLibraryDir, TEXT("could not expose the vendor shims"));
		}

		UE_LOGF(LogNNERuntimeLiteRT, Display, "NPU enabled (%ls): curated dispatch directory '%ls' (JIT compiler %ls); vendor runtime in '%ls'",
			Vendor->Name, *Leaf, bJitCompilerPresent ? TEXT("present") : TEXT("absent - AOT only"), *NativeLibraryDir);
		return FNpuDispatchSetup{ Leaf, bJitCompilerPresent };
	}
}

#else // WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID

namespace UE::NNERuntimeLiteRT::Private
{
	TOptional<FNpuDispatchSetup> PrepareNpuDispatchDirectory()
	{
		return {};
	}

	// Empty: the resolver treats an unknown SoC as no match.
	FString GetDeviceSocModel()
	{
		return FString();
	}
}

#endif // WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID

#endif // WITH_NNE_RUNTIME_LITERT
