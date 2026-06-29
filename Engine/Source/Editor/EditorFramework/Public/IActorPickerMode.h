// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"

class AActor;
class UClass;

DECLARE_DELEGATE_OneParam( FOnGetAllowedClasses, TArray<const UClass*>& );
DECLARE_DELEGATE_OneParam( FOnActorSelected, AActor* );
DECLARE_DELEGATE_RetVal_OneParam( bool, FOnShouldFilterActor, const AActor* );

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

	/** Exit actor picking mode */
	virtual void EndActorPickingMode() const = 0;

	/** @return Whether or not actor picking mode is currently active */
	virtual bool IsInActorPickingMode() const = 0;

	/** Set/Get the active implementation (registered by the ActorPickerMode module on startup). May be null if that module is not loaded. */
	static EDITORFRAMEWORK_API void Set(IActorPickerMode* InInstance);
	static EDITORFRAMEWORK_API IActorPickerMode* Get();
};
