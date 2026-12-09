// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNERuntimeLiteRTNpuSupport.h"

#if WITH_NNE_RUNTIME_LITERT

#if WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID

#include "Android/AndroidApplication.h"
#include "Android/AndroidJavaEnv.h"
#include "Android/AndroidPlatformFile.h"
#include "Android/AndroidPlatformMisc.h"
#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "NNERuntimeLiteRTLog.h"
#if WITH_NNE_LITERT_NPU_QUALCOMM
#include "NNERuntimeLiteRTNpuQualcomm.h"
#endif
#include "NNERuntimeLiteRTNpuResolve.h"
#include "NNERuntimeLiteRTNpuVendor.h"

#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <jni.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <unistd.h>

namespace UE::NNERuntimeLiteRT::Private
{
	namespace NpuSupportHelpers
	{
		// UE has no native accessor for codeCacheDir, hence the UPL getter; a Java exception is logged to logcat and cleared.
		FString GetCodeCacheDir()
		{
			JNIEnv* JavaEnv = FAndroidApplication::GetJavaEnv();
			jobject Activity = FAndroidApplication::GetGameActivityThis();
			if (!Activity)
			{
				return FString();
			}

			jclass ActivityClass = JavaEnv->GetObjectClass(Activity);
			jmethodID Method = JavaEnv->GetMethodID(ActivityClass, "AndroidThunkJava_GetCodeCacheDir", "()Ljava/lang/String;");

			FString Result;
			if (Method)
			{
				jstring Value = static_cast<jstring>(JavaEnv->CallObjectMethod(Activity, Method));
				if (JavaEnv->ExceptionCheck())
				{
					JavaEnv->ExceptionDescribe();
					JavaEnv->ExceptionClear();
				}
				else
				{
					Result = FJavaHelper::FStringFromLocalRef(JavaEnv, Value);
				}
			}
			else if (JavaEnv->ExceptionCheck())
			{
				JavaEnv->ExceptionDescribe();
				JavaEnv->ExceptionClear();
			}

			JavaEnv->DeleteLocalRef(ActivityClass);
			return Result;
		}

		// The engine hands out the Java AssetManager; the NDK turns it into the native handle (AndroidJNI.cpp does the same).
		AAssetManager* GetAssetManager()
		{
			JNIEnv* JavaEnv = FAndroidApplication::GetJavaEnv();
			jobject JavaAssetManager = IAndroidPlatformFile::GetPlatformPhysical().GetAssetManager();
			return JavaAssetManager ? AAssetManager_fromJava(JavaEnv, JavaAssetManager) : nullptr;
		}

