// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "Misc/Guid.h"

class FStateTreeViewModel;
class UStateTree;
class UStateTreeState;

namespace UE::UAF::StateTreeUX
{
	/**
	 * The transition selected in the UX views, one per State Tree. Unreal's view model selects states only, so this
	 * sits beside it: selecting a transition also selects its owning state underneath (so Details shows the state
	 * whose transition it is), and any other state selection clears it. While a transition is selected, the owner's
	 * own pill does not draw as selected, as the design keeps the two exclusive.
	 */
	namespace TransitionSelection
	{
		void Select(FStateTreeViewModel& ViewModel, UStateTreeState& Owner, const FGuid& TransitionID);
		void Clear(const UStateTree& StateTree);

		/** The selected transition's ID, or an invalid one. */
		FGuid GetSelected(const UStateTree& StateTree);
		UStateTreeState* GetOwner(const UStateTree& StateTree);
		bool IsSelected(const UStateTree& StateTree, const FGuid& TransitionID);
		bool HasSelection(const UStateTree& StateTree);

		/** True while Select is moving the state selection, so the move does not clear the transition it is for. */
		bool IsSelecting();

		/** Fires whenever any tree's selected transition changes. */
		FSimpleMulticastDelegate& OnChanged();
	}
}
