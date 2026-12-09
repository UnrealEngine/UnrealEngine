// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorEntityBridge.h"
#include "PossessableComponent.h"

#include "PossessableComponentBridge.generated.h"

class AController;
class APawn;
class UPossessableComponentBridgeHelper;

namespace verse
{
	class agent;
}

class FPossessableComponentBridge : public TActorEntityBridge<verse::possessable_component>, public FGCObject
{

public:
	virtual void Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity) override;
	virtual void Bind() override;
	virtual void UnBind() override;
	
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override
	{
		return TEXT("FPossessableComponentBridge");
	}
	
private:
	
	void HandlePawnControllerChanged(APawn* OwnerPawn, AController* OldController, AController* NewController);

	// Reuses the agent already possessing the entity when it has no live controller, so an agent created before its pawn spawned
	// is not replaced by a new one for the controller.
	verse::agent* GetAgentForNewController(AController* Controller) const;

	verse::possessable_component* GetOrCreatePossessableComponent() const;

	TWeakObjectPtr<APawn> Pawn;
	TWeakObjectPtr<verse::possessable_component> PossessableComponent;
	TWeakObjectPtr<verse::entity> Entity;
	
	
	TObjectPtr<UPossessableComponentBridgeHelper> UObjectHelper;
};

UCLASS()
class UPossessableComponentBridgeHelper  : public UObject
{
	GENERATED_BODY()

private:

	UFUNCTION()
	void HandlePawnControllerChanged(APawn* OwnerPawn, AController* OldController, AController* NewController);
	
	DECLARE_DELEGATE_ThreeParams(FOnPawnControllerChanged, APawn*, AController*, AController*)
	FOnPawnControllerChanged OnPawnControllerChange;

	friend FPossessableComponentBridge;
};
