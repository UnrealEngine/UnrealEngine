// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.7): settings of the Wasm target platform: cooked data only, one shader format
// (SF_WEBGPU_ES3_1, from ShaderFormatWGSL), no ray tracing or distance fields, encoded HDR reflection captures for the
// mobile renderer.

#pragma once

#include "CoreMinimal.h"
#include "Common/TargetPlatformSettingsBase.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#if WITH_ENGINE
#include "StaticMeshResources.h"
#endif
#include "WasmPlatformProperties.h"

class UTextureLODSettings;

class FWasmTargetPlatformSettings : public TTargetPlatformSettingsBase<FWasmPlatformProperties<false>>
{
public:
	typedef TTargetPlatformSettingsBase<FWasmPlatformProperties<false>> TSuper;

	FWasmTargetPlatformSettings()
		: TSuper(nullptr, nullptr)
	{
#if WITH_ENGINE
		StaticMeshLODSettings.Initialize(this);
#endif
	}

	virtual bool SupportsFeature(ETargetPlatformFeatures Feature) const override
	{
		switch (Feature)
		{
		case ETargetPlatformFeatures::Packaging:
		case ETargetPlatformFeatures::MobileRendering:
			return true;
		case ETargetPlatformFeatures::UserCredentials:
		case ETargetPlatformFeatures::CanCookPackages:
			return false;
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		case ETargetPlatformFeatures::VirtualTextureStreaming: // deprecated, but still asked: Wasm has no virtual texture streaming
			return false;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
		case ETargetPlatformFeatures::DistanceFieldAO:
			// UE59 polish: mesh distance fields (StaticMesh.cpp strips them when this or UsesDistanceFields is false) for a
			// desktop-tier cook, which uses them (Lumen's software tracing, DF shadows and AO, UsesDistanceFields below); a
			// mobile-tier cook strips them, as before
			return TargetsDesktopTier();
		case ETargetPlatformFeatures::DeferredRendering:
			// UE59 R5 (review R2 gpu-3 #5): a desktop-tier cook keeps the deferred renderer's data (Lumen cards, the desktop
			// landscape data) that SP_WEBGPU_SM5 uses; the mobile tier alone strips it, as before
		case ETargetPlatformFeatures::LumenGI:
			// A desktop-tier cook keeps the static meshes' Lumen cards (StaticMesh.cpp strips them unless the target reports
			// both DeferredRendering and LumenGI): without them the surface cache is empty and Lumen returns almost no light
		case ETargetPlatformFeatures::HighQualityLightmaps:
			// UE59 sm5boot: high-quality lightmaps (and volume lighting samples) are what SP_WEBGPU_SM5 reads, so a desktop-tier
			// cook keeps them beside the low-quality ones; a mobile-tier cook strips them, as before (Android does the same for
			// Vulkan SM5)
			return TargetsDesktopTier();
		case ETargetPlatformFeatures::GrayscaleSRGB:
			// WebGPU has no sRGB single-channel format (PF_G8 is R8Unorm, the sRGB flag is dropped) and the material's
			// greyscale lookup does not decode for WGSL, so an sRGB G8 texture read as linear (EngineTest MaterialLayer_Decals:
			// the decal's roughness noise). False: the cook expands sRGB grayscale to BGRA8 with an sRGB view, as for Windows
			return false;
		default:
			return TSuper::SupportsFeature(Feature);
		}
	}

	/**
	 * UE59 REN-3: whether the project targets the desktop tier (SP_WEBGPU_SM5, cooked beside SP_WEBGPU_ES3_1):
	 * [/Script/WasmTargetPlatform.WasmTargetSettings] bTargetDesktopTier in the project's Engine ini for Wasm (default
	 * False: the mobile tier only, as before). -WebGPUSM5 forces it on (the shader sweep), -WebGPUNoSM5 off. Read once per
	 * process (a changed setting applies to the next cook). WEB-21's settings class exposes the same key.
	 */
	static bool TargetsDesktopTier()
	{
		static const bool bDesktop = []()
		{
			if (FParse::Param(FCommandLine::Get(), TEXT("WebGPUSM5")))
			{
				return true;
			}
			if (FParse::Param(FCommandLine::Get(), TEXT("WebGPUNoSM5")))
			{
				return false;
			}
			bool bValue = false;
			if (FConfigCacheIni* Config = FConfigCacheIni::ForPlatform(FName(TEXT("Wasm"))))
			{
				Config->GetBool(TEXT("/Script/WasmTargetPlatform.WasmTargetSettings"), TEXT("bTargetDesktopTier"), bValue, GEngineIni);
			}
			return bValue;
		}();
		return bDesktop;
	}

	virtual void GetAllPossibleShaderFormats(TArray<FName>& OutFormats) const override
	{
		OutFormats.AddUnique(FName(TEXT("SF_WEBGPU_ES3_1")));
		// UE59 REN-3: the desktop tier is cooked beside the mobile tier when the project targets it (TargetsDesktopTier), so a
		// project without the setting targets exactly what it did before
		if (TargetsDesktopTier())
		{
			OutFormats.AddUnique(FName(TEXT("SF_WEBGPU_SM5")));
		}
	}

	virtual void GetAllTargetedShaderFormats(TArray<FName>& OutFormats) const override
	{
		GetAllPossibleShaderFormats(OutFormats);
	}

#if WITH_ENGINE
	virtual void GetShaderFormatModuleHints(TArray<FName>& OutModuleNames) const override
	{
		OutModuleNames.Add(FName(TEXT("ShaderFormatWGSL")));
	}

	virtual void GetReflectionCaptureFormats(TArray<FName>& OutFormats) const override
	{
		OutFormats.Add(FName(TEXT("EncodedHDR")));
		OutFormats.Add(FName(TEXT("FullHDR")));
	}

	virtual const FStaticMeshLODSettings& GetStaticMeshLODSettings() const override { return StaticMeshLODSettings; }
	virtual const UTextureLODSettings& GetTextureLODSettings() const override { return *TextureLODSettings; }
	virtual void RegisterTextureLODSettings(const UTextureLODSettings* InTextureLODSettings) override { TextureLODSettings = InTextureLODSettings; }
#endif

	virtual bool UsesRayTracing() const override { return false; }
	virtual ERayTracingRuntimeMode GetRayTracingMode() const override { return ERayTracingRuntimeMode::Disabled; }
	// w177 draft: the desktop tier uses distance fields (Lumen's software tracing, DF shadows and AO); RenderUtils builds
	// GDistanceFieldsPlatformMask from this for every shader platform of the target, so without it no DF shader compiles.
	// UE59 REN-3: from the project setting (this moves ES3_1 shader keys, not their output: the DF mask is per target)
	virtual bool UsesDistanceFields() const override { return TargetsDesktopTier(); }

private:
#if WITH_ENGINE
	const UTextureLODSettings* TextureLODSettings = nullptr;
	FStaticMeshLODSettings StaticMeshLODSettings;
#endif
};
