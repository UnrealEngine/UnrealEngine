// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "RHI.h"
#include "RHIFeatureLevel.h"
#include "Modules/ModuleManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/MessageDialog.h"
#include "DataDrivenShaderPlatformInfo.h"
#include COMPILED_PLATFORM_HEADER_WITH_PREFIX(Apple/Platform, PlatformDynamicRHI.h)

#define LOCTEXT_NAMESPACE "AppleRHI"

//------------------------------------------------------------------------------
// MARK: - FAppleDynamicRHIOptions Union
//

union FAppleDynamicRHIOptions
{
	struct
	{
		uint16 ForceSM5                 : 1;
		uint16 ForceSM6                 : 1;
		uint16 PreferES31               : 1;
		uint16 ForceMTL                 : 1;
		uint16 ForceES31                : 1;
		uint16 PreviewES31              : 1;
		uint16 UnusedReservedBits       : 10;
	};

	uint16 All;
};


//------------------------------------------------------------------------------
// MARK: - Apple Dynamic RHI Support Routines
//

static inline bool ValidateAppleDynamicRHIOptions(FAppleDynamicRHIOptions* Options)
{
	if (0 != (Options->ForceSM5 & Options->ForceSM6))
	{
		UE_LOGF(LogRHI, Fatal, "-sm5 and -sm6 are mutually exclusive options but more than one was specified on the command line.");
		return false;
	}
	if (0 != (Options->ForceMTL & Options->ForceSM6))
	{
		UE_LOGF(LogRHI, Warning, "-mtl and -sm6 are incompatible options, using MetalRHI with SM5.");
		Options->ForceSM5 = 1;
		Options->ForceSM6 = 0;
		Options->ForceMTL = 1;
	}
	if(Options->ForceSM6)
	{
		bool bSupportsSM6 = false;
		if (@available(macOS 15.0, *))
		{
			bSupportsSM6 = true;
		}
		
		if(!bSupportsSM6)
		{
			FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("MetalRHIOptionsError", "-sm6 is selected but Mac requires OS 15 to support SM6"));
			UE_LOGF(LogRHI, Fatal, "-sm6 is selected but Mac requires OS 15 to support SM6");
			return false;
		}
	}
	return true;
}

#if PLATFORM_MAC
static bool IsShaderPlatformTargeted(EShaderPlatform ShaderPlatform)
{
#if WITH_EDITOR
	return true;
#else
	TArray<FString> TargetedShaderFormats;
	FPlatformDynamicRHI::AddTargetedShaderFormats(TargetedShaderFormats);

	for (const FString& Format : TargetedShaderFormats)
	{
		if (ShaderFormatToLegacyShaderPlatform(FName(*Format)) == ShaderPlatform)
		{
			return true;
		}
	}
	return false;
#endif
}
#endif // PLATFORM_MAC

static bool InitAppleDynamicRHIOptions(FAppleDynamicRHIOptions* Options)
{
	Options->ForceSM5                 = FParse::Param(FCommandLine::Get(), TEXT("sm5"));
	Options->ForceSM6                 = FParse::Param(FCommandLine::Get(), TEXT("sm6"));
	Options->PreferES31               = FPlatformDynamicRHI::ShouldPreferFeatureLevelES31() && !(Options->ForceSM5 || Options->ForceSM6);
	Options->ForceMTL                 = FParse::Param(FCommandLine::Get(), TEXT("mtl"));
#if PLATFORM_MAC
	Options->ForceES31                = FParse::Param(FCommandLine::Get(), TEXT("es31"));
	// Requested here so the device profile sees it; Metal would otherwise apply this preview level after the profile is chosen.
	Options->PreviewES31              = !GIsEditor && (FParse::Param(FCommandLine::Get(), TEXT("FeatureLevelES31")) || FParse::Param(FCommandLine::Get(), TEXT("FeatureLevelES3_1")));

	if ((Options->ForceES31 || Options->PreviewES31 || Options->PreferES31) && !IsShaderPlatformTargeted(SP_METAL_ES3_1))
	{
		UE_LOGF(LogRHI, Log, "ES3.1 was requested but is not targeted by this build, using the default feature level");
		Options->ForceES31   = 0;
		Options->PreviewES31 = 0;
		Options->PreferES31  = 0;
	}
#endif

	return ValidateAppleDynamicRHIOptions(Options);
}

