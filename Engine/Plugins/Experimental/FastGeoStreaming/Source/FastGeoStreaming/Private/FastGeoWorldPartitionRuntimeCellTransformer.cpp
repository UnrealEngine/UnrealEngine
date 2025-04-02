// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoWorldPartitionRuntimeCellTransformer.h"

#if WITH_EDITOR
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Engine/Level.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "EdGraph/EdGraph.h"
#include "UObject/Package.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Modules/ModuleManager.h"
#include "FastGeoContainer.h"
#include "FastGeoComponentCluster.h"
#include "FastGeoComponent.h"
#include "FastGeoHLOD.h"
#include "FastGeoStaticMeshComponent.h"
#include "FastGeoInstancedStaticMeshComponent.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Streaming/ActorTextureStreamingBuildDataComponent.h"
#include "FastGeoLog.h"
#endif

#if WITH_EDITORONLY_DATA
#include "Engine/StaticMeshActor.h"
#include "LevelInstance/LevelInstanceComponent.h"
#include "PackedLevelActor/PackedLevelActor.h"
#include "WorldPartition/HLOD/HLODActor.h"
#endif

#define LOCTEXT_NAMESPACE "WorldPartition"

#if WITH_EDITORONLY_DATA
namespace FastGeo
{
	struct FClassHelper
	{
		template <typename T>
		static void AddClass(const TCHAR* Name, TArray<TSubclassOf<T>>& OutClassArray)
		{
			if (UClass* Class = FindObject<UClass>(nullptr, Name, true); ensure(Class))
			{
				OutClassArray.Add(Class);
			}
		}
	};
}
#endif

UFastGeoWorldPartitionRuntimeCellTransformer::UFastGeoWorldPartitionRuntimeCellTransformer(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
#if WITH_EDITORONLY_DATA
	// Allowed actor/component classes
	AllowedActorClasses.Add(APackedLevelActor::StaticClass());
	AllowedActorClasses.Add(AStaticMeshActor::StaticClass());
	AllowedActorClasses.Add(AWorldPartitionHLOD::StaticClass());
	AllowedComponentClasses.Add(UStaticMeshComponent::StaticClass());

	// Disallowed actor/component classes
	FastGeo::FClassHelper::AddClass(TEXT("/Script/Foliage.InteractiveFoliageComponent"), DisallowedComponentClasses);
	FastGeo::FClassHelper::AddClass(TEXT("/Script/Landscape.LandscapeNaniteComponent"), DisallowedComponentClasses);
	FastGeo::FClassHelper::AddClass(TEXT("/Script/Landscape.LandscapeMeshProxyComponent"), DisallowedComponentClasses);
	if (FModuleManager::Get().LoadModule(TEXT("Water")))
	{
		FastGeo::FClassHelper::AddClass(TEXT("/Script/Water.WaterBodyMeshComponent"), DisallowedComponentClasses);
		FastGeo::FClassHelper::AddClass(TEXT("/Script/Water.WaterBody"), DisallowedActorClasses);
	}

	DisallowedComponentClasses.Add(USplineMeshComponent::StaticClass());

	// Ignored component classes
	IgnoredRemainingComponentClasses.Add(ULevelInstanceComponent::StaticClass());
	IgnoredRemainingComponentClasses.Add(UActorTextureStreamingBuildDataComponent::StaticClass());
#endif
}

static const FName NAME_FastGeo(TEXT("FastGeo"));
static const FName NAME_NoFastGeo(TEXT("NoFastGeo"));

#if WITH_EDITOR

namespace FastGeo
{
	auto IsCollisionEnabled = [](UStaticMeshComponent* Component)
	{
		return Component->IsCollisionEnabled() && !Component->GetOwner()->IsA<AWorldPartitionHLOD>();
	};

	class FNullArchive : public FArchive
	{
		//override FObjectPtr to do nothing
		virtual FArchive& operator<<(struct FObjectPtr& Value) override
		{
			return *this;
		}
	};

	static bool bFastGeoEnabled = true;
	static FAutoConsoleVariableRef CVarFastGeoEnabled(
		TEXT("FastGeo.Enable"),
		bFastGeoEnabled,
		TEXT("Set to false to disable FastGeoStreaming (used when starting PIE and at cook time)."),
		ECVF_Default);
}

