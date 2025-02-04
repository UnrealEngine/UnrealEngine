// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils.h"

#include "CaptureSourceFrameworkModule.h"

#define LOCTEXT_NAMESPACE "LiveLinkHubCaptureSourceWidgets_Utils"

DEFINE_LOG_CATEGORY(LogLiveLinkHubCaptureSourceWidgets);

namespace UE::CaptureManager
{
static const FText AlreadyExistsText = LOCTEXT("AlreadyExists", "Already exists");

static bool SourceNameAlreadyExists(const FString& SourceName)
{
	FCaptureSourceFrameworkModule& Module = FModuleManager::LoadModuleChecked<FCaptureSourceFrameworkModule>("CaptureSourceFramework");
	FCaptureSourceManager& CaptureSourceManager = Module.GetCaptureSourceManager();

	for (const FCaptureSourceId& CaptureSourceId : CaptureSourceManager.GetCaptureSourceIds())
	{
		const FCaptureSourceHandle CaptureSource = CaptureSourceManager.GetCaptureSource(CaptureSourceId);

		if (CaptureSource.GetName() == SourceName)
		{
			return true;
		}
	}

	return false;
}

bool ValidateCaptureSourceName(const FText& InSourceName, FText& OutErrorMessage)
{
	if (InSourceName.IsEmpty())
	{
		// Don't populate the error message, this is a common enough situation that reporting it as an error would be annoying, it is still invalid 
		// but the user already knows this, as the creation button gets disabled as a result.
		return false;
	}

	const FString SourceName = InSourceName.ToString();

	if (!FName::IsValidXName(SourceName, INVALID_OBJECTNAME_CHARACTERS INVALID_LONGPACKAGE_CHARACTERS, &OutErrorMessage, &InSourceName))
	{
		return false;
	}

	if (SourceNameAlreadyExists(SourceName))
	{
		OutErrorMessage = AlreadyExistsText;
		return false;
	}

	return true;
}

}

#undef LOCTEXT_NAMESPACE