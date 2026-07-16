// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BakingAnimationKeySettings.h"
#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/StructOnScope.h"

class ISequencer;

namespace UE::ControlRigEditor
{
class FConstraintListItem;
/**
 * View model backing SBakeConstraintsView. It owns a private copy of the constraints to bake (so it never aliases
 * items owned by another view model) along with the bake settings, and performs the bake itself.
 */
class FBakeConstraintsViewModel : public FNoncopyable
{
public:

	/** Broadcast whenever the list of items changes. */
	DECLARE_MULTICAST_DELEGATE(FOnListChanged);

	/**
	 * @param InItemsToBake The constraints to bake. Each item is deep-copied so this view model owns its own instances.
	 * @param InSequencer   The sequencer the bake (and the frame-number UI) operate against.
	 */
	FBakeConstraintsViewModel(TConstArrayView<TSharedPtr<FConstraintListItem>> InItemsToBake, TWeakPtr<ISequencer> InSequencer);
	~FBakeConstraintsViewModel();

	/** Items to bake, exposed to the list view. */
	const TArray<TSharedPtr<FConstraintListItem>>& GetListItems() const { return ListItems; }

	/** Delegate fired after the item list changes. */
	FOnListChanged& OnListChanged() { return OnListChangedDelegate; }

	/** The bake settings being edited, for binding to a structure details view. */
	TSharedPtr<TStructOnScope<FBakingAnimationKeySettings>> GetBakeSettings() const { return Settings; }

	/** The quick-bake settings being edited, for binding to a structure details view. */
	TSharedPtr<TStructOnScope<FBakingAnimationKeySettings>> GetQuickBakeSettings() const { return QuickBakeSettings; }

	/** The sequencer this bake operates against. */
	TWeakPtr<ISequencer> GetSequencer() const { return WeakSequencer; }

	/** Whether BakeSelected is valid to call (there is something to bake and the settings are usable). */
	bool CanBake() const;

	/** Bakes every constraint in the list using the current settings. */
	void BakeSelected();

	/** Bakes every constraint in the list using the current settings, then removes those constraints. */
	void BakeAndDelete();

	/** Bakes every constraint in the list immediately using the quick-bake settings, persisting them to config. */
	void QuickBake();

private:

	/** Items to bake (owned copies). */
	TArray<TSharedPtr<FConstraintListItem>> ListItems;

	/** Fired after ListItems changes. */
	FOnListChanged OnListChangedDelegate;

	/** Sequencer the bake operates against. */
	TWeakPtr<ISequencer> WeakSequencer;

	/** Editable bake settings, displayed by the view. Persisted to / restored from the edit mode settings. */
	TSharedPtr<TStructOnScope<FBakingAnimationKeySettings>> Settings;

	/** Editable quick-bake settings, displayed in the constraint list row's Quick Bake submenu. Persisted to / restored from the edit mode settings. */
	TSharedPtr<TStructOnScope<FBakingAnimationKeySettings>> QuickBakeSettings;
};
}