void UFastGeoWorldPartitionRuntimeCellTransformer::Transform(ULevel* InLevel)
{
	if (!FastGeo::bFastGeoEnabled)
	{
		return;
	}

	if (!FPhysScene::SupportsAsyncPhysicsStateCreation() || 
		!FPhysScene::SupportsAsyncPhysicsStateDestruction())
	{
		UE_LOG(LogFastGeoStreaming, Warning, TEXT("FastGeoStreaming Cell Transformer requires 'p.Chaos.EnableAsyncInitBody' to be enabled."));
		return;
	}

	check(InLevel);

	auto IsAllowedComponentClass = [this](UActorComponent* Component)
	{
		UClass* ComponentClass = Component->GetClass();
		for (TSubclassOf<UActorComponent> DisallowedComponentClass : DisallowedComponentClasses)
		{
			if (ComponentClass->IsChildOf(DisallowedComponentClass))
			{
				return false;
			}
		}

		for (TSubclassOf<UActorComponent> DisallowedComponentClass : DisallowedExactComponentClasses)
		{
			if (ComponentClass == DisallowedComponentClass)
			{
				return false;
			}
		}

		for (TSubclassOf<UActorComponent> AllowedComponentClass : AllowedComponentClasses)
		{
			if (ComponentClass->IsChildOf(AllowedComponentClass))
			{
				return true;
			}
		}

		for (TSubclassOf<UActorComponent> AllowedComponentClass : AllowedExactComponentClasses)
		{
			if (ComponentClass == AllowedComponentClass)
			{
				return true;
			}
		}

		return false;
	};

	TMap<TObjectPtr<AActor>*, TSet<UActorComponent*>> ActorComponents;
	for (TObjectPtr<AActor>& Actor : InLevel->Actors)
	{
		if (IsValid(Actor) && CanTransformActor(Actor))
		{
			// Gather components
			Actor->ForEachComponent<UStaticMeshComponent>(false, [&Actor, &ActorComponents, &IsAllowedComponentClass](UStaticMeshComponent* StaticMeshComponent)
			{
				if (!StaticMeshComponent->IsEditorOnly() &&
					StaticMeshComponent->GetStaticMesh() &&
					!StaticMeshComponent->GetLODParentPrimitive() &&
					(StaticMeshComponent->Mobility == EComponentMobility::Static) &&
					IsAllowedComponentClass(StaticMeshComponent))
				{
					// Make sure BodyInstance CollisionEnabled is updated first
					StaticMeshComponent->UpdateCollisionFromStaticMesh();
					const bool bIsCollisionEnabled = FastGeo::IsCollisionEnabled(StaticMeshComponent);

					// If collision is enabled, only allow if async physics state creation and destruction are supported 
					// If colliion is disabled, allow if component is visible
					if (!bIsCollisionEnabled ||
						(StaticMeshComponent->AllowsAsyncPhysicsStateCreation() && StaticMeshComponent->AllowsAsyncPhysicsStateDestruction()))
					{
						if (bIsCollisionEnabled || StaticMeshComponent->IsVisible())
						{
							ActorComponents.FindOrAdd(&Actor).Add(StaticMeshComponent);
						}
					}
				}
			});
		}
	}

	const TMap<TSubclassOf<UPrimitiveComponent>, FFastGeoElementType> FastGeoComponentTypeMapping =
	{
		{ UStaticMeshComponent::StaticClass(), FFastGeoStaticMeshComponent::Type },
		{ UInstancedStaticMeshComponent::StaticClass(), FFastGeoInstancedStaticMeshComponent::Type }
	};

	// Walk the component class hierarchy and look for a fast geo mapping
	auto GetFastGeoComponentType = [&FastGeoComponentTypeMapping](TSubclassOf<UPrimitiveComponent> InClass) -> FFastGeoElementType
	{
		for (UClass* Class = InClass; Class; Class = Class->GetSuperClass())
		{
			if (const FFastGeoElementType* Found = FastGeoComponentTypeMapping.Find(Class))
			{
				return *Found;
			}
		}

		unimplemented(); // Should never be reached, missing type handling
		return FFastGeoComponent::Type;
	};

	if (!ActorComponents.IsEmpty())
	{
		const FString CellName = InLevel->GetWorldPartitionRuntimeCell() ? Cast<UObject>(InLevel->GetWorldPartitionRuntimeCell())->GetName() : TEXT("Cell");
		UFastGeoContainer* FastGeo = NewObject<UFastGeoContainer>(InLevel, *FString::Printf(TEXT("FastGeoContainer_%s"), *CellName));
		InLevel->AddAssetUserData(FastGeo);

		TUniquePtr<FFastGeoComponentCluster> LevelComponentCluster(new FFastGeoComponentCluster(FastGeo, *FString::Printf(TEXT("FastGeoComponentCluster_%s"), *CellName)));

		for (auto& [Actor, Components] : ActorComponents)
		{
			check(!Components.IsEmpty());

			// Can't convert partially a BP actors
			// Rerun CS will be called in PIE when registering the component and
			// also called when registering components during cook/save of the level.
			const bool bCanRemoveActor = CanRemoveActor(*Actor, Components);
			if (UBlueprint::GetBlueprintFromClass(Actor->GetClass()) && !bCanRemoveActor)
			{
				continue;
			}

			FFastGeoComponentCluster* CurrentComponentCluster = LevelComponentCluster.Get();
			TUniquePtr<FFastGeoHLOD> FastGeoHLOD;
			if (AWorldPartitionHLOD* HLODActor = Cast<AWorldPartitionHLOD>(*Actor))
			{
				FastGeoHLOD.Reset(new FFastGeoHLOD(FastGeo, *FString::Printf(TEXT("FastGeoHLOD_%s"), *(*Actor)->GetName())));
				FastGeoHLOD->SetSourceCellGuid(HLODActor->GetSourceCellGuid());
				FastGeoHLOD->SetRequireWarmup(HLODActor->DoesRequireWarmup());
				CurrentComponentCluster = FastGeoHLOD.Get();
			}

			for (UActorComponent* Component : Components)
			{
				UStaticMeshComponent* StaticMeshComponent = CastChecked<UStaticMeshComponent>(Component);
				FFastGeoElementType FastGeoComponentType = GetFastGeoComponentType(StaticMeshComponent->GetClass());
				FFastGeoComponent& FastGeoComponent = CurrentComponentCluster->AddComponent(FastGeoComponentType);
				FastGeoComponent.InitializeFromComponent(StaticMeshComponent);

				// Remove the component from the actor
				(*Actor)->RemoveOwnedComponent(StaticMeshComponent);
				StaticMeshComponent->MarkAsGarbage();
			}

			if (bCanRemoveActor)
			{
				*Actor = nullptr;
			}

			if (FastGeoHLOD.IsValid())
			{
				check(FastGeoHLOD->HasComponents());
				FastGeo->AddComponentCluster(FastGeoHLOD.Get());
			}
		}

		// Add level component cluster (if not empty)
		if (LevelComponentCluster->HasComponents())
		{
			FastGeo->AddComponentCluster(LevelComponentCluster.Get());
		}

		// Finalize post-creation intialization
		FastGeo->OnCreated();
	}

	InLevel->Actors.Remove(nullptr);
}

