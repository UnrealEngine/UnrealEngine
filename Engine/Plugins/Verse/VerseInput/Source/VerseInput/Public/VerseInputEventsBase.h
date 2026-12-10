// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "InputTriggers.h"
#include "VerseEvent.h"

#include "VerseInputEventsBase.generated.h"

class UInputAction;

/**
* Abstract base class for Verse Input events to utilize.
*
* Any native verse input event type should override this and implement the
* <native> verse code there.
*
* This interface is necessary because there are two implmentations of input events in verse.
* The old "UnrealEngine.com/ControlInput" module, and the newer "Verse.org/Input" module.
*/
UCLASS(Abstract, MinimalAPI)
class UVerseInputEventsBase : public UObject
{
	GENERATED_BODY()

public:
	virtual ETriggerEvent GetTriggerEventMask() const PURE_VIRTUAL(UVerseInputEventsBase::GetTriggerEventMask, return ETriggerEvent::None;);

	virtual verse::subscribable_event_intrnl* GetActivationTriggeredEvent() const PURE_VIRTUAL(UVerseInputEventsBase::GetActivationTriggeredEvent, return nullptr;);
	virtual verse::subscribable_event_intrnl* GetActivationCanceledEvent() const PURE_VIRTUAL(UVerseInputEventsBase::GetActivationCanceledEvent, return nullptr;);
	virtual verse::subscribable_event_intrnl* GetDetectionBeginEvent() const PURE_VIRTUAL(UVerseInputEventsBase::GetDetectionBeginEvent, return nullptr;);
	virtual verse::subscribable_event_intrnl* GetDetectionOngoingEvent() const PURE_VIRTUAL(UVerseInputEventsBase::GetDetectionOngoingEvent, return nullptr;);
	virtual verse::subscribable_event_intrnl* GetDetectionEndEvent() const PURE_VIRTUAL(UVerseInputEventsBase::GetDetectionEndEvent, return nullptr;);

	/** The UInputAction this events container is associated with on this node, for an owner whose predicts
	 *  managed-object handler names the container by its action. Set by the code that creates the
	 *  container. Local-only — never replicated; both server and client set this themselves once they
	 *  know which action a container belongs to.
	 */
	void SetAssociatedInputAction(const UInputAction* InInputAction) { AssociatedInputAction = InInputAction; }
	const UInputAction* GetAssociatedInputAction() const { return AssociatedInputAction; }

	/** The number the component that created this container on the server gave it, never used twice by
	 *  one component. A client's copy of the container carries the same number. 0 for a container that
	 *  was not numbered.
	 */
	void SetSerial(uint32 InSerial) { Serial = InSerial; }
	uint32 GetSerial() const { return Serial; }

private:
	UPROPERTY(Transient)
	TObjectPtr<const UInputAction> AssociatedInputAction;

	uint32 Serial = 0;
};