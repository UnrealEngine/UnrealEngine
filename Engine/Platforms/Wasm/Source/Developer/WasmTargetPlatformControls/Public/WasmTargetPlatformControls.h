// Copyright Epic Games, Inc. All Rights Reserved.
// Controls of the Wasm target platform. Textures cook to the desktop BC formats
// (desktop browsers expose texture-compression-bc). Devices: the default browser and each installed named browser (UE59
// WasmLocalBrowserDevice.h). The cook flavor Wasm_ASTC (FWasmASTCTargetPlatformControls below) cooks the
// same game with its textures in ASTC, for browsers that expose texture-compression-astc and not BC (most phones).

#pragma once

#include "CoreMinimal.h"
#include "Common/TargetPlatformControlsBase.h"
#include "WasmPlatformProperties.h"
#include "WasmLocalBrowserDevice.h"
#include "WasmProjectRequirements.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#if WITH_ENGINE
#include "TextureResource.h"
#include "Engine/Texture.h"
#include "EngineLogs.h"
#endif

#define LOCTEXT_NAMESPACE "FWasmTargetPlatformControls"

class FWasmTargetPlatformControls : public TTargetPlatformControlsBase<FWasmPlatformProperties<false>>
{
public:
	typedef TTargetPlatformControlsBase<FWasmPlatformProperties<false>> TSuper;

	explicit FWasmTargetPlatformControls(ITargetPlatformSettings* InSettings)
		: FWasmTargetPlatformControls(InSettings, TEXT(""))
	{
	}

protected:
	/** A cook flavor of the platform ("ASTC": the target platform Wasm_ASTC). Its platform info needs the vanilla one created
	 *  first (PlatformInfo.cpp), so the module adds a flavor after the vanilla platform */
	FWasmTargetPlatformControls(ITargetPlatformSettings* InSettings, const TCHAR* CookFlavor)
		: TSuper(new PlatformInfo::FTargetPlatformInfo(TEXT("Wasm"), EBuildTargetType::Game, CookFlavor), InSettings)
	{
	}

public:
	virtual FString PlatformName() const override { return this->PlatformInfo->Name.ToString(); }
	virtual void EnableDeviceCheck(bool OnOff) override {}
	virtual FString CookingDeviceProfileName() const override { return TEXT("Wasm"); }
	virtual bool AddDevice(const FString& DeviceName, bool bDefault) override { return false; }
	virtual bool AddDevice(const FString& DeviceName, const FString& DeviceUserFriendlyName, const FString& Username, const FString& Password, bool bDefault) override { return false; }
	// Local Browser (the default) and the named browsers found installed (Launch On / the Project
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
		// The same lookup as UBT (WasmPlatformSDK.cs GetEmsdkRoot), no machine path: WASM_EMSDK_ROOT, else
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
		// The version folder itself, else its Emscripten subfolder (the AutoSDK layout), like UBT's GetAutoSdkEmsdkRoot
		const FString VersionDir = FPaths::Combine(SdksRoot, Host, TEXT("Wasm"), EmscriptenVersion);
		for (const FString& Candidate : { VersionDir, FPaths::Combine(VersionDir, TEXT("Emscripten")) })
		{
			if (FPaths::FileExists(FPaths::Combine(Candidate, TEXT(".emscripten"))))
			{
				return Candidate;
			}
		}
		return FString();
	}
	virtual bool SupportsVariants() const override { return false; }

	/** UE 5.9 Preview 1 builds web games from C++ projects only: a content-only project gets CodeBuildRequired, with
	 *  UE::Wasm::ContentOnlyProjectMessage (the reason the Platforms menu shows on its greyed-out Wasm entries) */
	virtual int32 CheckRequirements(bool bProjectHasCode, EBuildConfiguration Configuration, bool bRequiresAssetNativization, FString& OutTutorialPath, FString& OutDocumentationPath, FText& CustomizedLogMessage) const override
	{
		int32 Status = TSuper::CheckRequirements(bProjectHasCode, Configuration, bRequiresAssetNativization, OutTutorialPath, OutDocumentationPath, CustomizedLogMessage);
		if (!bProjectHasCode)
		{
			Status |= ETargetPlatformReadyStatus::CodeBuildRequired;
			CustomizedLogMessage = UE::Wasm::ContentOnlyProjectMessage();
		}
		return Status;
	}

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

