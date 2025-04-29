// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetTypeActions/AssetTypeActions_MediaProfile.h"

#include "AssetEditor/MediaProfileEditor.h"
#include "AssetEditor/MediaProfileEditorToolkit.h"
#include "Profile/MediaProfile.h"

#define LOCTEXT_NAMESPACE "MediaProfileEditor"

/** Feature flag for the new media profile editor */
static TAutoConsoleVariable<bool> CVarUseNewMediaProfileEditor(
	TEXT("MediaProfile.UseNewMediaProfileEditor"), false,
	TEXT("(Experimental) If true, the new media profile editor will be used when opening media profile assets.")
	TEXT("If false (default), the existing media profile editor will be used."),
	ECVF_Default);

FText FAssetTypeActions_MediaProfile::GetName() const
{
	return LOCTEXT("AssetTypeActions_MediaProfile", "Media Profile");
}

UClass* FAssetTypeActions_MediaProfile::GetSupportedClass() const
{
	return UMediaProfile::StaticClass();
}

void FAssetTypeActions_MediaProfile::OpenAssetEditor(const TArray<UObject*>& InObjects, TSharedPtr<class IToolkitHost> EditWithinLevelEditor)
{
	for (UObject* Obj : InObjects)
	{
		if (UMediaProfile* Asset = Cast<UMediaProfile>(Obj))
		{
			const bool bUseNewMediaProfileEditor = CVarUseNewMediaProfileEditor.GetValueOnAnyThread();
			if (bUseNewMediaProfileEditor)
			{
				FMediaProfileEditor::CreateMediaProfileEditor(EToolkitMode::Standalone, EditWithinLevelEditor, Asset);
			}
			else
			{
				FMediaProfileEditorToolkit::CreateEditor(EToolkitMode::Standalone, EditWithinLevelEditor, Asset);
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
