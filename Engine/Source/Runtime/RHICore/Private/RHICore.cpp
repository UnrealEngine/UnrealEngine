// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RHICore.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "RHI.h"
#include "RHIShaderPlatformConfig.h"
#include "RHIStrings.h"
#include "ShaderCore.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, RHICore);
DEFINE_LOG_CATEGORY(LogRHICore);

static TAutoConsoleVariable<bool> CVarSM6RequireAtomic64(
	TEXT("r.SM6.RequireAtomic64"),
	true,
	TEXT("If true, the SM6 feature level is only selected on devices with 64-bit typed atomics.\n")
	TEXT("If false, allows SM6 without them, with Nanite and other 64-bit atomic features disabled.\n")
	TEXT("Read during RHI selection, so set it in [/Script/Engine.RendererSettings] or through a startup command-line config override."),
	ECVF_ReadOnly);

namespace UE
{
namespace RHICore
{

void ResolveRenderPassTargets(const FRHIRenderPassInfo& RenderPassInfo, TFunction<void(FResolveTextureInfo)> ResolveFunction)
{
	const auto ResolveTexture = [&](FResolveTextureInfo ResolveInfo)
	{
		if (!ResolveInfo.SourceTexture || !ResolveInfo.DestTexture || ResolveInfo.SourceTexture == ResolveInfo.DestTexture)
		{
			return;
		}

		const FRHITextureDesc& SourceDesc = ResolveInfo.SourceTexture->GetDesc();
		const FRHITextureDesc& DestDesc   = ResolveInfo.DestTexture->GetDesc();

		check(SourceDesc.Format == DestDesc.Format);
		check(SourceDesc.Extent == DestDesc.Extent);
		check(SourceDesc.IsMultisample() && !DestDesc.IsMultisample());
		check(SourceDesc.Format != PF_DepthStencil || (SourceDesc.IsTexture2D() && DestDesc.IsTexture2D()));
		check(!SourceDesc.IsTexture3D() && !DestDesc.IsTexture3D());

		ResolveFunction(ResolveInfo);
	};

	for (int32 Index = 0; Index < MaxSimultaneousRenderTargets; ++Index)
	{
		const auto& RTV = RenderPassInfo.ColorRenderTargets[Index];
		ResolveTexture({ RTV.RenderTarget, RTV.ResolveTarget, RTV.MipIndex, RTV.ArraySlice, RenderPassInfo.ResolveRect });
	}

	const auto& DSV = RenderPassInfo.DepthStencilRenderTarget;
	ResolveTexture({ DSV.DepthStencilTarget, DSV.ResolveTarget, 0, 0, RenderPassInfo.ResolveRect });
}

FRHIViewDesc::EDimension AdjustViewInfoDimensionForNarrowing(const FRHIViewDesc::FTexture::FViewInfo& ViewInfo, const FRHITextureDesc& TextureDesc)
{
	FRHIViewDesc::EDimension ViewInfoDimension = ViewInfo.Dimension;
	// some RHIs do not support creating a 2D view to index a specific slice in a 2D array/texture. 
	// But they do support binding a single slice 2D array as a Texture2D in the shader
	if (ViewInfoDimension == FRHIViewDesc::EDimension::Texture2D && (TextureDesc.IsTextureCube() || TextureDesc.IsTextureArray()))
	{
		ViewInfoDimension = FRHIViewDesc::EDimension::Texture2DArray;
		ensureAlwaysMsgf(ViewInfo.ArrayRange.Num == 1 || TextureDesc.ArraySize == 1, TEXT("Trying to create a 2D SRV with more than 1 element"));
	}

	return ViewInfoDimension;
}

bool AllowVendorDevice()
{
	static const bool bAllowVendorDevice = !FParse::Param(FCommandLine::Get(), TEXT("novendordevice"));
	return bAllowVendorDevice;
}

bool IsAtomic64RequiredForSM6()
{
	auto ReadRequired = []()
	{
		bool bRequired = CVarSM6RequireAtomic64.GetValueOnAnyThread();

		// RHI selection may precede project cvar initialization; preserve higher-priority overrides.
		const uint32 SetBy = CVarSM6RequireAtomic64->GetFlags() & ECVF_SetByMask;
		if (SetBy < ECVF_SetByProjectSetting)
		{
			GConfig->GetBool(TEXT("/Script/Engine.RendererSettings"), TEXT("r.SM6.RequireAtomic64"), bRequired, GEngineIni);
		}
		// Device profile selection asks before Engine.ini [ConsoleVariables] are applied.
		if (SetBy <= ECVF_SetBySystemSettingsIni)
		{
			GConfig->GetBool(TEXT("ConsoleVariables"), TEXT("r.SM6.RequireAtomic64"), bRequired, GEngineIni);
		}
		return bRequired;
	};

	// Device profile selection and RHI creation both ask, with the device profile applied in between; they must agree.
	static const bool bRequiredAtBoot = ReadRequired();
	static bool bWarnedChange = false;
	if (!bWarnedChange && ReadRequired() != bRequiredAtBoot)
	{
		bWarnedChange = true;
		UE_LOGF(LogRHICore, Warning, "r.SM6.RequireAtomic64 changed to %d after RHI selection latched %d - ignored this boot; set it in [/Script/Engine.RendererSettings] or [ConsoleVariables], not a device profile",
			bRequiredAtBoot ? 0 : 1, bRequiredAtBoot ? 1 : 0);
	}
	return bRequiredAtBoot;
}

bool AreRayTracingShadersEnabled()
{
	struct FInit
	{
		bool bEnableRayTracingShaders = true;
		FInit()
		{
			FString ModeString;
			GConfig->GetString(FPlatformProperties::GetRuntimeSettingsClassName(), TEXT("RayTracingMode"), ModeString, GEngineIni);

			if (ModeString.Equals(TEXT("Inline"), ESearchCase::IgnoreCase) || ModeString.Equals(TEXT("Disabled"), ESearchCase::IgnoreCase))
			{
				bEnableRayTracingShaders = false;
			}
		}

	} static Init;

	return Init.bEnableRayTracingShaders;
}

} //! RHICore
} //! UE

