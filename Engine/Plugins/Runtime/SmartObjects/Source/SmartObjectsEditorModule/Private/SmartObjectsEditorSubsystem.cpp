// Copyright Epic Games, Inc. All Rights Reserved.

#include "SmartObjectsEditorSubsystem.h"
#include "Editor.h"
#include "EditorBuildUtils.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "WorldPartitionSmartObjectCollectionBuilder.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SmartObjectsEditorSubsystem)

void USmartObjectsEditorSubsystem::BuildWorldPartitionCollections(UWorld* World) const
{
	if (World == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pass the World Partition world to build; got None."));
		return;
	}

	if (World->IsGameWorld())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Smart Object collections are built for the editor world, not for a play session."));
		return;
	}

	// Opening the blank map the build starts from would end the play session.
	if (GEditor->PlayWorld != nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Stop the play session first; the Smart Object collection build reloads the map."));
		return;
	}

	if (!UWorldPartitionSmartObjectCollectionBuilder::CanBuildCollections(World, NAME_None))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("World '%s' is not a World Partition world; rebuild its collection with ASmartObjectPersistentCollection.RebuildCollection."),
			*World->GetName()));
		return;
	}

	// The Build menu builds the open map; building another world would unload the open map and load that one.
	const UWorld* OpenWorld = GEditor->GetEditorWorldContext().World();
	if (World != OpenWorld)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Pass the world open in the editor ('%s'); got '%s'."),
			*GetNameSafe(OpenWorld), *World->GetName()));
		return;
	}

	// The build loads the map from disk in a separate process.
	if (!FPackageName::DoesPackageExist(World->GetPackage()->GetName()))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Save map '%s' first; the build loads it from disk."), *World->GetName()));
		return;
	}

	// The build reloads the map, and with unsaved map changes the editor would first ask, in a modal dialog, whether to save them.
	TArray<UPackage*> DirtyWorldPackages;
	FEditorFileUtils::GetDirtyWorldPackages(DirtyWorldPackages);
	if (!DirtyWorldPackages.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Save or discard the changes to %d map package(s) first; the build reloads the map."), DirtyWorldPackages.Num()));
		return;
	}

	if (UWorldPartitionSmartObjectCollectionBuilder::BuildCollections(World, NAME_None) != EEditorBuildResult::Success)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The Smart Object collection build failed or was cancelled; see WPSmartObjectCollectionBuilderLog.txt."));
	}
}