static inline bool ShouldUseShaderModelPreference(const FAppleDynamicRHIOptions& Options)
{
	return (0 != (Options.ForceSM5 | Options.ForceSM6 | Options.PreferES31 | Options.ForceES31 | Options.PreviewES31));
}

#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH && PLATFORM_MAC
/** Whether a saved ES3.1 preference can boot SM6 and let RFLS apply ES3.1 after startup, keeping SM6 reachable without a restart. */
static bool CanBootSM6ForPreferredES31()
{
	if (!RHIIsRuntimeFeatureLevelSwitchAllowedAtBoot())
	{
		return false;
	}

	bool bSupportsSM6 = false;
	if (@available(macOS 15.0, *))
	{
		bSupportsSM6 = true;
	}
	if (!bSupportsSM6)
	{
		return false;
	}

	// Engine startup disables runtime feature-level switching without cooked shader libraries, which would strand the boot at SM6.
	if (!FPlatformProperties::RequiresCookedData())
	{
		return false;
	}

	TArray<FString> TargetedShaderFormats;
	FPlatformDynamicRHI::AddTargetedShaderFormats(TargetedShaderFormats);

	bool bSM6Targeted = false;
	bool bES31Targeted = false;
	for (const FString& Format : TargetedShaderFormats)
	{
		const EShaderPlatform TargetedPlatform = ShaderFormatToLegacyShaderPlatform(FName(*Format));
		bSM6Targeted |= (TargetedPlatform == SP_METAL_SM6);
		bES31Targeted |= (TargetedPlatform == SP_METAL_ES3_1);
	}
	return bSM6Targeted && bES31Targeted;
}
#endif // WITH_RUNTIME_FEATURE_LEVEL_SWITCH && PLATFORM_MAC

static void ComputeRequestedFeatureLevel(const FAppleDynamicRHIOptions& Options, ERHIFeatureLevel::Type& RequestedFeatureLevel)
{
	if (!ShouldUseShaderModelPreference(Options))
	{
		TArray<FString> TargetedShaderFormats;

		FPlatformDynamicRHI::AddTargetedShaderFormats(TargetedShaderFormats);

		if (TargetedShaderFormats.Num() > 0)
		{
            // Pick the highest targeted shader format
            for(const FString& Format : TargetedShaderFormats)
            {
                FName ShaderFormatName(*Format);
                EShaderPlatform TargetedPlatform = ShaderFormatToLegacyShaderPlatform(ShaderFormatName);
                ERHIFeatureLevel::Type FeatureLevel = GetMaxSupportedFeatureLevel(TargetedPlatform);
                
                if(FeatureLevel > RequestedFeatureLevel || RequestedFeatureLevel == ERHIFeatureLevel::Num)
                {
                    RequestedFeatureLevel = FeatureLevel;
                }
            }
		}
		else
		{
			FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("MetalMissingTargetError", "No Targeted RHI is set for this project, defaulting to SM5"));
			RequestedFeatureLevel = ERHIFeatureLevel::SM5;
		}
	}
	else
	{
		// A forced ES3.1 wins over -sm5/-sm6, matching the Metal RHI's own priority.
		if (Options.ForceES31 || Options.PreviewES31 || (Options.PreferES31 && !Options.ForceSM5 && !Options.ForceSM6))
		{
			RequestedFeatureLevel = ERHIFeatureLevel::ES3_1;

#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH && PLATFORM_MAC
			if (!Options.ForceSM5 && !Options.PreviewES31 && CanBootSM6ForPreferredES31())
			{
				if (Options.ForceES31)
				{
					UE_LOGF(LogRHI, Log, "Forced ES3.1 selects the rendered level: booting SM6, runtime feature-level switching applies ES3.1 after startup. Add -NoRFLS for a native ES3.1 boot");
				}
				else
				{
					UE_LOGF(LogRHI, Log, "PreferredFeatureLevel es31 kept for the title, but booting at SM6: runtime feature-level switching is enabled and applies ES3.1 after startup");
				}
				RequestedFeatureLevel = ERHIFeatureLevel::SM6;
				GRuntimeFeatureLevelOverride = ERHIFeatureLevel::ES3_1;
			}
#endif
		}
		else if (Options.ForceSM6)
		{
			RequestedFeatureLevel = ERHIFeatureLevel::SM6;
		}
		else
		{
			check(Options.ForceSM5 != 0);
			RequestedFeatureLevel = ERHIFeatureLevel::SM5;
		}
	}

	check(RequestedFeatureLevel != ERHIFeatureLevel::Num);
}

