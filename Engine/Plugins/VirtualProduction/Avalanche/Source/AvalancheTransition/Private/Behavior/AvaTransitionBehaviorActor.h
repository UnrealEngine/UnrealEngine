// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaTransitionContext.h"
#include "Behavior/IAvaTransitionBehavior.h"
#include "GameFramework/Actor.h"
#include "StateTreeExecutionTypes.h"
#include "StateTreeInstanceData.h"
#include "StateTreeReference.h"
#include "AvaTransitionBehaviorActor.generated.h"

class UAvaTransitionBehaviorInstance;
class UAvaTransitionSubsystem;
struct FStateTreeExecutionContext;

UCLASS(NotPlaceable, Hidden, DisplayName = "Motion Design Transition Behavior Actor")
class AAvaTransitionBehaviorActor : public AActor, public IAvaTransitionBehavior
{
	GENERATED_BODY()

public:
	AAvaTransitionBehaviorActor();

protected:
	//~ Begin IAvaTransitionBehavior
	virtual UObject& AsUObject() override { return *this; }
	virtual UAvaTransitionTree* GetTransitionTree() const override;
	virtual FAvaTagHandle GetTransitionLayer() const override;
	virtual void SetTransitionLayer(FAvaTagHandle InTransitionLayer) override;
	virtual bool IsEnabled() const override;
	virtual void SetEnabled(bool bInEnabled) override;
	virtual EAvaTransitionInstancingMode GetInstancingMode() const override;
	virtual void SetInstancingMode(EAvaTransitionInstancingMode InInstancingMode) override;
	virtual const FStateTreeReference& GetStateTreeReference() const override;
	//~ End IAvaTransitionBehavior

	//~ Begin AActor
	virtual void PostActorCreated() override;
#if WITH_EDITOR
	virtual bool IsSelectable() const override { return false; }
	virtual bool SupportsExternalPackaging() const override { return false; }
#endif
	//~ End AActor

	//~ Begin UObject
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual bool CanEditChange(const FProperty* InProperty) const override;
	virtual bool CanEditChange(const FEditPropertyChain& InPropertyChain) const;
#endif
	//~ End UObject

private:
	UAvaTransitionSubsystem* GetTransitionSubsystem() const;

	void ValidateTransitionTree();

	UPROPERTY()
	TObjectPtr<UAvaTransitionTree> TransitionTree;

	UPROPERTY(EditAnywhere, Category="Transition Logic")
	FStateTreeReference StateTreeReference;

	/** Transition Layer to use */
	UPROPERTY(EditAnywhere, Category="Transition Logic")
	FAvaTagHandle TransitionLayer;

	UPROPERTY(EditAnywhere, Category="Transition Logic")
	EAvaTransitionInstancingMode InstancingMode = EAvaTransitionInstancingMode::New;

	/**
	 * Determines whether this Transition Logic is enabled.
	 * Can be overriden by a Transition Instance to force the logic to run regardless
	 */
	UPROPERTY(EditAnywhere, Category="Transition Logic", meta=(DisplayPriority=0))
	bool bEnabled = false;
};
