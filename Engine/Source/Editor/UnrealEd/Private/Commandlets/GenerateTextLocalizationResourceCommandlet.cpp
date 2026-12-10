// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Commandlets/GenerateTextLocalizationResourceCommandlet.h"

#include "LocalizationStepTextLocalizationResource.h"
#include "Logging/LogMacros.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GenerateTextLocalizationResourceCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogGenerateTextLocalizationResourceCommandlet, Log, All);

UGenerateTextLocalizationResourceCommandlet::UGenerateTextLocalizationResourceCommandlet(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

/**
 *	Forwards to UE::Localization::Pipeline::FTextLocalizationResourceStep, which holds the work so it can also run from a
 *	headless host. The -run=GenerateTextLocalizationResource entry point works exactly as before.
 */
int32 UGenerateTextLocalizationResourceCommandlet::Main(const FString& Params)
{
	// Parse command line - we're interested in the param vals
	TArray<FString> Tokens;
	TArray<FString> Switches;
	TMap<FString, FString> ParamVals;
	UCommandlet::ParseCommandLine(*Params, Tokens, Switches, ParamVals);

	// Set config file.
	const FString* ParamVal = ParamVals.Find(FString(TEXT("Config")));
	FString GatherTextConfigPath;

	if ( ParamVal )
	{
		GatherTextConfigPath = *ParamVal;
	}
	else
	{
		UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Error, "No config specified.");
		return -1;
	}

	// Set config section.
	ParamVal = ParamVals.Find(FString(TEXT("Section")));
	FString SectionName;

	if ( ParamVal )
	{
		SectionName = *ParamVal;
	}
	else
	{
		UE_LOGF(LogGenerateTextLocalizationResourceCommandlet, Error, "No config section specified.");
		return -1;
	}

	return Step.Run(MakeStepContext(GatherTextConfigPath, SectionName, Params, Switches, ParamVals)) ? 0 : -1;
}
