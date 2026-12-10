// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/ArrayView.h"
#include "Templates/SharedPointer.h"
#include "Misc/Optional.h"

#define UE_API SEQUENCER_API

class ISequencer;

namespace UE::Sequencer
{

	class FSequencerBakingSetupRestore 
	{
	public:
		FSequencerBakingSetupRestore() = delete;
		/**
		 * Scoped setup for baking from a focused sub-sequence: turns Evaluate Sub Sequences In Isolation on for the lifetime
		 * of this object and back off on destruction. Does nothing when the root sequence is focused, the setting is already
		 * on, or Sequencer.SubsequenceAnimBakeInIsolation is disabled.
		 */
		UE_API FSequencerBakingSetupRestore(TSharedPtr<ISequencer>& SequencerPtr);

		/**
		 * As the constructor above, but leaves the setting unchanged if any of InBakedBindings (bindings in the focused
		 * sequence) is a proxy, see IsProxyForSpawnableOutsideFocusedSequence. A proxy's spawnable only spawns when its owning
		 * sequence evaluates, so in isolation the bake would have nothing to record. The setting applies to every binding
		 * baked in the scope, so a bake of both proxy and other bindings should use one scope for each group.
		 */
		UE_API FSequencerBakingSetupRestore(TSharedPtr<ISequencer>& SequencerPtr, TConstArrayView<FGuid> InBakedBindings);
		UE_API ~FSequencerBakingSetupRestore();

		/**
		 * Whether InBinding, a binding in the focused sequence, or a possessable it is a child of, is a proxy: a possessable
		 * bound, directly or through a chain of other proxies, to a binding that a sequence outside the focused one owns,
		 * such as a spawnable of the parent that plays the focused sequence. The parents of every possessable in the chain
		 * are checked too, since a child possessable only resolves through its parent's objects.
		 */
		UE_API static bool IsProxyForSpawnableOutsideFocusedSequence(ISequencer& InSequencer, const FGuid& InBinding);
		
	private:
		TWeakPtr<ISequencer> WeakSequencer;
		TOptional<bool> bRestoreShouldEvaluateSubSequencesInIsolation;
		
	};

} // namespace UE::Sequencer

#undef UE_API