/**
 * The Wasm_ASTC cook flavor: the Wasm cook's settings (shader formats, ini platform, device profile) with the texture set in
 * ASTC instead of BC, for browsers whose WebGPU adapter exposes texture-compression-astc and not texture-compression-bc. A
 * project cooks and stages it as its own stage (BuildCookRun -platform=Wasm -cookflavor=ASTC); the Wasm cook is unchanged.
 *
 * WebGPU takes a compressed texture only in whole blocks, so only the 4x4 and 8x8 block sizes are used: TextureFormatASTC's
 * "by size" values 4 and 2 (CookerSettings DefaultASTCQualityBySize / -astcqualitybysize, DefaultASTCQualityBySizeHQ /
 * -astcqualitybysizehq; 8x8 needs a built size that is a power of two of at least 8 on both sides). What the BC set cooks as
 * DXT1, DXT5 or BC4 takes the default size where it fits, else the HQ size; BC7 and the normal maps (BC5) take the HQ size as
 * ASTC_RGBA_HQ (x and y in red and green, which the normal unpack reads as from BC5; TextureFormatASTC's normal-map names are
 * 6x6). A texture for which neither size fits cooks uncompressed. Volume textures stay uncompressed (an ASTC volume needs
 * texture-compression-astc-sliced-3d).
 */
