// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class ISequencer;

namespace UE::Doodle
{

/** 
 * Listens to sequencer selection changes. 
 * If a doodle binding is selected, the binding's scene becomes 'active' (requires Doodle.Sequencer.EditSelection to be true).
 */
class FSequencerSelection
{
public:
	explicit FSequencerSelection(const TSharedRef<ISequencer>& InSequencer);
	~FSequencerSelection();

	/** Returns true if the sequencer this selection was made for is still valid */
	bool IsValid() const;

	/** Returns the sequencer this selection was made for, or null if destroyed. */
	TSharedPtr<ISequencer> GetSequencer() const;

private:
	/** Called when sequencer selection changes. Activates any doodle binding that is selected in the sequencer. */
	void OnSelectionChangedObjectGuids(TArray<FGuid> InSelectedGuids);

	/** Called when the sequencer closes. Clears active providers. */
	void OnSequencerClosed(TSharedRef<ISequencer> InSequencer);

	/** Removes the active providers for this sequencer selection */
	void ClearActiveProviders();

	/** Scope the doodles of the focused sequence register themselves within */
	UObject* GetProviderScope() const;

	TWeakPtr<ISequencer> SequencerWeak;

	/** Scope the last selection was processed on */
	TWeakObjectPtr<UObject> LastScopeWeak;

	FDelegateHandle SelectionChangedHandle;
	FDelegateHandle CloseHandle;
};

} // UE::Doodle
