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
 * View model backing the bake UI (SBakeConstraintsView and the constraint list's Quick Bake button). It holds the
 * constraints to bake along with the bake settings, and performs the bake itself.
 *
 * Lives for as long as the constraints editor: whoever owns the selection pushes it in through SetItemsToBake, so the
 * bake dialog, the Quick Bake button and the Quick Bake command all act on the same items and the same settings.
 */
class FBakeConstraintsViewModel : public FNoncopyable
{
public:

	/** Broadcast whenever the list of items changes. */
	DECLARE_MULTICAST_DELEGATE(FOnListChanged);

	FBakeConstraintsViewModel();
	~FBakeConstraintsViewModel();

	/** Items to bake, exposed to the list view. */
	const TArray<TSharedPtr<FConstraintListItem>>& GetListItems() const { return ListItems; }

	/** Replaces the constraints to bake. The items themselves are shared with the caller, not copied. */
	void SetItemsToBake(TArray<TSharedPtr<FConstraintListItem>> InItemsToBake);

	/** Delegate fired after the item list changes. */
	FOnListChanged& OnListChanged() { return OnListChangedDelegate; }

	/** The bake settings being edited, for binding to a structure details view. */
	TSharedPtr<TStructOnScope<FBakingAnimationKeySettings>> GetBakeSettings() const { return Settings; }

	/** The quick-bake settings being edited, for binding to a structure details view. */
	TSharedPtr<TStructOnScope<FBakingAnimationKeySettings>> GetQuickBakeSettings() const { return QuickBakeSettings; }

	/** The sequencer this bake operates against. Resolved on demand, since it changes as sequences are opened and closed. */
	TWeakPtr<ISequencer> GetSequencer() const;

	/** Whether BakeSelected is valid to call (there is something to bake and the settings are usable). */
	bool CanBake() const;

	/** Whether QuickBake is valid to call (there is something to bake, usable settings, and a sequencer to bake into). */
	bool CanQuickBake() const;

	/** Bakes every constraint in the list using the current settings. */
	void BakeSelected();

	/** Bakes every constraint in the list using the current settings, then removes those constraints. */
	void BakeAndDelete();

	/** Bakes every constraint in the list immediately using the quick-bake settings, persisting them to config. */
	void QuickBake();

private:

	/** Items to bake, shared with whoever pushed them in through SetItemsToBake. */
	TArray<TSharedPtr<FConstraintListItem>> ListItems;

	/** Fired after ListItems changes. */
	FOnListChanged OnListChangedDelegate;

	/** Editable bake settings, displayed by the view. Persisted to / restored from the edit mode settings. */
	TSharedPtr<TStructOnScope<FBakingAnimationKeySettings>> Settings;

	/** Editable quick-bake settings, displayed in the Quick Bake button's dropdown. Persisted to / restored from the edit mode settings. */
	TSharedPtr<TStructOnScope<FBakingAnimationKeySettings>> QuickBakeSettings;
};
}
