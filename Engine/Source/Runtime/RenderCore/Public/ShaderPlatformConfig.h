// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/UnrealMemory.h"
#include "RHIShaderPlatform.h"

class FConfigCacheIni;

// Shader Platform Configuration
// 
// Similar to DataDrivenShaderPlatformInfo (DDSPI), but settings come from Engine config hierarchy.
// 
// Configs are stored in one section per shader platform with the same names that DDSPI uses.
// ex: [ShaderPlatform PCD3D_SM6] -> [ShaderPlatformConfig PCD3D_SM6]
//
// Interface initially built with static getters but those use per-platform structs with getters. While the static getters suffice for initial adoption, the
// ideal usage would be passing the per-platform struct around to code that needs them. This usage would make it easier to adopt "custom shader platforms" in
// the future.
class FShaderPlatformConfig
{
public:
	struct FPlatformConfig
	{
		uint32 GetSubstrateMaxClosuresPerPixel() const
		{
			return SubstrateMaxClosuresPerPixel;
		}

		ERHIBindlessConfiguration GetBindlessConfiguration() const
		{
			return BindlessConfiguration;
		}

		bool IsValid() const
		{
			return bValidShaderPlatform;
		}

	protected:
		// Storing config section name for easy lookups
		FString ConfigSectionName;
		EShaderPlatform ShaderPlatform = SP_NumPlatforms;

		uint32 SubstrateMaxClosuresPerPixel{};
		ERHIBindlessConfiguration BindlessConfiguration{};

	protected:
		bool bValidShaderPlatform = false;
		bool bLoadedFromConfigFiles = false;

		FPlatformConfig();
		FPlatformConfig(const FPlatformConfig&) = default;

		void SetDefaultValues();

		void Initialize(EShaderPlatform ShaderPlatform);
		void InitializeProperties(const FConfigSection& InConfigSection);

#if WITH_EDITOR
		void InitializeForPreview(EShaderPlatform ShaderPlatform, const FPlatformConfig& RuntimeConfig);
		void InitializePropertiesForPreview(const FPlatformConfig& RuntimeConfig);
#endif

		friend class FShaderPlatformConfig;
	};

public:
	static FORCEINLINE_DEBUGGABLE const uint32 GetSubstrateMaxClosuresPerPixel(const FStaticShaderPlatform Platform)
	{
		check(IsValid(Platform));
		return PlatformConfigs[Platform].GetSubstrateMaxClosuresPerPixel();
	}

	static FORCEINLINE_DEBUGGABLE const ERHIBindlessConfiguration GetBindlessConfiguration(const FStaticShaderPlatform Platform)
	{
		check(IsValid(Platform));
		return PlatformConfigs[Platform].GetBindlessConfiguration();
	}

	static FORCEINLINE_DEBUGGABLE const bool IsValid(const FStaticShaderPlatform Platform)
	{
		return PlatformConfigs[Platform].IsValid();
	}

	RENDERCORE_API static void Initialize();

private:
	RENDERCORE_API static FPlatformConfig PlatformConfigs[SP_NumPlatforms];
};
