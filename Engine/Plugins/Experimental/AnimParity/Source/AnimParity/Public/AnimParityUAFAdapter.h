// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimParitySystemAdapter.h"
#include "Containers/Array.h"
#include "Engine/EngineTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "AnimParityUAFAdapter.generated.h"

class USkeletalMeshComponent;
class UUAFComponent;
class UUAFSystem;

/**
 * Runs a UAF system, either by moving the actor's own UAF components on the owner mesh onto this adapter's mesh, or by
 * creating a UAF component for System that is scheduled like one on the owner mesh.
 */
UCLASS(MinimalAPI, Experimental, meta = (DisplayName = "UAF System"))
class UAnimParityUAFAdapter : public UAnimParitySystemAdapter
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "AnimParity")
	bool bUseOwnerComponents = true;

	/** The system to run when the adapter creates its own UAF component. */
	UPROPERTY(EditAnywhere, Category = "AnimParity", meta = (EditCondition = "!bUseOwnerComponents"))
	TObjectPtr<UUAFSystem> System;

	//~ Begin UAnimParitySystemAdapter interface
	ANIMPARITY_API virtual bool Setup(const FAnimParitySetupContext& InContext) override;
	ANIMPARITY_API virtual void Teardown() override;
	ANIMPARITY_API virtual const UObject* GetInstance() const override;
	//~ End UAnimParitySystemAdapter interface

private:
	bool TakeOverOwnerComponents(const FAnimParitySetupContext& InContext);
	bool CreateComponent(const FAnimParitySetupContext& InContext);

	struct FRetargetedComponent
	{
		TWeakObjectPtr<UUAFComponent> Component;
		TWeakObjectPtr<USkeletalMeshComponent> PreviousMesh;
		FComponentReference PreviousOutputReference;
	};
	TArray<FRetargetedComponent> RetargetedComponents;

	UPROPERTY(Transient)
	TObjectPtr<UUAFComponent> CreatedComponent;

	// UAF only writes to a mesh with its own animation turned off.
	TWeakObjectPtr<USkeletalMeshComponent> Mesh;
	bool bDisabledMeshAnimation = false;
};
