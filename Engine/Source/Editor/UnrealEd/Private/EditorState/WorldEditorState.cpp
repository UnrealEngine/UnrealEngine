// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorState/WorldEditorState.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Misc/MessageDialog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WorldEditorState)

#define LOCTEXT_NAMESPACE "WorldEditorState"

UWorldEditorState::UWorldEditorState(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

FText UWorldEditorState::GetCategoryText() const
{
	return FText(LOCTEXT("WorldEditorStateCategoryText", "World"));
}

TSoftObjectPtr<UWorld> UWorldEditorState::GetStateWorld() const
{
	return World;
}

bool UWorldEditorState::CaptureState()
{
	// Set the current world.
	World = (UWorld*)GWorld;
	return true;
}

bool UWorldEditorState::RestoreState() const
{
	if (World.IsNull())
	{
		return false;
	}

	UWorld* CurrentWorld = GWorld;
	UWorld* TargetWorld = Cast<UWorld>(World.ToSoftObjectPath().ResolveObject());

	// Already in the right world.
	if (CurrentWorld == TargetWorld)
	{
		return true;
	}

	// If there are any unsaved changes to the current level, see if the user wants to save those first
	// If they do not wish to save, then we will bail out of opening this asset.
	constexpr bool bPromptUserToSave = true;
	constexpr bool bSaveMapPackages = true;
	constexpr bool bSaveContentPackages = true;
	if (FEditorFileUtils::SaveDirtyPackages(bPromptUserToSave, bSaveMapPackages, bSaveContentPackages))
	{
		if (TargetWorld != nullptr)
		{
			// Validate that Asset was saved or isn't loaded meaning it can be loaded
			if (TargetWorld->GetPackage() == nullptr)
			{
				FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("CannotOpenNotInPackage", "World ({0}) is not in a package and cannot be opened."), FText::FromString(TargetWorld->GetFullName())));
				return false;
			}

			if (TargetWorld->GetPackage()->HasAnyPackageFlags(PKG_NewlyCreated))
			{
				FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("CannotOpenNewlyCreatedMapWithoutSaving", "The world you are trying to open needs to be saved first."));
				return false;
			}
		}
	}
	else
	{
		return false;
	}

	const bool bLoadAsTemplate = false;
	const bool bShowProgress = true;
	return FEditorFileUtils::LoadMap(FPackageName::LongPackageNameToFilename(World.GetLongPackageName(), FPackageName::GetMapPackageExtension()), bLoadAsTemplate, bShowProgress);
}
	
UWorldDependantEditorState::UWorldDependantEditorState(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

UWorld* UWorldDependantEditorState::GetStateWorld() const
{
	return GWorld;
}

TArray<TSubclassOf<UEditorState>> UWorldDependantEditorState::GetDependencies() const
{
	return { UWorldEditorState::StaticClass() };
}

#undef LOCTEXT_NAMESPACE
