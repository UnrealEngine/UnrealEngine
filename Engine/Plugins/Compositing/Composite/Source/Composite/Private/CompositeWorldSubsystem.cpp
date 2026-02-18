// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeWorldSubsystem.h"
#include "CompositeActor.h"
#include "VPRolesSubsystem.h"

#include "EngineUtils.h"
#include "Engine/Engine.h"

void UCompositeWorldSubsystem::PostInitialize()
{
	Super::PostInitialize();

	UVirtualProductionRolesSubsystem* VPRolesSubsystem = GEngine->GetEngineSubsystem<UVirtualProductionRolesSubsystem>();
	if (VPRolesSubsystem)
	{
		TWeakObjectPtr<UCompositeWorldSubsystem> WeakThis = this;

		RolesChangedDelegateHandle = VPRolesSubsystem->OnRolesChanged().AddLambda([WeakThis](const TArray<FString>&)
			{
				TStrongObjectPtr<UCompositeWorldSubsystem> This = WeakThis.Pin();
				if (!This.IsValid())
				{
					return;
				}

				const UWorld* World = This->GetWorld();
				if (!World)
				{
					return;
				}

				for (const TWeakObjectPtr<ACompositeActor>& Actor : This->CompositeActors)
				{
					ACompositeActor* CompositeActor = Actor.Get();
					if (!CompositeActor)
					{
						continue;
					}

					const FGameplayTag Role = CompositeActor->GetVPRole();
					if (Role.IsValid())
					{
						// Update activation via setter when device role changes
						CompositeActor->SetVPRole(Role);
					}
				}
			}
		);
	}
}

void UCompositeWorldSubsystem::PreDeinitialize()
{
	Super::PreDeinitialize();

	if (UVirtualProductionRolesSubsystem* VPRolesSubsystem = GEngine->GetEngineSubsystem<UVirtualProductionRolesSubsystem>())
	{
		VPRolesSubsystem->OnRolesChanged().Remove(RolesChangedDelegateHandle);
	}
}

void UCompositeWorldSubsystem::RegisterActor(TWeakObjectPtr<ACompositeActor> InActor)
{
	if (InActor.IsValid() && InActor->GetWorld() == GetWorld())
	{
		CompositeActors.Add(InActor);
	}
}

void UCompositeWorldSubsystem::UnregisterActor(TWeakObjectPtr<ACompositeActor> InActor)
{
	CompositeActors.Remove(InActor);
}

const TSet<TWeakObjectPtr<ACompositeActor>>& UCompositeWorldSubsystem::GetActors() const
{
	return CompositeActors;
}

