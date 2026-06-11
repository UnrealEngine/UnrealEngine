// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneGraph.easing_modifier.gen.h"
#include "VerseModifier.h"
#include "EntitySampledEasingModifierNative.h"
#include "IEntityTimerInterface.h"
#include "IVerseModifierImplInterface.h"
#include "Mass/EntityHandle.h"
#include "EntityEasingWindow.h"
#include "IEntityEasingModifierImplInterface.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectAdapter.h"
#include "Cancelable.h"
#include "EntityModifierBase.h"
#include "EntityEasingModifier.generated.h"

class FEntityModifiersModule;
class IEntityEasingModifierImplInterface;

#define UE_API ENTITYMODIFIERS_API

// We dont support RPCs right now, so emulate this with a 'request command' struct
USTRUCT()
struct FEntityEasingModifierEaseOutRequest
{
	GENERATED_BODY()

	UPROPERTY()
	FEntitySampledEasingModifierNative SampledEaseOut;

	UPROPERTY()
	float Duration = 0.0f;

	UPROPERTY()
	float Offset = 0.0f;

	UPROPERTY()
	bool bReplaceEaseOut = false;

	UPROPERTY()
	bool bRequested = false;
};

UCLASS(Abstract)
class UEntityEasingModifierBase 
	: public UEntityModifierBase
	, public IEntityTimerInterface
{
	GENERATED_BODY()

public:
	// UEntityModifierBase interface
	virtual void OnBeginSimulation() override PURE_VIRTUAL(UEntityEasingModifierBase::OnBeginSimulation, )
	virtual void OnEndSimulation() override PURE_VIRTUAL(UEntityEasingModifierBase::OnEndSimulation, )

	// IEntityTimerInterface interface
	virtual TOptional<double> GetLifetime() const override PURE_VIRTUAL(UEntityEasingModifierBase::GetLifetime, return TOptional<double>(); )
	virtual void OnTimerCompleted() override PURE_VIRTUAL(UEntityEasingModifierBase::OnTimerCompleted, )

	// UObject interface
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION()
	void OnRep_EaseOutRequest();

	UPROPERTY(Transient, Replicated)
	FEntitySampledEasingModifierNative SampledEaseIn;

	UPROPERTY(Transient, Replicated)
	FEntitySampledEasingModifierNative SampledEaseOut;

	UPROPERTY(Transient, Replicated)
	double SampledEaseInDuration;

	UPROPERTY(Transient, Replicated)
	double SampledEaseInOffset;

	UPROPERTY(Transient, Replicated)
	double SampledEaseOutDuration;

	UPROPERTY(Transient, Replicated)
	double SampledEaseOutOffset;
	
	UPROPERTY(Transient, Replicated, ReplicatedUsing = OnRep_EaseOutRequest)
	FEntityEasingModifierEaseOutRequest EaseOutRequest;
};

namespace verse
{

class easing_modifier : public UEntityEasingModifierBase
{
	EASING_MODIFIER_DEF()

private:
	friend FEntityModifiersModule;

	// Register all implementations to be used with the specified stack impl class.
	static void RegisterTypes();

	// Unregister all implementations
	static void UnregisterTypes();

public:
	// Native functions
	virtual void OnBindToStack() override;
	virtual void OnModifierAdded() override;
	virtual void OnModifierRemoved() override;
	virtual void OnUnbindFromStack() override;
	virtual bool RequestResourcesReady() override;
	virtual TOptional<double> GetLifetime() const override;
	virtual void OnTimerCompleted() override;
	virtual void OnBindToWorld() override;
	virtual void OnUnbindFromWorld() override;
	virtual void OnBeginSimulation() override;
	virtual void OnEndSimulation() override;

	// Verse functions
	UE_API FVerseValue Evaluate(FVerseValue const& InValue) const;
	UE_API void EaseOut(TOptional<verse::easing_window> const& EaseOutWindow);
	UE_API void OnRep_Target();
	UE_API void NativeConstructInternal();

	// Verse properties
	TVal<TInterfaceInstance<verse::modifier>> Target{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
	TVal<verse::easing_window> EaseInWindow;
	TVal<verse::easing_window> EaseOutWindow;
};

}

#undef UE_API