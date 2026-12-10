// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "IActorPickerMode.h"
#include "Templates/SharedPointer.h"

class AActor;
class SWidget;
class UActorComponent;
class UWorld;

/** Delegate used to filter components in the actor/component pickers. */
DECLARE_DELEGATE_RetVal_OneParam(bool, FOnShouldFilterComponent, const UActorComponent* /*ActorComponent*/);
/** Delegate called when a component is picked. */
DECLARE_DELEGATE_OneParam(FOnComponentSelected, const UActorComponent* /*ActorComponent*/);

/**
 * Interface that produces SceneOutliner-backed actor/component picker widgets without the caller
 * depending on the SceneOutliner module. Implemented by the SceneOutliner module and registered as a
 * raw-pointer singleton on module startup. Lets lower modules (e.g. PropertyEditor) embed the outliner
 * browse tree in their own picker chrome.
 */
class ISceneOutlinerActorPickerProvider
{
public:
	virtual ~ISceneOutlinerActorPickerProvider() = default;

	/**
	 * Create the actor-picker tree widget used inside the PropertyEditor actor picker menu's "Browse" section.
	 * @param CurrentActor							If set, the matching actor is selected and framed in the tree
	 * @param bAllowPickingLevelInstanceContent		Whether actors inside level instances may be picked
	 * @param bShowTransient						Whether transient actors are shown
	 * @param ActorFilter							Predicate deciding which actors are shown
	 * @param OnActorSelected						Called when an actor is selected
	 */
	virtual TSharedRef<SWidget> CreateActorPickerTree(
		AActor* CurrentActor,
		bool bAllowPickingLevelInstanceContent,
		bool bShowTransient,
		FOnShouldFilterActor ActorFilter,
		FOnActorSelected OnActorSelected) const = 0;

	/**
	 * Create the component-picker tree widget used inside the PropertyEditor component picker menu's "Browse" section.
	 * @param PickerWorld		Optional world to display (null = default)
	 * @param bShowTransient	Whether transient actors are shown
	 * @param ActorFilter		Predicate deciding which owning actors are shown
	 * @param ComponentFilter	Predicate deciding which components are shown
	 * @param OnComponentSelected	Called when a component is selected
	 */
	virtual TSharedRef<SWidget> CreateComponentPickerTree(
		UWorld* PickerWorld,
		bool bShowTransient,
		FOnShouldFilterActor ActorFilter,
		FOnShouldFilterComponent ComponentFilter,
		FOnComponentSelected OnComponentSelected) const = 0;

	/**
	 * Create the actor-picker popup widget used by the PropertyEditor eyedropper anchor button.
	 * @param ActorFilter		Predicate deciding which actors are shown
	 * @param OnActorSelected	Called when an actor is selected
	 */
	virtual TSharedRef<SWidget> CreateActorPickerPopup(
		FOnShouldFilterActor ActorFilter,
		FOnActorSelected OnActorSelected) const = 0;

	/** Set/Get the active implementation (registered by the SceneOutliner module on startup). May be null if that module is not loaded. */
	static EDITORFRAMEWORK_API void Set(ISceneOutlinerActorPickerProvider* InInstance);
	static EDITORFRAMEWORK_API ISceneOutlinerActorPickerProvider* Get();
};
