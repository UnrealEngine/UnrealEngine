// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Promises/RigPromise.h"
#include "Promises/RigPromiseStore.h"

class UControlRig;
class URigHierarchy;

namespace UE::ControlRigEditor::Promises
{
	/** Holds the result of derived promises and information about those promises that are no longer tenable, or removed entirely. */ 
	struct FRigPromiseDerivationResult
	{
		bool bPromisesChanged = false;

		/** Keys to tenable promises that promise less than before, e.g. due to shrinking their expected range. */
		TArray<FRigPromiseKey> WeakenedPromises;

		/** Promises that were removed from the rig entirely */
		TArray<FRigPromise> LostPromises;
	};

	/**
	 * Derives promises from a rig.
	 *
	 * Files what each derivation produced as tenable or untenable. 
	 *  Writes a static element's promise ID onto the asset hierarchy.
	 */
	class FRigPromiseDerivation
	{
	public:
		UE_NONCOPYABLE(FRigPromiseDerivation)

		FRigPromiseDerivation(
			UControlRig& InConstructedRig UE_LIFETIMEBOUND,
			URigHierarchy& InAssetHierarchy UE_LIFETIMEBOUND,
			FRigPromiseStore& InOutPromiseStore UE_LIFETIMEBOUND);

		/** Derives promises from constructed elements */
		FRigPromiseDerivationResult ComputeAfterConstruction();

	private:
		/** Matches the anchor of the derived promise, since an instruction index only holds for the compile it came from. */
		[[nodiscard]] const FRigPromise* FindStoredPromise(
			const FRigPromise& InDerived,
			const TSet<FRigPromiseKey>& InTakenPromiseKeys) const;

		/** Sets an ID to a promise for spawned elements. Sets a new one only if it wasn't set. */
		void AssignSpawnedPromiseIdentities(TArrayView<FRigPromise> InOutPromises) const;

		/** 
		 * Sets an ID to a promise for static elements. Sets a new one only if it wasn't set 
		 * or if this a duplicate, e.g. from copy pasting 
		 */
		void AssignStaticPromiseIdentities(TArrayView<FRigPromise> InOutPromises);

		/** Replaces the stored promises with the derived ones, and returns what that changed. */
		[[nodiscard]] FRigPromiseDerivationResult MergePromises(const FRigPromiseStore& InDerivedStore);

		/** The rig from which promises are derived */
		UControlRig& ConstructedRig;

		/** The write target for a static element's promise ID, only a write to the asset survives a compile. */
		URigHierarchy& AssetHierarchy;

		/** The promise store to write to */
		FRigPromiseStore& PromiseStore;
	};
}
