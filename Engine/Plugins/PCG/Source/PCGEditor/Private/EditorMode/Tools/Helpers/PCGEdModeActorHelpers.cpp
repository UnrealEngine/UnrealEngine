// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/Helpers/PCGEdModeActorHelpers.h"

#include "PCGComponent.h"
#include "ActorFactories/ActorFactoryEmptyActor.h"
#include "Helpers/PCGActorHelpers.h"

#define LOCTEXT_NAMESPACE "PCGEditorMode"

namespace UE::PCG::EditorMode
{
	namespace Actor
	{
		static const FLazyName DefaultWorkingActorName = "PCG Tool Working Actor";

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
			FActorSpawnParameters SpawnParams;
			SpawnParams.Name = DefaultWorkingActorName;
			SpawnParams.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
			SpawnParams.ObjectFlags = RF_Transient;

			UPCGActorHelpers::FSpawnDefaultActorParams SpawnDefaultActorParams(World, ActorClass, Transform, SpawnParams);

			return UPCGActorHelpers::SpawnDefaultActor(SpawnDefaultActorParams);
		}
	} // namespace PCG::EditorMode::Actor

	namespace PCGComponent
	{
		UPCGComponent* Find(const AActor* Owner)
		{
			if (!ensure(Owner))
			{
				return nullptr;
			}

			UPCGComponent* PCGComponent = Owner->GetComponentByClass<UPCGComponent>();
			return PCGComponent;
		}

		UPCGComponent* Create(AActor* Owner, const FName ComponentName)
		{
			if (!ensure(Owner && !ComponentName.IsNone()))
			{
				return nullptr;
			}

			UPCGComponent* PCGComponent = NewObject<UPCGComponent>(Owner, ComponentName);
			PCGComponent->ComponentTags.Add(Tags::ToolGeneratedTag);
			PCGComponent->RegisterComponent();
			Owner->AddInstanceComponent(PCGComponent);
			return PCGComponent;
		}

		UPCGComponent* CreateWorking(AActor* Owner)
		{
			return Create(Owner, Actor::DefaultWorkingActorName);
		}
	}
}

#undef LOCTEXT_NAMESPACE