ERHIBindlessConfiguration UE::RHICore::GetBindlessConfigurationOnStartup(EShaderPlatform Platform)
{
	if (!FDataDrivenShaderPlatformInfo::GetSupportsBindless(Platform))
	{
		return ERHIBindlessConfiguration::Disabled;
	}

#if WITH_EDITOR
	if (TOptional<ERHIBindlessConfiguration> ForcedBindlessConfiguration = RHIGetForcedBindlessConfiguration())
	{
		return ForcedBindlessConfiguration.GetValue();
	}
#endif

	ERHIBindlessConfiguration BindlessConfiguration = ERHIBindlessConfiguration::Disabled;

	FString ConfigValue;
	if (UE::RHIShaderPlatformConfig::GetConfigValueForShaderPlatform(GConfig, Platform, TEXTVIEW("BindlessConfiguration"), ConfigValue))
	{
		GetBindlessConfigurationFromString(ConfigValue, BindlessConfiguration);
	}

	return BindlessConfiguration;
}

#if !UE_BUILD_SHIPPING
bool UE::RHICore::IsBindlessDescriptorManagementForced(EShaderPlatform Platform)
{
	bool bForced = false;

	if (FDataDrivenShaderPlatformInfo::GetSupportsBindless(Platform))
	{
		FString EmulatedConfiguration;
		bForced = FParse::Param(FCommandLine::Get(), TEXT("ForceBindlessDescriptorManagement"))
			|| FParse::Value(FCommandLine::Get(), TEXT("ForceBindlessDescriptorManagement="), EmulatedConfiguration);
		UE_CLOGF(bForced, LogRHICore, Display, "Bindless descriptor management forced on.");
	}

	return bForced;
}

// The configuration named by -ForceBindlessDescriptorManagement=<Configuration>, when the real one is Disabled.
static ERHIBindlessConfiguration GetEmulatedBindlessConfiguration()
{
	static const ERHIBindlessConfiguration EmulatedConfiguration = []()
	{
		ERHIBindlessConfiguration Result = ERHIBindlessConfiguration::Disabled;

		FString Value;
		if (FDataDrivenShaderPlatformInfo::GetSupportsBindless(GMaxRHIShaderPlatform)
			&& FParse::Value(FCommandLine::Get(), TEXT("ForceBindlessDescriptorManagement="), Value)
			&& GetBindlessConfigurationFromString(Value, Result))
		{
			if (!IsBindlessDisabled(UE::RHICore::GetBindlessConfigurationOnStartup(GMaxRHIShaderPlatform)))
			{
				UE_LOGF(LogRHICore, Display, "Ignoring -ForceBindlessDescriptorManagement=%ls: the bindless configuration isn't Disabled.", *Value);
				Result = ERHIBindlessConfiguration::Disabled;
			}
			else
			{
				UE_LOGF(LogRHICore, Display, "Emulating the bindless heap readers of BindlessConfiguration=%ls.", *Value);
			}
		}

		return Result;
	}();

	return EmulatedConfiguration;
}

ERHIBindlessConfiguration UE::RHICore::GetBindlessReaderConfiguration(ERHIBindlessConfiguration Configuration)
{
	return IsBindlessDisabled(Configuration) ? GetEmulatedBindlessConfiguration() : Configuration;
}

EShaderResourceUsageFlags UE::RHICore::GetFlushUsageFlags(EShaderResourceUsageFlags UsageFlags, EShaderFrequency Frequency)
{
	bool bReadsHeap = false;

	switch (GetEmulatedBindlessConfiguration())
	{
	case ERHIBindlessConfiguration::All:
		bReadsHeap = true;
		break;

	case ERHIBindlessConfiguration::Minimal:
		bReadsHeap = EnumHasAnyFlags(UsageFlags, EShaderResourceUsageFlags::ShaderBundle) || IsRayTracingShaderFrequency(Frequency);
		break;

	case ERHIBindlessConfiguration::RayTracing:
		bReadsHeap = IsRayTracingShaderFrequency(Frequency);
		break;

	default:
		break;
	}

	if (bReadsHeap)
	{
		UsageFlags |= EShaderResourceUsageFlags::BindlessResources | EShaderResourceUsageFlags::BindlessSamplers;
	}

	return UsageFlags;
}
#endif
