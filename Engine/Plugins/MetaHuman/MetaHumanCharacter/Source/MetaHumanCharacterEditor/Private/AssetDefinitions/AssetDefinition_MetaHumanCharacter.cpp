// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_MetaHumanCharacter.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterAssetEditor.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterAnalytics.h"
#include "ThumbnailRendering/SceneThumbnailInfo.h"


#define LOCTEXT_NAMESPACE "MetaHumanCharacter"

FText UAssetDefinition_MetaHumanCharacter::GetAssetDisplayName() const
{
	return LOCTEXT("MetaHumanCharacterDisplayName", "MetaHuman Character");
}

FLinearColor UAssetDefinition_MetaHumanCharacter::GetAssetColor() const
{
	return FColor::Orange;
}

TSoftClassPtr<UObject> UAssetDefinition_MetaHumanCharacter::GetAssetClass() const
{
	return UMetaHumanCharacter::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_MetaHumanCharacter::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = { FAssetCategoryPath{ LOCTEXT("MetaHumanAssetCategoryPath", "MetaHuman") } };
	return Categories;
}

UThumbnailInfo* UAssetDefinition_MetaHumanCharacter::LoadThumbnailInfo(const FAssetData& InAssetData) const
{
	return UE::Editor::FindOrCreateThumbnailInfo(InAssetData.GetAsset(), USceneThumbnailInfo::StaticClass());
}

EAssetCommandResult UAssetDefinition_MetaHumanCharacter::OpenAssets(const FAssetOpenArgs& InOpenArgs) const
{
	if (UMetaHumanCharacter* MetaHumanCharacter = InOpenArgs.LoadFirstValid<UMetaHumanCharacter>())
	{
		if (!MetaHumanCharacter->IsCharacterValid())
		{
			UE_LOG(LogMetaHumanCharacterEditor, Error, TEXT("Failed to open character asset editor, as %s is not valid"), *MetaHumanCharacter->GetFullName());
			return EAssetCommandResult::Unhandled;
		}

		UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

		if (!Subsystem->TryAddObjectToEdit(MetaHumanCharacter))
		{
			UE_LOG(LogMetaHumanCharacterEditor, Error, TEXT("Failed to create editing state for %s. The asset may be corrupted."), *MetaHumanCharacter->GetFullName());
			return EAssetCommandResult::Unhandled;
		}

		UMetaHumanCharacterAssetEditor* MetaHumanCharacterEditor = NewObject<UMetaHumanCharacterAssetEditor>(GetTransientPackage(), NAME_None, RF_Transient);
		MetaHumanCharacterEditor->SetObjectToEdit(MetaHumanCharacter);
		MetaHumanCharacterEditor->Initialize();

		UE::MetaHuman::Analytics::RecordOpenCharacterEditorEvent(MetaHumanCharacter);

		return EAssetCommandResult::Handled;
	}

	return EAssetCommandResult::Unhandled;
}

#undef LOCTEXT_NAMESPACE