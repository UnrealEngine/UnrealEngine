// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "LocalizationConfigReader.h"
#include "LocalizationStepPhase.h"
#include "LocalizationSteps.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/** Which halves of the portable object step a config section asks for. */
struct FPortableObjectStepMode
{
	bool bImport = false;
	bool bExport = false;

	bool IsAnythingRequested() const
	{
		return bImport || bExport;
	}
};

/**
 * Imports .po files into the .archive files, and/or exports them back out, according to bImportLoc and bExportLoc.
 * The InternationalizationExport commandlet forwards to it; needs no editor.
 */
class FPortableObjectStep : public IStep
{
public:
	/** Reads bImportLoc and bExportLoc, as the step's phase depends on which half was asked for. */
	UE_API virtual bool ConfigurePhase(const FStepContext& Context) override;

	/** As above, from the config alone, for a host that has nothing else to give yet. */
	UE_API bool ConfigurePhase(const FConfigReader& Config);

	UE_API virtual EStepPhase GetPhase() const override;

	virtual bool CanParallelize() const override
	{
		return true;
	}

	/** Reads .po files and writes .archive files, or the reverse, with no revision control and no vendor. In a dry run
	 * those writes go to _dryrun files, which later steps read instead. */
	virtual bool ShouldRunInDryRun() const override
	{
		return true;
	}

	/** Named as the commandlet it was moved out of, as the logs have always named it. */
	virtual FString GetDisplayName() const override
	{
		return TEXT("InternationalizationExportCommandlet");
	}

	UE_API virtual bool Run(const FStepContext& Context) override;

private:
	FPortableObjectStepMode Mode;
};

}

#undef UE_API
