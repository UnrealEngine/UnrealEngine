// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stylization/StylizationPipeline.h"

#include "Stylization/FNv1ReprojectionPrivate.h"
#include "Stylization/LipCoveragePrivate.h"
#include "StylizationLog.h"

DEFINE_LOG_CATEGORY(LogTextureSynthesisStylization);

namespace UE::TextureSynthesis::Stylization
{
void WaitForDefaultBuilds()
{
	WaitForDefaultFNv1SamplingMapBuild();
	WaitForDefaultLipCoverageLoad();
}

bool ValidateStylizationSettings(const FStylizationPipelineSettings& Settings, const FLipCoverage* Coverage, const FFNv1SamplingMap* Map, FString& OutError)
{
	if (!Settings.Base.Validate(OutError))
	{
		return false;
	}
	const FIntPoint PreparedSize(PreparedImageSize, PreparedImageSize);
	if (Settings.bApplyLips)
	{
		if (!Coverage)
		{
			OutError = TEXT("The lip stage needs the lip coverage.");
			return false;
		}
		if (Coverage->Size != PreparedSize)
		{
			OutError = FString::Printf(TEXT("The lip coverage must be %d x %d, the size of the prepared image."), PreparedImageSize, PreparedImageSize);
			return false;
		}
		if (!Settings.Lips.Validate(*Coverage, OutError))
		{
			return false;
		}
	}
	if (Settings.bReproject)
	{
		if (!Map)
		{
			OutError = TEXT("The reprojection needs the FNv1 sampling map.");
			return false;
		}
		if (!IsFNv1SamplingMapComplete(*Map))
		{
			OutError = TEXT("The FNv1 sampling map is not complete: it needs a positive size and one source UV and one coverage value per texel.");
			return false;
		}
	}
	return true;
}
}
