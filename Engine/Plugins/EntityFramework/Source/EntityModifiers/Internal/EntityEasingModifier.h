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
#include "IEntityModifierInterface.h"
#include "UObject/WeakInterfacePtr.h"
#include "Verse.listenable.gen.h"
#include "EntityEasingModifier.generated.h"

class FEntityModifiersModule;
class IEntityEasingModifierImplInterface;

#define UE_API ENTITYMODIFIERS_API

UENUM()
enum class FEntityEasingModifierEaseRequestType : uint8
{
	None,
	EaseIn,
	EaseOut,
};

// We dont support RPCs right now, so emulate this with a 'request command' struct
USTRUCT()
struct FEntityEasingModifierEaseRequest
{
	GENERATED_BODY()

	UPROPERTY()
	FEntitySampledEasingModifierNative SampledEasing;

	UPROPERTY()
	double Duration = 0.0f;

	UPROPERTY()
	double Offset = 0.0f;

	UPROPERTY()
	uint16 RequestCount = MAX_uint16;

	UPROPERTY()
	FEntityEasingModifierEaseRequestType Type = FEntityEasingModifierEaseRequestType::None;

	UPROPERTY()
	bool bReplace = false;
};

// Data representing the Verse properties that need to be replicated as a unit on construction 
USTRUCT()
struct FEntityEasingModifierClientData
{
	GENERATED_BODY()
	
	UPROPERTY()
	FEntitySampledEasingModifierNative SampledEaseIn;

	UPROPERTY()
	FEntitySampledEasingModifierNative SampledEaseOut;

	UPROPERTY()
	double SampledEaseInDuration = 0.0;

	UPROPERTY()
	double SampledEaseInOffset = 0.0;

	UPROPERTY()
	double SampledEaseOutDuration = 0.0;

	UPROPERTY()
	double SampledEaseOutOffset = 0.0;
};

UCLASS(Abstract)
class UEntityEasingModifierBase 
	: public UEntityModifierBase
	, public IEntityTimerInterface
	, public IEntityModifierInterface
{
	GENERATED_BODY()

public:
	// IEntityTimerInterface interface
	virtual void OnTimerEvent(FName InEventName) override PURE_VIRTUAL(UEntityEasingModifierBase::OnTimerEvent, )

	// IEntityModifierInterface interface
	virtual void CustomEvaluate(const FEntityModifierContext& InContext) override PURE_VIRTUAL(UEntityEasingModifierBase::CustomEvaluate, )

	// UObject interface
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION()
	void OnRep_EaseRequest();

	UFUNCTION()
	void OnRep_ClientData();

	// Process an ease request on clients & servers
	void ProcessEaseRequest();

	UPROPERTY(Transient, Replicated, ReplicatedUsing = OnRep_ClientData)
	FEntityEasingModifierClientData ClientData;

	UPROPERTY(Transient, Replicated, ReplicatedUsing = OnRep_EaseRequest)
	FEntityEasingModifierEaseRequest EaseRequest;

	UPROPERTY(Transient)
	mutable TObjectPtr<const UObject> CachedImpl;

	UPROPERTY(Transient)
	double EaseInStartTime = std::numeric_limits<double>::infinity();

	UPROPERTY(Transient)
	double EaseOutStartTime = std::numeric_limits<double>::infinity();
	
	UPROPERTY(Transient)
	uint16 ProcessedRequestCount = MAX_uint16;

	UPROPERTY(Transient)
	bool bInitialClientDataReplicated = false;

	UPROPERTY(Transient)
	bool bIsEaseInActive = false;

	UPROPERTY(Transient)
	bool bIsEaseOutActive = false;
};

namespace verse
{

class easing_modifier : public UEntityEasingModifierBase
{
	EASING_MODIFIER_DEF()

private:
	friend FEntityModifiersModule;
	friend UEntityEasingModifierBase;

	// Register all implementations to be used with the specified stack impl class.
	static void RegisterTypes();

	// Unregister all implementations
	static void UnregisterTypes();

	// Resolve the native impl for our type t, if any, by looking at the InStructType
	const IEntityEasingModifierImplInterface* GetEasingImpl(TObjectPtr<UStruct> InStructType) const;

	// Create our mass entity if it hasnt been created already
	void CreateMassEntity();

	// Add our mass easing fragment if not already added
	void AddMassEasingFragment();

	// Destroy our mass entity if it has been created already
	void DestroyMassEntity();

public:
	// Native functions
	virtual bool TryCreateModifier() override;
	virtual void OnDestroyModifier() override;
	virtual void OnTimerEvent(FName InEventName) override;
	virtual void CustomEvaluate(const FEntityModifierContext& InContext) override;

	// Verse functions
	UE_API FVerseValue Evaluate(FVerseValue const& InValue);
	UE_API void EaseIn();
	UE_API void EaseIn(verse::easing_window const& EaseInWindow);
	UE_API void EaseOut();
	UE_API void EaseOut(verse::easing_window const& EaseOutWindow);
	UE_API void OnRep_Target();
	UE_API void NativeConstructInternal();

	// Verse properties
	TVal<TInterfaceInstance<verse::modifier>> Target{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
	TVal<verse::easing_window> EaseInWindow;
	TVal<verse::easing_window> EaseOutWindow;
	TVal<TInterfaceInstance<verse::listenable>> EaseInEvent{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
	TVal<TInterfaceInstance<verse::listenable>> PostEaseInEvent{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
	TVal<TInterfaceInstance<verse::listenable>> EaseOutEvent{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
	TVal<TInterfaceInstance<verse::listenable>> PostEaseOutEvent{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
};

}

#undef UE_API