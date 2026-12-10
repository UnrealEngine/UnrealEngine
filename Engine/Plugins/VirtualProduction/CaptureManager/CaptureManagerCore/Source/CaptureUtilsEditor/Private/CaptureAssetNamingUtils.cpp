// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CaptureAssetNamingUtils.h"

#include "Asset/CaptureAssetSanitization.h"
#include "AssetToolsModule.h"
#include "Containers/VersePathFwd.h"
#include "IAssetTools.h"

namespace UE::CaptureManager
{

bool IsAllowedProjectAssetName(const FString& InAssetName, FText* OutErrorMessage)
{
	check(IsInGameThread());
	if (!UE::Core::ShouldEnforceVerseIdentifierNames())
	{
		return true;
	}
	return FAssetToolsModule::GetModule().Get().IsNameAllowed(InAssetName, OutErrorMessage);
}

bool IsAllowedProjectPackagePath(const FString& InPackagePath, FString* OutInvalidSegment, FText* OutErrorMessage)
{
	check(IsInGameThread());
	if (!UE::Core::ShouldEnforceVerseIdentifierNames())
	{
		return true;
	}

	if (InPackagePath.IsEmpty() || InPackagePath[0] != TEXT('/'))
	{
		return true;
	}

	TArray<FString> Segments;
	InPackagePath.ParseIntoArray(Segments, TEXT("/"), true);
	if (Segments.Num() <= 1)
	{
		return true;
	}

	// Skip the mount point (Segments[0], e.g. a UEFN project GUID root), matching UValkyrieValidator_AssetName.
	IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
	for (int32 Index = 1; Index < Segments.Num(); ++Index)
	{
		FText ErrorMessage;
		if (!AssetTools.IsNameAllowed(Segments[Index], &ErrorMessage))
		{
			if (OutInvalidSegment)
			{
				*OutInvalidSegment = Segments[Index];
			}
			if (OutErrorMessage)
			{
				*OutErrorMessage = MoveTemp(ErrorMessage);
			}
			return false;
		}
	}

	return true;
}

void SanitizeAssetNameForProject(FString& InOutName, const FString::ElementType InReplaceWith)
{
	check(IsInGameThread());

	SanitizeAssetName(InOutName, InReplaceWith);

	if (!UE::Core::ShouldEnforceVerseIdentifierNames())
	{
		return;
	}

	// Only run IAssetTools::SanitizeName when disallowed so valid names keep their formatting intact.
	IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
	if (!AssetTools.IsNameAllowed(InOutName))
	{
		AssetTools.SanitizeName(InOutName);
		// Re-run character sanitization in case a delegate reintroduced invalid characters.
		SanitizeAssetName(InOutName, InReplaceWith);
	}
}

void SanitizePackagePathForProject(FString& InOutPath, const FString::ElementType InReplaceWith)
{
	check(IsInGameThread());

	SanitizePackagePath(InOutPath, InReplaceWith);

	if (!UE::Core::ShouldEnforceVerseIdentifierNames())
	{
		return;
	}

	if (InOutPath.IsEmpty() || InOutPath[0] != TEXT('/'))
	{
		return;
	}

	TArray<FString> Segments;
	InOutPath.ParseIntoArray(Segments, TEXT("/"), true);
	if (Segments.Num() <= 1)
	{
		return;
	}

	// Keep the mount point (Segments[0], e.g. a UEFN project GUID root) untouched, matching UValkyrieValidator_AssetName.
	IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
	bool bModified = false;
	for (int32 Index = 1; Index < Segments.Num(); ++Index)
	{
		FString& Segment = Segments[Index];
		if (!AssetTools.IsNameAllowed(Segment))
		{
			AssetTools.SanitizeName(Segment);
			SanitizeAssetName(Segment, InReplaceWith);
			bModified = true;
		}
	}

	if (bModified)
	{
		InOutPath = TEXT("/") + FString::Join(Segments, TEXT("/"));
	}
}

} // namespace UE::CaptureManager
