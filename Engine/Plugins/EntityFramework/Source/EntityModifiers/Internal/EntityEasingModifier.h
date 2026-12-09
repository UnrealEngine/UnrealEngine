// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SceneGraph.easing_modifier.gen.h"
#include "VerseModifier.h"
#include "EntitySampledEasingModifierNative.h"
#include "IEntityTimerInterface.h"
#include "IVerseModifierImplInterface.h"
#include "Mass/EntityHandle.h"
#include "EntityEasingWindow.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectAdapter.h"
#include "Cancelable.h"
#include "EntityModifierBase.h"
#include "UObject/WeakInterfacePtr.h"
#include "Listenable.h"
#include "EntityEasingModifier.generated.h"

class FEntityModifiersModule;
class IEntityModifierImplInterface;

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
{
	GENERATED_BODY()

public:
	// IEntityTimerInterface interface
	virtual void OnTimerEvent(FName InEventName) override PURE_VIRTUAL(UEntityEasingModifierBase::OnTimerEvent, )

	// UEntityModifierBase interface
	virtual void OnRelevantWith(TNotNull<IEntityModifierRelevancyTarget*> InTarget) override PURE_VIRTUAL(UEntityEasingModifierBase::OnRelevantWith, )
	virtual void OnRemoveRelevantWith(TNotNull<IEntityModifierRelevancyTarget*> InTarget) override PURE_VIRTUAL(UEntityEasingModifierBase::OnRemoveRelevantWith, )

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

	// Create our mass entity if it hasnt been created already
	void CreateMassEntity();

	// Add our mass easing fragment if not already added
	void AddMassEasingFragments();

	// Remove our mass easing fragments so we dont process easing/timers any more
	void RemoveMassEasingFragments();

public:
	// Native functions
	virtual bool TryCreateModifier() override;
	virtual void OnDestroyModifier() override;
	virtual void OnTimerEvent(FName InEventName) override;
	virtual TConstArrayView<TInterfaceInstance<verse::modifier>> GetLinkedModifiers() const override;
	virtual void OnRelevantWith(TNotNull<IEntityModifierRelevancyTarget*> InTarget) override;
	virtual void OnRemoveRelevantWith(TNotNull<IEntityModifierRelevancyTarget*> InTarget) override;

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