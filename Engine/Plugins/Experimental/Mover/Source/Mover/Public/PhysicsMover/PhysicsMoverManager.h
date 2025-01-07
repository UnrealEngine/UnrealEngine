// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PhysicsInterfaceDeclaresCore.h"
#include "Subsystems/WorldSubsystem.h"
#include "PhysicsMoverManager.generated.h"

//////////////////////////////////////////////////////////////////////////

class FChaosScene;
class UMoverNetworkPhysicsLiaisonComponentBase;

UCLASS()
class MOVER_API UPhysicsMoverManager : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	void InjectInputs_External(int32 PhysicsStep, int32 NumSteps);
	void OnPostPhysicsTick(FChaosScene* Scene);

	void RegisterPhysicsMoverComponent(TWeakObjectPtr<UMoverNetworkPhysicsLiaisonComponentBase> InPhysicsMoverComp);
	void UnregisterPhysicsMoverComponent(TWeakObjectPtr<UMoverNetworkPhysicsLiaisonComponentBase> InPhysicsMoverComp);

private:
	TArray<TWeakObjectPtr<UMoverNetworkPhysicsLiaisonComponentBase>> PhysicsMoverComponents;
	FDelegateHandle InjectInputsExternalCallbackHandle;
	FDelegateHandle PhysScenePostTickCallbackHandle;
	class FPhysicsMoverManagerAsyncCallback* AsyncCallback = nullptr;
};