bool UFastGeoWorldPartitionRuntimeCellTransformer::IsBlueprintActorWithLogic(AActor* InActor) const
{
	const FName FN_UserConstructionScript(TEXT("UserConstructionScript"));

	UBlueprint* Blueprint = UBlueprint::GetBlueprintFromClass(InActor->GetClass());
	if (!Blueprint || !Blueprint->GeneratedClass)
	{
		return false;
	}

	check(Blueprint->ParentClass && Blueprint->ParentClass->IsChildOf(AActor::StaticClass()));

	UBlueprintGeneratedClass* BPClass = Cast<UBlueprintGeneratedClass>(Blueprint->GeneratedClass);
	if (!BPClass)
	{
		return false;
	}

	if (Blueprint->DelegateSignatureGraphs.Num() > 0)
	{
		return true;
	}

	if (Blueprint->ImplementedInterfaces.Num() > 0)
	{
		return true;
	}

	// Check if no extra functions, other than the user construction script (only AActor and subclasses of AActor have)
	if ((Blueprint->FunctionGraphs.Num() > 1) || (Blueprint->MacroGraphs.Num() > 0))
	{
		return true;
	}

	check(Blueprint->FunctionGraphs.Num() == 0 || Blueprint->FunctionGraphs[0]->GetFName() == FN_UserConstructionScript);

	// Check if the generated class has overridden any functions dynamically
	for (TFieldIterator<UFunction> It(BPClass, EFieldIteratorFlags::IncludeSuper); It; ++It)
	{
		UFunction* Function = *It;

		// Ignore functions from native C++ classes (i.e., inherited but not overridden in BP)
		if (Function->GetOwnerClass() == BPClass && Function->GetFName() != FN_UserConstructionScript)
		{
			return true; // Found an overridden function
		}
	}

	// If there is an enabled node in the event graph, the Blueprint is not data only
	for (UEdGraph* EventGraph : Blueprint->UbergraphPages)
	{
		for (UEdGraphNode* GraphNode : EventGraph->Nodes)
		{
			if (GraphNode && (GraphNode->GetDesiredEnabledState() != ENodeEnabledState::Disabled))
			{
				return true;
			}
		}
	}

	return false;
}

