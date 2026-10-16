// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/Helpers/PCGEdModeActorHelpers.h"

#include "PCGComponentBase.h"
#include "PCGGraph.h"
#include "ActorFactories/ActorFactoryEmptyActor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Helpers/PCGActorHelpers.h"

#define LOCTEXT_NAMESPACE "PCGEditorMode"

namespace UE::PCG::EditorMode
{
	namespace Actor
	{
		static const FLazyName DefaultWorkingActorName = "PCGToolWorkingActor";

		AActor* Spawn(UWorld* World, const FName ActorName, const FTransform& Transform)
		{
			if (!ensure(World && !ActorName.IsNone()))
			{
				return nullptr;
			}

			FActorSpawnParameters SpawnParams;
			SpawnParams.Name = ActorName;
			SpawnParams.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;

			UPCGActorHelpers::FSpawnDefaultActorParams SpawnDefaultActorParams(World, AActor::StaticClass(), Transform, SpawnParams);
			SpawnDefaultActorParams.bForceStaticMobility = false;

			return UPCGActorHelpers::SpawnDefaultActor(SpawnDefaultActorParams);
		}

		AActor* SpawnWorking(UWorld* World, const FTransform& Transform, TSubclassOf<AActor> ActorClass)
		{
			if (!ensure(World && World->PersistentLevel) || !UPCGActorHelpers::IsClassAllowedToSpawn(ActorClass))
			{
				return nullptr;
			}

			ULevel* Level = World->PersistentLevel;

			FActorSpawnParameters SpawnParams;
			// SpawnActor doesn't give transient actors a globally unique name, but the actor needs one to be made external on Apply.
			SpawnParams.Name = FActorSpawnUtils::MakeUniqueActorName(Level, ActorClass, DefaultWorkingActorName, Level->ShouldCreateNewExternalActors());
			SpawnParams.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Required_ErrorAndReturnNull;
			// Actor needs to be transactional, otherwise it can't be deleted.
			SpawnParams.ObjectFlags = RF_Transient | RF_Transactional;

			UPCGActorHelpers::FSpawnDefaultActorParams SpawnDefaultActorParams(World, ActorClass, Transform, SpawnParams);

			return UPCGActorHelpers::SpawnDefaultActor(SpawnDefaultActorParams);
		}
	}

	namespace PCGComponent
	{
		UPCGComponentBase* Find(const AActor* Owner, const FName ToolTag)
		{
			if (!Owner)
			{
				return nullptr;
			}

			TArray<UPCGComponentBase*, TInlineAllocator<8>> Components;
			Owner->GetComponents<UPCGComponentBase>(Components);

			// Priority order:
			// 1. A tool-marked pcg component with a graph that has the same tool tags
			// 2. A pcg component with a graph that has the same tool tags ("tentative").
			// 3. Any pcg component with no graph - especially useful to pickup PCG components on PCG Volumes ("fallback").
			UPCGComponentBase* TentativeComponent = nullptr;
			UPCGComponentBase* FallbackComponent = nullptr;

			for (UPCGComponentBase* Component : Components)
			{
				if (Component)
				{
					const bool bComponentHasToolTag = Component->ComponentHasTag(Tags::ToolGeneratedTag);
					const bool bComponentHasCompatibleGraph = Component->GetGraph() && Component->GetGraph()->ToolData.CompatibleToolTags.Contains(ToolTag);
					const bool bComponentHasNoGraph = !Component->GetGraph();

					if (bComponentHasToolTag && bComponentHasCompatibleGraph)
					{
						return Component;
					}
					else if (bComponentHasCompatibleGraph && !TentativeComponent)
					{
						TentativeComponent = Component;
					}
					else if (bComponentHasNoGraph && !FallbackComponent)
					{
						FallbackComponent = Component;
					}
				}
			}

			return TentativeComponent ? TentativeComponent : FallbackComponent;
		}

		UPCGComponentBase* Create(AActor* Owner, const FName ComponentName, TSubclassOf<UPCGComponentBase> ComponentClass)
		{
			if (!ensure(Owner && !ComponentName.IsNone() && ComponentClass && !ComponentClass->HasAnyClassFlags(CLASS_Abstract)))
			{
				return nullptr;
			}

			UPCGComponentBase* PCGComponent = NewObject<UPCGComponentBase>(Owner, ComponentClass, MakeUniqueObjectName(Owner, ComponentClass, ComponentName));
			PCGComponent->ComponentTags.Add(Tags::ToolGeneratedTag);
			PCGComponent->RegisterComponent();
			Owner->AddInstanceComponent(PCGComponent);
			return PCGComponent;
		}

		UPCGComponentBase* CreateWorking(AActor* Owner, TSubclassOf<UPCGComponentBase> ComponentClass)
		{
			return Create(Owner, Actor::DefaultWorkingActorName, ComponentClass);
		}
	}
}

#undef LOCTEXT_NAMESPACE