		bool AssetExists(AAssetManager& Manager, const FString& AssetPath)
		{
			const auto AssetUtf8 = StringCast<UTF8CHAR>(*AssetPath);
			AAsset* Asset = AAssetManager_open(&Manager, (const char*)AssetUtf8.Get(), AASSET_MODE_UNKNOWN);
			if (!Asset)
			{
				return false;
			}
			AAsset_close(Asset);
			return true;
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

		FString GetDeviceSocModel()
		{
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

		// One branch per compiled-in vendor.
		const FNpuVendor* ResolveActiveVendor()
		{
#if WITH_NNE_LITERT_NPU_QUALCOMM
			if (IsQualcommSoc())
			{
				return &GQualcommVendor;
			}
#endif
			return nullptr;
		}

	} // namespace NpuSupportHelpers

	// Raw POSIX: FAndroidPlatformFile refuses these app-private paths under ANDROID_DISALLOW_LOCAL_FILESYSTEM, and its
	// asset lookup prefers deployment-directory files, so staged code is read from the APK directly.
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

	bool EnsureDirectory(const FString& Directory, FString& OutError)
	{
		const auto DirectoryUtf8 = StringCast<UTF8CHAR>(*Directory);
		if (mkdir((const char*)DirectoryUtf8.Get(), 0700) == 0 || errno == EEXIST)
		{
			return true;
		}
		OutError = FString::Printf(TEXT("mkdir '%s': %hs"), *Directory, strerror(errno));
		return false;
	}

	bool CopyAssetToFile(AAssetManager& Manager, const FString& AssetPath, const FString& DestinationPath, FString& OutError)
	{
		const auto AssetUtf8 = StringCast<UTF8CHAR>(*AssetPath);
		const auto DestinationUtf8 = StringCast<UTF8CHAR>(*DestinationPath);

		AAsset* Asset = AAssetManager_open(&Manager, (const char*)AssetUtf8.Get(), AASSET_MODE_STREAMING);
		if (!Asset)
		{
			OutError = TEXT("open asset: not found");
			return false;
		}

		// Unlink first: an existing read-only file cannot be reopened for writing.
		unlink((const char*)DestinationUtf8.Get());
		const int Handle = open((const char*)DestinationUtf8.Get(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
		if (Handle < 0)
		{
			OutError = FString::Printf(TEXT("open: %hs"), strerror(errno));
			AAsset_close(Asset);
			return false;
		}

		bool bOk = true;
		uint8 Buffer[16 * 1024];
		for (;;)
		{
			const int32 BytesRead = AAsset_read(Asset, Buffer, sizeof(Buffer));
			if (BytesRead < 0)
			{
				OutError = TEXT("AAsset_read failed");
				bOk = false;
				break;
			}
			if (BytesRead == 0)
			{
				break;
			}
			if (write(Handle, Buffer, BytesRead) != BytesRead)
			{
				OutError = FString::Printf(TEXT("write: %hs"), strerror(errno));
				bOk = false;
				break;
			}
		}
		AAsset_close(Asset);

		if (close(Handle) != 0 && bOk)
		{
			OutError = FString::Printf(TEXT("close: %hs"), strerror(errno));
			bOk = false;
		}
		return bOk;
	}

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

	TOptional<FNpuDispatchSetup> PrepareNpuDispatchDirectory()
	{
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
		const TCHAR* VendorTag = Vendor->Identity->VendorTag;

		// Presence under /vendor is not loadability: the vendor's libraries resolve this through the app's linker namespace.
		if (Vendor->RequiredSystemLibrary)
		{
			if (void* Handle = dlopen(Vendor->RequiredSystemLibrary, RTLD_NOW | RTLD_LOCAL))
			{
				dlclose(Handle);
			}
			else
			{
				UE_LOGF(LogNNERuntimeLiteRT, Display, "NPU not enabled (%ls): required system library '%hs' is not loadable: %hs",
					VendorTag, Vendor->RequiredSystemLibrary, dlerror());
				return {};
			}
		}

		const FString CodeCacheDir = GetCodeCacheDir();
		if (CodeCacheDir.IsEmpty())
		{
			UE_LOGF(LogNNERuntimeLiteRT, Warning, "NPU not enabled (%ls): could not resolve codeCacheDir", VendorTag);
			return {};
		}

		AAssetManager* AssetManager = GetAssetManager();
		if (!AssetManager)
		{
			UE_LOGF(LogNNERuntimeLiteRT, Warning, "NPU not enabled (%ls): APK asset manager unavailable", VendorTag);
			return {};
		}

		const FString DeviceSocModel = GetDeviceSocModel();

		FString VendorSummary;
		if (Vendor->PrepareDevice)
		{
			FString Reason;
			switch (Vendor->PrepareDevice(*AssetManager, DeviceSocModel, CodeCacheDir, VendorSummary, Reason))
			{
			case ENpuDeviceDecision::Unsupported:
				UE_LOGF(LogNNERuntimeLiteRT, Display, "NPU not enabled (%ls): %ls", VendorTag, *Reason);
				return {};
			case ENpuDeviceDecision::Failed:
				UE_LOGF(LogNNERuntimeLiteRT, Warning, "NPU not enabled (%ls): %ls", VendorTag, *Reason);
				return {};
			case ENpuDeviceDecision::Ready:
				break;
			}
		}

		// The shims are dlopen'd by the host linker, so they live in exec-capable codeCacheDir. Recreate the leaf every
		// launch so only this launch's files exist; fail closed on a partial wipe, since LiteRT's scan is recursive.
		FString Error;
		const FString Leaf = CodeCacheDir / TEXT("NNERuntimeLiteRT") / TEXT("Npu") / VendorTag;
		if (!RemovePathRecursively(Leaf))
		{
			UE_LOGF(LogNNERuntimeLiteRT, Warning, "NPU not enabled (%ls): could not reset the leaf directory '%ls'", VendorTag, *Leaf);
			return {};
		}
		if (!EnsureDirectory(CodeCacheDir / TEXT("NNERuntimeLiteRT"), Error) ||
			!EnsureDirectory(CodeCacheDir / TEXT("NNERuntimeLiteRT") / TEXT("Npu"), Error) ||
			!EnsureDirectory(Leaf, Error))
		{
			UE_LOGF(LogNNERuntimeLiteRT, Warning, "NPU not enabled (%ls): could not create the leaf directory (%ls)", VendorTag, *Error);
			return {};
		}

		if (!CopyAssetToFile(*AssetManager, FString(Vendor->AssetDirectory) / Vendor->DispatchLibrary, Leaf / Vendor->DispatchLibrary, Error))
		{
			UE_LOGF(LogNNERuntimeLiteRT, Warning, "NPU not enabled (%ls): could not stage '%ls' into '%ls' (%ls)", VendorTag, Vendor->DispatchLibrary, *Leaf, *Error);
			return {};
		}

		// Only the dispatch shim is required; without the compiler plugin the deployment is AOT-only.
		bool bJitCompilerPresent = false;
		if (AssetExists(*AssetManager, FString(Vendor->AssetDirectory) / Vendor->CompilerPluginLibrary))
		{
			if (!CopyAssetToFile(*AssetManager, FString(Vendor->AssetDirectory) / Vendor->CompilerPluginLibrary, Leaf / Vendor->CompilerPluginLibrary, Error))
			{
				UE_LOGF(LogNNERuntimeLiteRT, Warning, "NPU not enabled (%ls): could not stage '%ls' into '%ls' (%ls)", VendorTag, Vendor->CompilerPluginLibrary, *Leaf, *Error);
				return {};
			}
			bJitCompilerPresent = true;
		}

		UE_LOGF(LogNNERuntimeLiteRT, Display, "NPU enabled (%ls): dispatch directory '%ls' (JIT compiler %ls)%ls%ls",
			VendorTag, *Leaf, bJitCompilerPresent ? TEXT("present") : TEXT("absent - AOT only"),
			VendorSummary.IsEmpty() ? TEXT("") : TEXT("; "), *VendorSummary);
		return FNpuDispatchSetup{ Vendor->Identity, DeviceSocModel, Leaf, bJitCompilerPresent };
	}
}

#else // WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID

namespace UE::NNERuntimeLiteRT::Private
{
	TOptional<FNpuDispatchSetup> PrepareNpuDispatchDirectory()
	{
		return {};
	}
}

#endif // WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID

#endif // WITH_NNE_RUNTIME_LITERT
