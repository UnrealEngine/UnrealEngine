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
 * Compiles the manifest and archives into the runtime .locres and .locmeta files.
 * The GenerateTextLocalizationResource commandlet forwards to it; needs no editor.
 */
class FTextLocalizationResourceStep : public IStep
{
public:
	virtual EStepPhase GetPhase() const override
	{
		return EStepPhase::Compile;
	}

	virtual bool CanParallelize() const override
	{
		return true;
	}

	/** Compiling reads the archives and writes .locres and .locmeta, all of it through WriteFileIfModified. */
	virtual bool ShouldRunInDryRun() const override
	{
		return true;
	}

	/** Named as the commandlet it was moved out of, as the logs have always named it. */
	virtual FString GetDisplayName() const override
	{
		return TEXT("GenerateTextLocalizationResourceCommandlet");
	}

	UE_API virtual bool Run(const FStepContext& Context) override;
};

}

#undef UE_API
