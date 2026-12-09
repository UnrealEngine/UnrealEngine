// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Operations/DragAndDrop/ActorUtilities.h"
#include "Operations/DragAndDrop/CVars.h"
#include "Operations/DragAndDrop/RegisterDropOperations.h"

#include "ActorFactories/ActorFactory.h"
#include "DataStorage/Features.h"
#include "DragAndDrop/DropOperationInput.h"
#include "DragAndDrop/DropOperationSystem.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Elements/Actor/ActorElementData.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EntityPlacementFactory.h"
#include "Factories/AssetFactoryInterface.h"
#include "Modules/ModuleManager.h"
#include "Operations/DragAndDrop/AssetUtilities.h"
#include "Selection.h"
#include "Subsystems/PlacementSubsystem.h"
#include "TedsOperationColumns.h"
#include "UnrealEdGlobals.h"

#define LOCTEXT_NAMESPACE "DragAndDrop_PlacementSubsystemOperations"

namespace UE::Editor::DataStorage::Operations
{
	
namespace PlacementSubsystemOperations_Private
{

static bool IsValidFactory(const TScriptInterface<IAssetFactoryInterface>& Factory)
{
	// We don't want to place entities through this workflow.
	return Factory && !Factory.GetObject()->IsA<UEntityPlacementFactory>();
}
	
static bool Probe(const ICoreProvider& Storage, RowHandle InputRow)
{
	if (UPlacementSubsystem* Subsystem = GEditor->GetEditorSubsystem<UPlacementSubsystem>())
	{
		if (const FAssetData* AssetData = Utilities::GetSourceAssetData(Storage, InputRow))
		{
			const TScriptInterface<IAssetFactoryInterface> Factory = Subsystem->FindAssetFactoryFromAssetData(*AssetData);
			return IsValidFactory(Factory) && Subsystem->PassesPlacementRestrictions(*AssetData, Factory.GetObject());
		}
	}
	return false;
}
	
static TArray<TNotNull<AActor*>> ToActorsFromElements(const TArray<FTypedElementHandle>& Elements)
{
	TArray<TNotNull<AActor*>> Actors;
	Actors.Reserve(Elements.Num());
	for (const FTypedElementHandle& Element : Elements)
	{
		if (AActor* Actor = ActorElementDataUtil::GetActorFromHandle(Element, true))
		{
			Actors.Add(Actor);
		}
	}
	return Actors;
}

static FRowHandleArray ToRowsFromActors(TArrayView<TNotNull<AActor*>> Actors, const ICompatibilityProvider& Compatibility)
{
	FRowHandleArray Rows;
	Rows.Reserve(Actors.Num());
	for (TNotNull<AActor*> Actor : Actors)
	{
		Rows.Add(Compatibility.FindRowWithCompatibleObject(Actor));
	}
	return Rows;
}

static bool SetTargetActor(AActor* TargetActor, TArrayView<TNotNull<AActor*>> Actors, FText* OutError)
{
	if (TargetActor)
	{
		if (USceneComponent* TargetRoot = TargetActor->GetRootComponent())
		{
			for (TNotNull<AActor*> Actor : Actors)
			{
				if (USceneComponent* Root = Actor->GetRootComponent())
				{
					Root->SetMobility(TargetRoot->GetMobility());

					if (!GEditor->CanParentActors(TargetActor, Actor, OutError))
					{
						return false;
					}
					
					GEditor->ParentActors(TargetActor, Actor, NAME_None);
				}
			}
		}
	}
	return true;
}
	
static void SetActorFolder(ICoreProvider& Storage, RowHandle InputRow, TArrayView<TNotNull<AActor*>> Actors)
{
	if (FName FolderPath = Utilities::GetDropFolderPath(Storage, InputRow); !FolderPath.IsNone())
	{
		for (TNotNull<AActor*> Actor : Actors)
		{
			Actor->SetFolderPath(FolderPath);
		}
	}
}
	
static TOptional<FResult> PlaceAssetWithSubsystem(ICoreProvider& Storage, RowHandle InputRow, bool bApply)
{
	FText* OutDescription = Utilities::GetDescriptionPtr(Storage, InputRow);
		
	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	if (!Compatibility)
	{
		return {};
	}
	
	UPlacementSubsystem* Subsystem = GEditor->GetEditorSubsystem<UPlacementSubsystem>();
	if (!Subsystem)
	{
		return {};
	}

	const FAssetData* AssetData = Utilities::GetSourceAssetData(Storage, InputRow);
	if (!AssetData)
	{
		return {};
	}

	TScriptInterface<IAssetFactoryInterface> Factory = Subsystem->FindAssetFactoryFromAssetData(*AssetData);
	if (!IsValidFactory(Factory))
	{
		return {};
	}	

	Utilities::FActorLevelPair Target;
	if (!Utilities::GetTargetActorOrLevelWithAssetValidation(Target, Storage, InputRow, *AssetData, OutDescription))
	{
		return {};
	}

	if (!bApply)
	{
		if (OutDescription)
		{
			*OutDescription = FText::Format(LOCTEXT("Description", "Place '{0}' as Actor."),
				FText::FromName(AssetData->AssetName));
		}
		return FResult();
	}

	if (!Utilities::PrePlaceActorValidation(Target.Level, *AssetData))
	{
		return {};
	}
	
	FAssetPlacementInfo Info;
	Info.AssetToPlace       = *AssetData;
	Info.PreferredLevel     = Target.Level;
	Info.FactoryOverride    = Factory;
	Info.NameOverride       = Utilities::GetDropName(Storage, InputRow);
	Info.FinalizedTransform = Utilities::GetDropTransform(Storage, InputRow);

	FPlacementOptions Options;
	Options.bIsCreatingPreviewElements = Utilities::HasDropPreviewTag(Storage, InputRow);

	TArray<FTypedElementHandle> PlacedElements = Subsystem->PlaceAsset(Info, Options);
	TArray<TNotNull<AActor*>> PlacedActors = ToActorsFromElements(PlacedElements);
	if (PlacedElements.IsEmpty())
	{
		// From AssetSelection.cpp:
		// 
		// If we fail to place using the placement subsystem above for some reason, we keep this legacy path that 
		// tries using an actor factory directly. We don't bother adding a fallback for non-actor factories, as
		// those got introduced after the existence of the placement subsystem, and should rely on it.
		if (UActorFactory* ActorFactory = Cast<UActorFactory>(Factory.GetObject()))
		{
			FActorSpawnParameters SpawnParams;
			SpawnParams.Name                  = Info.NameOverride;
			SpawnParams.ObjectFlags           = Options.bIsCreatingPreviewElements ? RF_Transient : RF_Transactional;
			SpawnParams.bTemporaryEditorActor = Options.bIsCreatingPreviewElements;
			if (AActor* PlacedActor = ActorFactory->CreateActor(AssetData->GetAsset(), Target.Level, Info.FinalizedTransform, SpawnParams))
			{
				PlacedElements.Add(UEngineElementsLibrary::AcquireEditorActorElementHandle(PlacedActor));
				PlacedActors.Add(PlacedActor);
			}
		}
	}

	if (PlacedElements.IsEmpty())
	{
		if (OutDescription)
		{
			*OutDescription = FText::Format(LOCTEXT("Error", "Placement of '{0}' failed."),
				FText::FromName(AssetData->AssetName));
		}
		return {};
	}
	
	if (!SetTargetActor(Target.Actor, PlacedActors, OutDescription))
	{
		UWorld* World = Target.Level->GetWorld();
		USelection* Selection = GUnrealEd->GetSelectedActors();
		UTypedElementSelectionSet* SelectionSet = Selection ? Selection->GetElementSelectionSet() : nullptr;
		TArray<AActor*> ActorsToDelete;
		ActorsToDelete.Reserve(PlacedActors.Num());
		Algo::Copy(PlacedActors, ActorsToDelete);
		GUnrealEd->DeleteActors(ActorsToDelete, World, SelectionSet, false, false, false);
		return {};
	}

	SetActorFolder(Storage, InputRow, PlacedActors);

	FRowHandleArray PlacedRows = ToRowsFromActors(PlacedActors, *Compatibility);
	if (Options.bIsCreatingPreviewElements)
	{
		for (RowHandle Row : PlacedRows.GetRows())
		{
			Storage.AddColumn<FHideRowFromUITag>(Row);
		}
	}
	Utilities::PostPlaceActorValidation(Target.Level, *AssetData);

	Storage.AddColumn(InputRow, FDropTypedElementResultColumn{ .Elements = MoveTemp(PlacedElements) });
	return FResult{ .Created = MoveTemp(PlacedRows) };
}

static bool Test(ICoreProvider& Storage, RowHandle InputRow)
{
	return PlaceAssetWithSubsystem(Storage, InputRow, false).IsSet();
}

static TOptional<FResult> Apply(ICoreProvider& Storage, RowHandle InputRow)
{
	return PlaceAssetWithSubsystem(Storage, InputRow, true);
}

}
	
static RowHandle PlacementSubsystemOperationRow = InvalidRowHandle;
void UpdatePlacementSubsystemPriority()
{
	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (Storage && PlacementSubsystemOperationRow != InvalidRowHandle)
	{
		Storage->AddColumn(PlacementSubsystemOperationRow, FPriorityColumn{ .Value = GetPlacementSubsystemPriority() });
	}
}
	
void RegisterPlacementSubsystemOperations(ICoreProvider& Storage)
{
	if (UDropOperationSystem* DropOperations = Storage.FindFactory<UDropOperationSystem>())
	{
		RowHandle Row = DropOperations->AddOperation(
			FName("PlaceAssetWithPlacementSubsystem"),
			PlacementSubsystemOperations_Private::Apply,
			PlacementSubsystemOperations_Private::Test,
			PlacementSubsystemOperations_Private::Probe,
			GetPlacementSubsystemPriority()
		);

		PlacementSubsystemOperationRow = Row;

		if (Storage.IsRowAvailable(Row))
		{
			Storage.AddColumn<FConstructorTag>(Row);
		}

		IConsoleVariable& CVar = GetPlacementSubsystemPriorityCVar();
		CVar.SetOnChangedCallback(FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
			{
				UpdatePlacementSubsystemPriority();
			}));
	}
}
	
}

#undef LOCTEXT_NAMESPACE
