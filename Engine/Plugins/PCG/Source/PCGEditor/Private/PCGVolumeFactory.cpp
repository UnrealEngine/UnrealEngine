// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGVolumeFactory.h"

#include "PCGComponentBase.h"
#include "PCGComponent.h"
#include "PCGEngineSettings.h"
#include "PCGGraph.h"
#include "PCGModule.h"
#include "PCGSubsystem.h"
#include "PCGVolume.h"
#include "PCGVolumeLite.h"

#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementObjectInterface.h"
#include "Subsystems/PlacementSubsystem.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGVolumeFactory)

#define LOCTEXT_NAMESPACE "PCGVolumeFactory"

UPCGVolumeFactory::UPCGVolumeFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	DisplayName = LOCTEXT("PCGVolumeDisplayName", "PCG Volume");
	NewActorClass = APCGVolume::StaticClass();
	bUseSurfaceOrientation = false;
}

UClass* UPCGVolumeFactory::GetDefaultActorClass(const FAssetData& AssetData)
{
	auto IsAssetOfClass = [AssetData](const UClass* Class)
	{
		return AssetData.IsInstanceOf<UClass>() && AssetData.GetAsset() == Class;
	};

	// Empty asset data identifies the class this factory instance was registered for.
	if (AssetData == FAssetData())
	{
		return Super::GetDefaultActorClass(AssetData);
	}
	else if (IsAssetOfClass(APCGVolume::StaticClass()))
	{
		return APCGVolume::StaticClass();
	}
	else if (IsAssetOfClass(APCGVolumeLite::StaticClass()))
	{
		return APCGVolumeLite::StaticClass();
	}
	else if (AssetData.IsInstanceOf<UPCGGraphInterface>())
	{
		return FPCGModule::ShouldUsePCGVolumeLite() ? APCGVolumeLite::StaticClass() : APCGVolume::StaticClass();
	}
	else
	{
		return Super::GetDefaultActorClass(AssetData);
	}
}

bool UPCGVolumeFactory::CanCreateActorFrom(const FAssetData& AssetData, FText& OutErrorMsg)
{
	if (AssetData.IsInstanceOf<UClass>())
	{
		const UObject* ClassAsset = AssetData.GetAsset();
		if (ClassAsset == APCGVolume::StaticClass() || ClassAsset == APCGVolumeLite::StaticClass())
		{
			return true;
		}
	}

	if (UActorFactory::CanCreateActorFrom(AssetData, OutErrorMsg))
	{
		return true;
	}

	if ( AssetData.IsValid() && !AssetData.IsInstanceOf<UPCGGraphInterface>())
	{
		OutErrorMsg = LOCTEXT("NoPCGGraph", "A valid PCG graph asset must be specified.");
		return false;
	}

	return true;
}

bool UPCGVolumeFactory::PreSpawnActor(UObject* Asset, FTransform& InOutLocation)
{
	if (Super::PreSpawnActor(Asset, InOutLocation))
	{
		if (const UPCGEngineSettings* Settings = GetDefault<UPCGEngineSettings>())
		{
			InOutLocation.SetScale3D(Settings->VolumeScale);
		}

		return true;
	}

	return false;
}

void UPCGVolumeFactory::PostPlaceAsset(TArrayView<const FTypedElementHandle> InElementHandles, const FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions)
{
	Super::PostPlaceAsset(InElementHandles, InPlacementInfo, InPlacementOptions);

	// Preview elements are created while dragging an asset, but before dropping.
	if (InPlacementOptions.bIsCreatingPreviewElements)
	{
		return;
	}

	for (const FTypedElementHandle& PlacedElement : InElementHandles)
	{
		TTypedElement<ITypedElementObjectInterface> ObjectInterface = UTypedElementRegistry::GetInstance()->GetElement<ITypedElementObjectInterface>(PlacedElement);
		AActor* NewActor = ObjectInterface ? ObjectInterface.GetObjectAs<AActor>() : nullptr;
		if (!NewActor)
		{
			continue;
		}

		UPCGGraphInterface* PCGGraph = Cast<UPCGGraphInterface>(InPlacementInfo.AssetToPlace.GetAsset());
		const UPCGEngineSettings* Settings = GetDefault<UPCGEngineSettings>();
		if (!PCGGraph || !Settings)
		{
			continue;
		}

		const APCGVolume* PCGVolume = CastChecked<APCGVolume>(NewActor);
		UPCGComponentBase* PCGComponent = PCGVolume->GetPCGComponentBase();
		check(PCGComponent);
		PCGComponent->SetGraphInterface(PCGGraph);

		if (Settings->bGenerateOnDrop)
		{
			if (UPCGSubsystem* Subsystem = PCGComponent->GetSubsystem())
			{
				TWeakObjectPtr<UPCGComponentBase> ComponentPtr(PCGComponent);

				// Schedule a task to generate this component.
				// Placement unregisters and re-registers components, cancelling their queued tasks.
				// ExecutionSource set to null, to leave this deferred request unassociated so it survives that cycle.
				Subsystem->ScheduleGeneric([ComponentPtr]()
				{
					if (UPCGComponentBase* Component = ComponentPtr.Get())
					{
						UPCGComponent* LegacyComponent = Cast<UPCGComponent>(Component);
						const bool bIsManagedByRuntimeGenSystem = LegacyComponent && LegacyComponent->IsManagedByRuntimeGenSystem();
						if (!Component->IsRegistered() || bIsManagedByRuntimeGenSystem)
						{
							return true;
						}

						Component->GetExecutionState().Generate();
					}

					return true;
				}, /*ExecutionSource=*/nullptr, /*TaskDependencies=*/{});
			}
		}
	}
}

UObject* UPCGVolumeFactory::GetAssetFromActorInstance(AActor* ActorInstance)
{
	const APCGVolume* PCGVolume = CastChecked<APCGVolume>(ActorInstance);
	const UPCGComponentBase* PCGComponent = PCGVolume->GetPCGComponentBase();
	return PCGComponent ? PCGComponent->GetGraph() : nullptr;
}

#undef LOCTEXT_NAMESPACE
