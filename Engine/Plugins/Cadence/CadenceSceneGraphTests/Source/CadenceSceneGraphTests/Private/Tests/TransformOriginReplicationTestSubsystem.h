// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorEntitySubsystem.h"

#include "SceneGraph.transform_bridge_origin.gen.h"
#include "TransformOriginReplicationTestSubsystem.generated.h"

class AActor;

/** Test-only UActorEntitySubsystem whose server/client default transform origin can differ so specs can replicate origin mismatches under Iris. */
UCLASS()
class UTransformOriginReplicationTestSubsystem : public UActorEntitySubsystem
{
	GENERATED_BODY()

public:
	static bool bEnableForTests;
	static Etransform_bridge_origin ServerDefaultOrigin;
	static Etransform_bridge_origin ClientDefaultOrigin;

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual Etransform_bridge_origin GetDefaultTransformOrigin(TNotNull<const AActor*> Actor) const override;

	UActorEntityComponent* CreateInteropForActor(TNotNull<AActor*> Actor, verse::entity* RootEntity = nullptr, bool bReplicated = true, bool bAddToSimulation = true);
	TArray<FActorEntityInteropRules>& GetMutableInteropRules() { return ActorEntityRules; }

protected:
	virtual const TArray<FActorEntityInteropRules>& GetActorEntityInteropRules() const override { return ActorEntityRules; }

private:
	TArray<FActorEntityInteropRules> ActorEntityRules;
};