class FWasmASTCTargetPlatformControls : public FWasmTargetPlatformControls
{
public:
	explicit FWasmASTCTargetPlatformControls(ITargetPlatformSettings* InSettings)
		: FWasmTargetPlatformControls(InSettings, TEXT("ASTC"))
	{
	}

#if WITH_ENGINE
	virtual void GetTextureFormats(const UTexture* InTexture, TArray<TArray<FName>>& OutFormats) const override
	{
		if (!this->AllowAudioVisualData())
		{
			return;
		}
		// The BC set's names first (with its uncompressed choices: sizes that are not whole 4x4 blocks, UI, HDR, the LUTs)
		TArray<FName>& LayerFormats = OutFormats.AddDefaulted_GetRef();
		GetDefaultTextureFormatNamePerLayer(LayerFormats, this->GetTargetPlatformSettings(), this, InTexture, false, 4, true);

		int32 SizeX = 0, SizeY = 0;
		InTexture->GetBuiltTextureSize(this->GetTargetPlatformSettings(), this, SizeX, SizeY);
		const bool bWhole8x8 = SizeX >= 8 && SizeY >= 8 && FMath::IsPowerOfTwo(SizeX) && FMath::IsPowerOfTwo(SizeY);
		const bool bDefaultFits = BlockSizeFits(QualityBySize(TEXT("DefaultASTCQualityBySize"), TEXT("-astcqualitybysize="), 3), bWhole8x8);
		const bool bHQFits = BlockSizeFits(QualityBySize(TEXT("DefaultASTCQualityBySizeHQ"), TEXT("-astcqualitybysizehq="), 4), bWhole8x8);

		static const FName NameDXT1(TEXT("DXT1")), NameDXT5(TEXT("DXT5")), NameAutoDXT(TEXT("AutoDXT"));
		static const FName NameBC4(TEXT("BC4")), NameBC5(TEXT("BC5")), NameBC6H(TEXT("BC6H")), NameBC7(TEXT("BC7")), NameDXT5n(TEXT("DXT5n"));
		static const FName NameASTC_NormalAG(TEXT("ASTC_NormalAG"));
		static const FName NameBGRA8(TEXT("BGRA8"));
		static const FName NameASTC_RGB(TEXT("ASTC_RGB")), NameASTC_RGBA(TEXT("ASTC_RGBA")), NameASTC_RGBAuto(TEXT("ASTC_RGBAuto"));
		static const FName NameASTC_RGBA_HQ(TEXT("ASTC_RGBA_HQ"));
		const FName HQOrUncompressed = bHQFits ? NameASTC_RGBA_HQ : NameBGRA8;
		for (FName& Name : LayerFormats)
		{
			if (Name == NameDXT1 || Name == NameBC4)
			{
				// (BC4 is one channel, replicated to RGB by the build; ASTC has no single-channel format)
				Name = bDefaultFits ? NameASTC_RGB : HQOrUncompressed;
			}
			else if (Name == NameDXT5)
			{
				Name = bDefaultFits ? NameASTC_RGBA : HQOrUncompressed;
			}
			else if (Name == NameAutoDXT)
			{
				Name = bDefaultFits ? NameASTC_RGBAuto : HQOrUncompressed;
			}
			else if (Name == NameBC7 || Name == NameBC5)
			{
				Name = HQOrUncompressed;
			}
			else if (Name == NameDXT5n)
			{
				// A project with Compat.UseDXT5NormalMaps (off on Wasm by default) unpacks normal maps from alpha and green.
				// TextureFormatASTC writes that layout only as ASTC_NormalAG, whose blocks are always 6x6: WebGPU takes it for a
				// built size of whole 6x6 blocks. Any other size has no ASTC or uncompressed format in that layout here, so it
				// cooks uncompressed with an error naming the texture (its normals would unpack wrongly).
				if (SizeX % 6 == 0 && SizeY % 6 == 0)
				{
					Name = NameASTC_NormalAG;
				}
				else
				{
					UE_LOG(LogTexture, Error, TEXT("Wasm_ASTC: %s is a DXT5n normal map (Compat.UseDXT5NormalMaps) of %dx%d, which no ASTC format the web GPU API takes can hold in that layout (whole 6x6 blocks only): cooked as BGRA8, its normals will unpack wrongly; turn Compat.UseDXT5NormalMaps off for this flavor"),
						*InTexture->GetPathName(), SizeX, SizeY);
					Name = NameBGRA8;
				}
			}
			else if (Name == NameBC6H)
			{
				// WebGPU has no ASTC HDR: the platform's fallback (cook.FallbackForASTCHDRProfile: ASTC_RGB, or RGBA16F)
				const FName Fallback = this->GetTargetPlatformSettings()->GetFallbackASTCHDR();
				Name = Fallback == NameASTC_RGB && !bDefaultFits ? HQOrUncompressed : Fallback;
			}
		}

#if WITH_EDITORONLY_DATA
		// A texture's own ASTC Compression Quality picks its block size over the defaults above (TextureFormatASTC
		// GetQualityFormat): one WebGPU cannot take cooks uncompressed, with a warning
		const bool bQualityFits = InTexture->CompressionQuality == TCQ_Default || BlockSizeFits(int32(InTexture->CompressionQuality) - 1, bWhole8x8);
		if (!bQualityFits)
		{
			for (FName& Name : LayerFormats)
			{
				if (Name == NameASTC_RGB || Name == NameASTC_RGBA || Name == NameASTC_RGBAuto || Name == NameASTC_RGBA_HQ)
				{
					UE_LOG(LogTexture, Warning, TEXT("Wasm_ASTC: %s has an ASTC Compression Quality whose block size WebGPU cannot take at %dx%d (whole blocks only): cooked as BGRA8"),
						*InTexture->GetPathName(), SizeX, SizeY);
					Name = NameBGRA8;
				}
			}
		}
#endif
	}

private:
	/** TextureFormatASTC's "by size" value (0: 12x12, 1: 10x10, 2: 8x8, 3: 6x6, 4: 4x4), read as that module reads it */
	static int32 QualityBySize(const TCHAR* Key, const TCHAR* Switch, int32 Default)
	{
		int32 Value = Default;
		GConfig->GetInt(TEXT("/Script/UnrealEd.CookerSettings"), Key, Value, GEngineIni);
		FParse::Value(FCommandLine::Get(), Switch, Value);
		return Value;
	}

	/** WebGPU takes a compressed texture in whole blocks only: 4x4 always fits the BC set's sizes, 8x8 only a power of two of at
	 *  least 8 on both sides */
	static bool BlockSizeFits(int32 QualityBySizeValue, bool bWhole8x8)
	{
		return QualityBySizeValue >= 4 || (QualityBySizeValue == 2 && bWhole8x8);
	}
#endif
};

#undef LOCTEXT_NAMESPACE
