// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TransformOriginReplicationTestSubsystem.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TransformOriginReplicationTestSubsystem)

bool UTransformOriginReplicationTestSubsystem::bEnableForTests = false;
Etransform_bridge_origin UTransformOriginReplicationTestSubsystem::ServerDefaultOrigin = Etransform_bridge_origin::Center;
Etransform_bridge_origin UTransformOriginReplicationTestSubsystem::ClientDefaultOrigin = Etransform_bridge_origin::Center;

bool UTransformOriginReplicationTestSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return bEnableForTests && Super::ShouldCreateSubsystem(Outer);
}

bool UTransformOriginReplicationTestSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

Etransform_bridge_origin UTransformOriginReplicationTestSubsystem::GetDefaultTransformOrigin(TNotNull<const AActor*> Actor) const
{
	if (Actor->IsA<APawn>())
	{
		const UWorld* World = GetWorld();
		const bool bIsClient = World != nullptr && World->IsNetMode(NM_Client);
		return bIsClient ? ClientDefaultOrigin : ServerDefaultOrigin;
	}

	return Super::GetDefaultTransformOrigin(Actor);
}

UActorEntityComponent* UTransformOriginReplicationTestSubsystem::CreateInteropForActor(TNotNull<AActor*> Actor, verse::entity* RootEntity, bool bReplicated, bool bAddToSimulation)
{
	return InitInteropForActor(Actor, RootEntity, bReplicated, bAddToSimulation);
}
