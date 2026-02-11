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

				for (TActorIterator<ACompositeActor> It(World); It; ++It)
				{
					ACompositeActor* CompositeActor = Cast<ACompositeActor>(*It);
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

