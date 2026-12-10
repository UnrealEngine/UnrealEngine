// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Commandlets/GenerateTextLocalizationReportCommandlet.h"

#include "LocalizationStepTextLocalizationReport.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GenerateTextLocalizationReportCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogGenerateTextLocalizationReportCommandlet, Log, All);
namespace GenerateTextLocalizationReportCommandlet
{
	static constexpr int32 LocalizationLogIdentifier = 304;
}

UGenerateTextLocalizationReportCommandlet::UGenerateTextLocalizationReportCommandlet(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

/**
 *	Forwards to UE::Localization::Pipeline::FTextLocalizationReportStep, which holds the work so it can also run from a
 *	headless host. The -run=GenerateTextLocalizationReport entry point works exactly as before.
 */
int32 UGenerateTextLocalizationReportCommandlet::Main(const FString& Params)
{
	// Parse command line - we're interested in the param vals
	TArray<FString> Tokens;
	TArray<FString> Switches;
	TMap<FString, FString> ParamVals;
	UCommandlet::ParseCommandLine(*Params, Tokens, Switches, ParamVals);

	// Set config file.
	const FString* ParamVal = ParamVals.Find(FString(TEXT("Config")));
	FString GatherTextConfigPath;

	// A missing config is only logged here, as it always has been: the source path the step then cannot read fails the run
	if ( ParamVal )
	{
		GatherTextConfigPath = *ParamVal;
	}
	else
	{
		UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Error, "No config specified.",
			("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
		);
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
		UE_LOGFMT(LogGenerateTextLocalizationReportCommandlet, Error, "No config section specified.",
			("id", GenerateTextLocalizationReportCommandlet::LocalizationLogIdentifier)
		);
		return -1;
	}

	return Step.Run(MakeStepContext(GatherTextConfigPath, SectionName, Params, Switches, ParamVals)) ? 0 : -1;
}
