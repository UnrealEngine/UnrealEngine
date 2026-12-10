// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "LocalizationStepPhase.h"
#include "LocalizationSteps.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/**
 * Writes the word count and conflict reports for a target, according to bWordCountReport and bConflictReport.
 * The GenerateTextLocalizationReport commandlet forwards to it; needs no editor despite having lived in UnrealEd.
 */
class FTextLocalizationReportStep : public IStep
{
public:
	/** Finalize, so it reports on what every other step has already done: the conflict report in particular is filled
	 * in by the gather steps as they run. */
	virtual EStepPhase GetPhase() const override
	{
		return EStepPhase::Finalize;
	}

	virtual bool CanParallelize() const override
	{
		return true;
	}

	/** Surfacing conflicts without changing anything is most of what a dry run is for. Its reports go to _dryrun files,
	 * so the checked-in ones are left alone. */
	virtual bool ShouldRunInDryRun() const override
	{
		return true;
	}

	/** Named as the commandlet it was moved out of, as the logs have always named it. */
	virtual FString GetDisplayName() const override
	{
		return TEXT("GenerateTextLocalizationReportCommandlet");
	}

	UE_API virtual bool Run(const FStepContext& Context) override;
};

}

#undef UE_API
