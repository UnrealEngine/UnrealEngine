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
#include "Engine/TextureLODSettings.h"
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
 * -astcqualitybysizehq; UAT sets them for the flavor, see WasmPlatformASTC). 8x8 is used only where every size the GPU texture
 * can start at is whole 8x8 blocks (Whole8x8 below), else the HQ size (4x4, as before; a project HQ size other than 4x4 or
 * 8x8 cooks those textures uncompressed). What the BC set cooks as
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
		const int32 Fit = Whole8x8(InTexture, SizeX, SizeY);
		const bool bDefaultFits = BlockSizeFits(QualityBySize(0), Fit);
		const bool bHQFits = BlockSizeFits(QualityBySize(1), Fit);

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
		// GetQualityFormat): one WebGPU cannot take cooks uncompressed, with a warning.
		const bool bQualityFits = InTexture->CompressionQuality == TCQ_Default || BlockSizeFits(int32(InTexture->CompressionQuality) - 1, Fit);
		if (!bQualityFits)
		{
			for (FName& Name : LayerFormats)
			{
				if (Name == NameASTC_RGB || Name == NameASTC_RGBA || Name == NameASTC_RGBAuto || Name == NameASTC_RGBA_HQ)
				{
					UE_LOG(LogTexture, Warning, TEXT("Wasm_ASTC: %s (built %dx%d) has an ASTC Compression Quality whose block size WebGPU cannot take at every size its GPU texture can start at (whole blocks only): cooked as BGRA8"),
						*InTexture->GetPathName(), SizeX, SizeY);
					Name = NameBGRA8;
				}
			}
		}
#endif
	}

private:
	/**
	 * Whether every size this texture's GPU texture can start at is whole 8x8 blocks (WebGPU checks the size a texture is created
	 * at; its smaller mips may be partial blocks). It needs a built size that is a power of two of at least 8 on both sides, and:
	 * - not a CPU-available texture (the LTC and energy tables GEngine reads), which gets a 4x4 placeholder in its cooked format;
	 * - a virtual texture (as the texture build decides it) always fits: TextureFormatASTC builds it at 4x4 whatever the name's
	 *   size, so no size test applies to it;
	 * - a one-mip (no mipmaps) texture starts at its built size, so it fits unless a 2D one has a Downscale, which keeps only
	 *   multiples of 4;
	 * - a mipped texture can start below its built size: a streamed one at its first resident mip (the engine keeps 7, so 64
	 *   texels on the longer side), any at a device profile's MaxLODSize. It fits when its shorter side is at least an eighth of
	 *   the longer (a MaxLODSize under 64 can still go below; that project sets ASTCQualityBySize=4).
	 * This is conservative: a mipped texture that never streams is held to the same rule. Every other texture takes the HQ
	 * size, 4x4 as before the 8x8 default (an HQ size the project sets to anything but 4x4 cooks them as BGRA8; a texture whose
	 * own Compression Quality names a size that does not fit cooks as BGRA8, with a warning). Returns 2 for a virtual texture (any size), 1 where 8x8 fits, 0 for 4x4 only.
	 */
	int32 Whole8x8(const UTexture* InTexture, int32 SizeX, int32 SizeY) const
	{
		// As GetTextureBuildSettings decides it: virtual when streamed as one and the platform has virtual texturing, or required;
		// a CPU-available 2D texture is not, unless required
#if WITH_EDITORONLY_DATA
		const bool bRequiresVirtual = InTexture->RequiresVirtualTexturing();
#else
		const bool bRequiresVirtual = false;
#endif
		const bool bCPU = InTexture->Availability == ETextureAvailability::CPU && InTexture->GetTextureClass() == ETextureClass::TwoD;
		const bool bVirtual = ((InTexture->VirtualTextureStreaming && UTexture::IsVirtualTexturingEnabled(this->GetTargetPlatformSettings())) || bRequiresVirtual)
			&& !(bCPU && !bRequiresVirtual);
		if (bVirtual)
		{
			return 2;
		}
		if (InTexture->Availability == ETextureAvailability::CPU || SizeX < 8 || SizeY < 8 || !FMath::IsPowerOfTwo(SizeX) || !FMath::IsPowerOfTwo(SizeY))
		{
			return 0;
		}
#if WITH_EDITORONLY_DATA
		const UTextureLODSettings& LODSettings = this->GetTargetPlatformSettings()->GetTextureLODSettings();
		TextureMipGenSettings MipGen = TMGS_FromTextureGroup;
		float Sharpen = 0.f;
		uint32 KernelSize = 0;
		bool bDownsampleWithAverage = false, bSharpenWithoutColorShift = false, bBorderColorBlack = false;
		LODSettings.GetMipGenSettings(*InTexture, MipGen, Sharpen, KernelSize, bDownsampleWithAverage, bSharpenWithoutColorShift, bBorderColorBlack);
		if (MipGen == TMGS_NoMipmaps)
		{
			if (InTexture->GetTextureClass() != ETextureClass::TwoD)
			{
				return 1;
			}
			// As UTextureLODSettings::GetDownscaleOptions: the texture's per-platform value, else its group's
			float Downscale = InTexture->Downscale.GetValueForPlatform(*this->GetTargetPlatformSettings()->IniPlatformName());
			if (Downscale < 1.f)
			{
				Downscale = FMath::Clamp(LODSettings.GetTextureLODGroup(TextureGroup(InTexture->LODGroup.GetValue())).Downscale, 1.f, 8.f);
			}
			return Downscale <= 1.f ? 1 : 0;
		}
		return FMath::Max(SizeX, SizeY) <= 8 * FMath::Min(SizeX, SizeY) ? 1 : 0;
#else
		return 0;
#endif
	}

	/**
	 * TextureFormatASTC's "by size" value (0: 12x12, 1: 10x10, 2: 8x8, 3: 6x6, 4: 4x4) for its default (bHQ 0) or HQ (1) size,
	 * read as that module reads it (CookerSettings, then the -astcqualitybysize[hq]= option, then at most 4). Read on every
	 * call, so each texture's package records the config it depends on
	 */
	static int32 QualityBySize(int32 bHQ)
	{
		int32 Value = bHQ ? 4 : 3;
		GConfig->GetInt(TEXT("/Script/UnrealEd.CookerSettings"), bHQ ? TEXT("DefaultASTCQualityBySizeHQ") : TEXT("DefaultASTCQualityBySize"), Value, GEngineIni);
		FParse::Value(FCommandLine::Get(), bHQ ? TEXT("-astcqualitybysizehq=") : TEXT("-astcqualitybysize="), Value);
		return int32(FMath::Min<uint32>(uint32(Value), 4u));
	}

	/** WebGPU takes a compressed texture in whole blocks only: 4x4 is used as before this flavor's 8x8 default, 8x8 only where
	 *  Whole8x8 says so, other block sizes never; any for a virtual texture, which the encoder builds at 4x4 */
	static bool BlockSizeFits(int32 QualityBySizeValue, int32 Fit)
	{
		const int32 Value = int32(FMath::Min<uint32>(uint32(QualityBySizeValue), 4u));
		return Fit == 2 || Value == 4 || (Value == 2 && Fit == 1);
	}
#endif
};

#undef LOCTEXT_NAMESPACE
