// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.7): controls of the Wasm target platform. Textures cook to the desktop BC formats
// (desktop browsers expose texture-compression-bc). Devices: the default browser and each installed named browser (UE59
// WEB-21, POL-49: WasmLocalBrowserDevice.h).

#pragma once

#include "CoreMinimal.h"
#include "Common/TargetPlatformControlsBase.h"
#include "WasmPlatformProperties.h"
#include "WasmLocalBrowserDevice.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#if WITH_ENGINE
#include "TextureResource.h"
#endif

#define LOCTEXT_NAMESPACE "FWasmTargetPlatformControls"

class FWasmTargetPlatformControls : public TTargetPlatformControlsBase<FWasmPlatformProperties<false>>
{
public:
	typedef TTargetPlatformControlsBase<FWasmPlatformProperties<false>> TSuper;

	explicit FWasmTargetPlatformControls(ITargetPlatformSettings* InSettings)
		: TSuper(new PlatformInfo::FTargetPlatformInfo(TEXT("Wasm"), EBuildTargetType::Game, TEXT("")), InSettings)
	{
	}

	virtual FString PlatformName() const override { return this->PlatformInfo->Name.ToString(); }
	virtual void EnableDeviceCheck(bool OnOff) override {}
	virtual FString CookingDeviceProfileName() const override { return TEXT("Wasm"); }
	virtual bool AddDevice(const FString& DeviceName, bool bDefault) override { return false; }
	virtual bool AddDevice(const FString& DeviceName, const FString& DeviceUserFriendlyName, const FString& Username, const FString& Password, bool bDefault) override { return false; }
	// UE59 WEB-21, POL-49: Local Browser (the default) and the named browsers found installed (Launch On / the Project
	// Launcher run UAT's Wasm RunClient on the chosen one)
	virtual void GetAllDevices(TArray<ITargetDevicePtr>& OutDevices) const override
	{
		OutDevices.Reset();
		for (const TSharedPtr<FWasmLocalBrowserDevice, ESPMode::ThreadSafe>& Device : Browsers())
		{
			OutDevices.Add(Device);
		}
	}
	virtual bool GenerateStreamingInstallManifest(const TMultiMap<FString, int32>& PakchunkMap, const TSet<int32>& PakchunkIndicesInUse) const override { return true; }
	virtual ITargetDevicePtr GetDefaultDevice() const override { return Browsers()[0]; }
	virtual ITargetDevicePtr GetDevice(const FTargetDeviceId& DeviceId) override
	{
		for (const TSharedPtr<FWasmLocalBrowserDevice, ESPMode::ThreadSafe>& Device : Browsers())
		{
			if (DeviceId == Device->GetId())
			{
				return Device;
			}
		}
		return nullptr;
	}
	virtual bool IsSdkInstalled(bool bProjectHasCode, FString& OutDocumentationPath) const override
	{
		// UE59 POL-49: the same lookup as UBT (WasmPlatformSDK.cs GetEmsdkRoot), no machine path: WASM_EMSDK_ROOT, else
		// EMSDK, else $(UE_SDKS_ROOT)/Host<OS>/Wasm/<version>. Not found: the editor shows the setup page named here.
		OutDocumentationPath = TEXT("Engine/Platforms/Wasm/Docs/PageContract.md#setting-up-the-sdk");
		return !FindEmsdkRoot().IsEmpty();
	}
	static FString FindEmsdkRoot()
	{
		static const TCHAR* EmscriptenVersion = TEXT("6.0.10"); // Wasm_SDK.json MainVersion
		for (const TCHAR* Var : { TEXT("WASM_EMSDK_ROOT"), TEXT("EMSDK") })
		{
			const FString Root = FPlatformMisc::GetEnvironmentVariable(Var).TrimStartAndEnd();
			if (!Root.IsEmpty())
			{
				return FPaths::DirectoryExists(Root) ? Root : FString();
			}
		}
		const FString SdksRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_SDKS_ROOT")).TrimStartAndEnd();
		if (SdksRoot.IsEmpty())
		{
			return FString();
		}
		const TCHAR* Host = PLATFORM_WINDOWS ? TEXT("HostWin64") : (PLATFORM_MAC ? TEXT("HostMac") : TEXT("HostLinux"));
		const FString Candidate = FPaths::Combine(SdksRoot, Host, TEXT("Wasm"), EmscriptenVersion);
		return FPaths::FileExists(FPaths::Combine(Candidate, TEXT(".emscripten"))) ? Candidate : FString();
	}
	virtual bool SupportsVariants() const override { return false; }

private:
	/** Made once, on first use (the device list does not change while the editor runs); [0] is Local Browser */
	const TArray<TSharedPtr<FWasmLocalBrowserDevice, ESPMode::ThreadSafe>>& Browsers() const
	{
		FScopeLock Lock(&BrowsersLock);
		if (BrowserDevices.IsEmpty())
		{
			BrowserDevices.Add(MakeShared<FWasmLocalBrowserDevice, ESPMode::ThreadSafe>(*this, FWasmLocalBrowserDevice::DefaultDeviceName(), TEXT("Local Browser (default)")));
			for (const TCHAR* Name : { TEXT("Chrome"), TEXT("Edge"), TEXT("Firefox"), TEXT("Chromium") })
			{
				if (!FWasmLocalBrowserDevice::FindBrowser(Name).IsEmpty())
				{
					BrowserDevices.Add(MakeShared<FWasmLocalBrowserDevice, ESPMode::ThreadSafe>(*this, Name, Name));
				}
			}
		}
		return BrowserDevices;
	}
	mutable FCriticalSection BrowsersLock;
	mutable TArray<TSharedPtr<FWasmLocalBrowserDevice, ESPMode::ThreadSafe>> BrowserDevices;

public:
	virtual float GetVariantPriority() const override { return 1.0f; }

#if WITH_ENGINE
	virtual void GetTextureFormats(const UTexture* InTexture, TArray<TArray<FName>>& OutFormats) const override
	{
		if (this->AllowAudioVisualData())
		{
			// The standard (desktop) format names: DXT1/DXT5/BC4/BC5/BC6H/BC7 and the uncompressed ones
			GetDefaultTextureFormatNamePerLayer(OutFormats.AddDefaulted_GetRef(), this->GetTargetPlatformSettings(), this, InTexture, true, 4, true);
		}
	}
#endif
};

#undef LOCTEXT_NAMESPACE
