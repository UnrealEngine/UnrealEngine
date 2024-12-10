// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "MovementModeTransition.generated.h"

struct FSimulationTickParams;
class UMoverComponent;

/** 
 * Results from a movement mode transition evaluation
 */
USTRUCT(BlueprintType)
struct MOVER_API FTransitionEvalResult
{
	GENERATED_BODY()

	FTransitionEvalResult() {}
	FTransitionEvalResult(FName InNextMode) { NextMode = InNextMode; }

	// Mode name that should be transitioned to. NAME_None indicates no transition.
	UPROPERTY(BlueprintReadWrite, Category=Mover)
	FName NextMode = NAME_None;


	static const FTransitionEvalResult NoTransition;
};


/**
 * Base class for all transitions
 */
UCLASS(Abstract, Blueprintable, BlueprintType, EditInlineNew)
class MOVER_API UBaseMovementModeTransition : public UObject
{
	GENERATED_UCLASS_BODY()

public:
	void DoRegister();
	void DoUnregister();

	UFUNCTION(BlueprintCallable, Category = Mover, meta = (DisplayName = "Get Mover Component"))
	UMoverComponent* GetMoverComponent() const;

	/** Templated convenience version of GetMoverComponent which checks the type is as presumed. */
	template<class T>
	T* GetMoverComponentChecked() const
	{
		static_assert(TPointerIsConvertibleFromTo<T, const UMoverComponent>::Value, "'T' template parameter to GetMoverComponentChecked must be derived from UMoverComponent");
		return CastChecked<T>(GetMoverComponent());
	}

	FTransitionEvalResult DoEvaluate(const FSimulationTickParams& Params) const;

	void DoTrigger(const FSimulationTickParams& Params);

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif // WITH_EDITOR

	/** Settings object type that this mode depends on. May be shared with other transitions and movement modes. When the transition is added to a Mover Component, it will create a shared instance of this settings class. */
	UPROPERTY(EditDefaultsOnly, Category = Mover, meta = (MustImplement = "/Script/Mover.MovementSettingsInterface"))
	TArray<TSubclassOf<UObject>> SharedSettingsClasses;

	/** Whether this transition should reenter a mode if it evaluates true and wants to transition into a mode the actor is already in */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = Mover)
	bool bAllowModeReentry;
	
protected:
	virtual void OnRegistered();

	virtual void OnUnregistered();

	virtual FTransitionEvalResult OnEvaluate(const FSimulationTickParams& Params) const;

	UFUNCTION(BlueprintImplementableEvent, DisplayName = "OnEvaluate", meta = (ScriptName = "OnEvaluate"))
	FTransitionEvalResult K2_OnEvaluate(const FSimulationTickParams& Params) const;


	virtual void OnTrigger(const FSimulationTickParams& Params);

	UFUNCTION(BlueprintImplementableEvent, DisplayName = "OnTrigger", meta = (ScriptName = "OnTrigger"))
	void K2_OnTrigger(const FSimulationTickParams& Params);

private:
	bool bHasBlueprintEvaluate = false;
	bool bHasBlueprintTrigger = false;
};