#if PLATFORM_MAC
/** The level the Metal RHI creates when SM6 is unavailable: SM5 when targeted, otherwise ES3.1. */
static ERHIFeatureLevel::Type GetSM6FallbackFeatureLevel()
{
	return IsShaderPlatformTargeted(SP_METAL_SM5) ? ERHIFeatureLevel::SM5 : ERHIFeatureLevel::ES3_1;
}
#endif // PLATFORM_MAC

static IDynamicRHIModule* LoadDynamicRHIModule(ERHIFeatureLevel::Type& RequestedFeatureLevel)
{
	IDynamicRHIModule*      DynamicRHIModule = nullptr;
	FAppleDynamicRHIOptions Options          = { .All = 0 };

	// Make sure the DDSPI is initialized before we try and read from it
	FGenericDataDrivenShaderPlatformInfo::Initialize();

	if (!InitAppleDynamicRHIOptions(&Options))
	{
		return nullptr;
	}

	ComputeRequestedFeatureLevel(Options, RequestedFeatureLevel);

	DynamicRHIModule = &FModuleManager::LoadModuleChecked<IDynamicRHIModule>(TEXT("MetalRHI"));

#if PLATFORM_MAC
	if (RequestedFeatureLevel == ERHIFeatureLevel::SM6 && !DynamicRHIModule->IsSupported(ERHIFeatureLevel::SM6))
	{
		RequestedFeatureLevel = GetSM6FallbackFeatureLevel();

#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
		if (GRuntimeFeatureLevelOverride == ERHIFeatureLevel::ES3_1)
		{
			UE_LOGF(LogRHI, Log, "SM6 is not supported on this device: boot promotion for runtime feature-level switching voided, booting at the requested ES3.1");
			GRuntimeFeatureLevelOverride = ERHIFeatureLevel::Num;
			RequestedFeatureLevel = ERHIFeatureLevel::ES3_1;
		}
#endif

		UE_LOGF(LogRHI, Log, "SM6 is not supported on this device, falling back to %ls", *LexToString(RequestedFeatureLevel));
	}
#endif

	return DynamicRHIModule;
}


//------------------------------------------------------------------------------
// MARK: - Dynamic RHI API
//

FDynamicRHI* PlatformCreateDynamicRHI()
{
	FDynamicRHI*           DynamicRHI            = nullptr;
	IDynamicRHIModule*     DynamicRHIModule      = nullptr;
	ERHIFeatureLevel::Type RequestedFeatureLevel = ERHIFeatureLevel::Num;

	if (nullptr != (DynamicRHIModule = LoadDynamicRHIModule(RequestedFeatureLevel)))
	{
		DynamicRHI = DynamicRHIModule->CreateRHI(RequestedFeatureLevel);

		// The Feature Level is known after creating the RHI
		FString FeatureLevelName;
		GetFeatureLevelName(GMaxRHIFeatureLevel, FeatureLevelName);
		FString BindlessStatus = " ";
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
		BindlessStatus = GRHIGlobals.bSupportsBindless ? TEXT(" Bindless ") : TEXT(" Bindful ");
#endif
		FApp::SetGraphicsRHI(FString::Printf(TEXT("Metal%s(%s)"), *BindlessStatus, *FeatureLevelName));
	}

	return DynamicRHI;
}

const TCHAR* GetSelectedDynamicRHIModuleName(bool bCleanup)
{
	check(FApp::CanEverRender());

	ERHIFeatureLevel::Type FeatureLevel = GMaxRHIFeatureLevel;
	if (!GDynamicRHI)
	{
		FeatureLevel = ERHIFeatureLevel::Num;
		IDynamicRHIModule* DynamicRHIModule = LoadDynamicRHIModule(FeatureLevel);
		check(DynamicRHIModule);
		if (bCleanup)
		{
			FModuleManager::Get().UnloadModule(TEXT("MetalRHI"));
		}
	}

	return FeatureLevel == ERHIFeatureLevel::ES3_1 ? TEXT("ES31_MetalRHI") : TEXT("MetalRHI");
}

#undef LOCTEXT_NAMESPACE