bool UFastGeoWorldPartitionRuntimeCellTransformer::CanTransformActor(AActor* InActor) const
{
	if (InActor->GetIsReplicated())
	{
		return false;
	}

	if (!InActor->IsRootComponentStatic())
	{
		return false;
	}

	if (InActor->IsHidden())
	{
		return false;
	}

	if (InActor->IsEditorOnly())
	{
		return false;
	}

	if (InActor->Children.Num() || InActor->IsChildActor())
	{
		return false;
	}

	UClass* ActorClass = InActor->GetClass();
	for (TSubclassOf<AActor> DisallowedActorClass : DisallowedActorClasses)
	{
		if (ActorClass->IsChildOf(DisallowedActorClass))
		{
			return false;
		}
	}

	for (TSubclassOf<AActor> DisallowedActorClass : DisallowedExactActorClasses)
	{
		if (ActorClass == DisallowedActorClass)
		{
			return false;
		}
	}

	if (InActor->Tags.Contains(NAME_NoFastGeo))
	{
		return false;
	}

	if (IsBlueprintActorWithLogic(InActor))
	{
		return false;
	}

	for (TSubclassOf<AActor> AllowedActorClass : AllowedActorClasses)
	{
		if (ActorClass->IsChildOf(AllowedActorClass))
		{
			return true;
		}
	}

	for (TSubclassOf<AActor> AllowedActorClass : AllowedExactActorClasses)
	{
		if (ActorClass->IsChildOf(AllowedActorClass))
		{
			return true;
		}
	}

	if (InActor->Tags.Contains(NAME_FastGeo))
	{
		return true;
	}

	return false;
}

bool UFastGeoWorldPartitionRuntimeCellTransformer::CanRemoveActor(AActor* InActor, TSet<UActorComponent*>& InIgnoredComponents) const
{
	auto IsComponentIgnored = [this, &InIgnoredComponents](UActorComponent* Component)
	{
		if (InIgnoredComponents.Contains(Component))
		{
			return true;
		}

		if (Component->IsEditorOnly())
		{
			return true;
		}

		if (UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(Component))
		{
			if (!StaticMeshComponent->GetStaticMesh())
			{
				return true;
			}

			if (!StaticMeshComponent->IsVisible() && !FastGeo::IsCollisionEnabled(StaticMeshComponent))
			{
				return true;
			}
		}

		UClass* ComponentClass = Component->GetClass();
		for (const TSubclassOf<UActorComponent>& IgnoredComponentClass : IgnoredRemainingComponentClasses)
		{
			if (ComponentClass->IsChildOf(IgnoredComponentClass))
			{
				return true;
			}
		}

		for (const TSubclassOf<UActorComponent>& IgnoredComponentClass : IgnoredRemainingExactComponentClasses)
		{
			if (ComponentClass == IgnoredComponentClass)
			{
				return true;
			}
		}

		return false;
	};

	uint32 NumRuntimeComponents = 0;
	for (UActorComponent* Component : InActor->GetComponents())
	{
		if (!IsComponentIgnored(Component))
		{
			NumRuntimeComponents++;
		}
	}

	if (!NumRuntimeComponents)
	{
		return true;
	}

	if (NumRuntimeComponents == 1)
	{
		if (USceneComponent* RootComponent = InActor->GetRootComponent())
		{
			if (ExactCast<USceneComponent>(RootComponent))
			{
				return true;
			}
		}
	}

	return false;
}
#endif

#undef LOCTEXT_NAMESPACE