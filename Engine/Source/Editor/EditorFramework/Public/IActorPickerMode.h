// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/UnrealTemplate.h"

class AActor;
class UClass;

DECLARE_DELEGATE_OneParam( FOnGetAllowedClasses, TArray<const UClass*>& );
DECLARE_DELEGATE_OneParam( FOnActorSelected, AActor* );
DECLARE_DELEGATE_RetVal_OneParam( bool, FOnShouldFilterActor, const AActor* );
DECLARE_DELEGATE_RetVal_OneParam( bool, FOnShouldFilterElement, const FTypedElementHandle& );
DECLARE_DELEGATE_OneParam( FOnElementSelected, const FTypedElementHandle& );

/**
 * Interface to the actor picking (eyedropper) viewport mode, implemented by the ActorPickerMode module.
 * Lets lower modules (e.g. PropertyEditor) drive actor picking without depending on ActorPickerMode/UnrealEd.
 */
class IActorPickerMode
{
public:
	virtual ~IActorPickerMode() = default;

	/**
	 * Enter actor picking mode (note: will cancel any current actor picking)
	 * @param	InOnGetAllowedClasses	Delegate used to only allow actors using a particular set of classes (empty to accept all actor classes; works alongside InOnShouldFilterActor)
	 * @param	InOnShouldFilterActor	Delegate used to only allow particular actors (empty to accept all actors; works alongside InOnGetAllowedClasses)
	 * @param	InOnActorSelected		Delegate to call when a valid actor is selected
	 */
	virtual void BeginActorPickingMode(FOnGetAllowedClasses InOnGetAllowedClasses, FOnShouldFilterActor InOnShouldFilterActor, FOnActorSelected InOnActorSelected) const = 0;

	/**
	 * Enter element picking mode (note: will cancel any current picking; an element picking session is told through its callback as a session that ended without a pick)
	 * Unlike BeginActorPickingMode, the callback receives a FTypedElementHandle which works with both actors and entities.
	 * An actor hit delivers the actor element, climbed to its root selection parent as in actor picking, unless a viewport click
	 * on it would select another element, such as an entity drawn through a proxy actor, which is delivered instead.
	 * @param	InOnShouldFilterElement	Delegate used to only allow particular elements (empty to accept all elements)
	 * @param	InOnElementSelected		Delegate called once per picking session: with the picked element, or with an unset handle when the
	 *									session ends without a pick (Escape, the viewport losing focus, another picker taking over, or EndActorPickingMode).
	 *									Starting a new picking session from inside this delegate is not supported.
	 */
	// Default no-op: override to support TypedElement picking (actors and entities).
	virtual void BeginElementPickingMode(FOnShouldFilterElement InOnShouldFilterElement, FOnElementSelected InOnElementSelected) const {}

	UE_DEPRECATED(6.0, "Use the BeginElementPickingMode overload taking an FOnShouldFilterElement. Note that InOnElementSelected now also runs with an unset handle when the session ends without a pick.")
	virtual void BeginElementPickingMode(FOnElementSelected InOnElementSelected) const
	{
		BeginElementPickingMode(FOnShouldFilterElement(), MoveTemp(InOnElementSelected));
	}

	/** Exit actor picking mode, notifying the element picking callback synchronously before returning. */
	virtual void EndActorPickingMode() const = 0;

	/** @return Whether or not actor picking mode is currently active */
	virtual bool IsInActorPickingMode() const = 0;

	/** Set/Get the active implementation (registered by the ActorPickerMode module on startup). May be null if that module is not loaded. */
	static EDITORFRAMEWORK_API void Set(IActorPickerMode* InInstance);
	static EDITORFRAMEWORK_API IActorPickerMode* Get();
};
