// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetDefinition_PropertyInterface.h"

#include "Misc/MessageDialog.h"
#include "PropertyInterfaceBlueprint.h"
#include "PropertyInterfaceEditor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDefinition_PropertyInterface)

#define LOCTEXT_NAMESPACE "AssetTypeActions"

UAssetDefinition_PropertyInterface::UAssetDefinition_PropertyInterface() = default;
UAssetDefinition_PropertyInterface::~UAssetDefinition_PropertyInterface() = default;

FText UAssetDefinition_PropertyInterface::GetAssetDisplayName() const
{
	return LOCTEXT("AssetTypeActions_PropertyInterface", "Property Interface");
}

FLinearColor UAssetDefinition_PropertyInterface::GetAssetColor() const
{
	return FLinearColor(FColor(103, 206, 218));
}

TSoftClassPtr<> UAssetDefinition_PropertyInterface::GetAssetClass() const
{
	return UPropertyInterfaceBlueprint::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_PropertyInterface::GetAssetCategories() const
{
	static FAssetCategoryPath Category = EAssetCategoryPaths::Misc;
	return MakeArrayView(&Category, 1);
}

EAssetCommandResult UAssetDefinition_PropertyInterface::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	EToolkitMode::Type Mode = OpenArgs.GetToolkitMode();

	EAssetCommandResult Result = EAssetCommandResult::Unhandled;

	for (UBlueprint* Blueprint : OpenArgs.LoadObjects<UBlueprint>())
	{
		if (Blueprint && Blueprint->SkeletonGeneratedClass && Blueprint->GeneratedClass) //TODOYO Check those tests!
		{
			TSharedRef<FPropertyInterfaceEditor> NewPropertyInterfaceEditor = MakeShared<FPropertyInterfaceEditor>();

			const bool bShouldOpenInDefaultsMode = false;
			TArray<UBlueprint*> Blueprints;
			Blueprints.Add(Blueprint);

			NewPropertyInterfaceEditor->InitPropertyInterfaceEditor(Mode, OpenArgs.ToolkitHost, Blueprints, bShouldOpenInDefaultsMode);
		}
		else
		{
			FMessageDialog::Open( EAppMsgType::Ok, LOCTEXT("FailedToLoadPropertyInterface", "Property Interface could not be loaded because it derives from an invalid class."));
		}

		Result = EAssetCommandResult::Handled;
	}

	return Result;
}

EAssetCommandResult UAssetDefinition_PropertyInterface::PerformAssetDiff(const FAssetDiffArgs& DiffArgs) const
{
/*
	const UBlueprint* OldBlueprint = Cast<UBlueprint>(DiffArgs.OldAsset);
	const UBlueprint* NewBlueprint = Cast<UBlueprint>(DiffArgs.NewAsset);
	UClass* AssetClass = GetAssetClass().Get();
	SBlueprintDiff::CreateDiffWindow(OldBlueprint, NewBlueprint, DiffArgs.OldRevision, DiffArgs.NewRevision, AssetClass);
	return EAssetCommandResult::Handled;
*/
	return EAssetCommandResult::Unhandled; //TODOYO: need to support?
}

FText UAssetDefinition_PropertyInterface::GetAssetDescription(const FAssetData& AssetData) const
{
	FString Description = AssetData.GetTagValueRef<FString>( GET_MEMBER_NAME_CHECKED( UBlueprint, BlueprintDescription ) );
	if ( !Description.IsEmpty() )
	{
		Description.ReplaceInline( TEXT( "\\n" ), TEXT( "\n" ) );
		return FText::FromString( MoveTemp(Description) );
	}

	return LOCTEXT("PropertyInterfaceAsset_Desc", "Represents a Property Interface asset, which is an object meant to transfer variable between Verse and feedback system (UMG,...).");
}

#undef LOCTEXT_NAMESPACE
