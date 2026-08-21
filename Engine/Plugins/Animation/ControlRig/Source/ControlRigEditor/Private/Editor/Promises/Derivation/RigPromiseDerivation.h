// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Misc/Guid.h"
#include "Promises/RigPromise.h"
#include "Promises/RigPromiseStore.h"

class UControlRig;

namespace UE::ControlRigEditor::Promises
{
	struct FRigByteCodeDerivedPromise;
	struct FRigPostConstructDerivedPromise;

	/**
	 * The result of one promise derivation.
	 * Mostly a place holder to return a more detailed report in the future (e.g. which promises are no longer tenable)
	 */
	struct FRigPromiseDerivationResult
	{
		bool bPromisesChanged = false;
	};

	/**
	 * Derives the promises a rig makes.
	 *
	 * Which promises exist comes from the byte code, so a spawn site which produced nothing is promised
	 * like any other. Which of them are tenable comes from the constructed hierarchy, because what a rig
	 * produces is only observable after a run. Syncs the store to the promises the rig makes now, so a
	 * promise whose spawn site is gone leaves the store with it.
	 *
	 * Call after construction has run.
	 */
	class FRigPromiseDerivation
		: FNoncopyable
	{
	public:
		FRigPromiseDerivation(const UControlRig& InConstructedRig, FRigPromiseStore& InOutPromiseStore);

		FRigPromiseDerivationResult ComputeAfterConstruction();

	private:
		/** One claim as both derivations state it. The post construct side can be unset. */
		struct FMergedPromise
		{
			const FRigByteCodeDerivedPromise* ByteCodeDerived = nullptr;
			const FRigPostConstructDerivedPromise* PostConstructDerived = nullptr;

			/** Returns the promise the byte code states. */
			[[nodiscard]] const FRigPromise& GetDerivedPromise() const;
		};

		[[nodiscard]] TArray<FMergedPromise> MergeBySpawnPath(TConstArrayView<FRigByteCodeDerivedPromise> InByteCodeDerivedPromises, TConstArrayView<FRigPostConstructDerivedPromise> InPostConstructDerivedPromises) const;

		void ApplyMergedPromises(TConstArrayView<FMergedPromise> InMergedPromises);

		/** Matches the anchor of the derived promise, since an instruction index only holds for the compile it came from. */
		[[nodiscard]] FRigPromise* FindStoredPromise(const FRigPromise& InDerived, const TSet<FGuid>& InTakenPromiseIDs);

		void ApplyToStoredPromise(const FMergedPromise& InMergedPromise, FRigPromise& InOutStoredPromise) const;

		void FileByTenability();

		const UControlRig& ConstructedRig;
		FRigPromiseStore& PromiseStore;

		/** The store as it stood before the derivation, which is what states a promise the rig no longer keeps. */
		FRigPromiseStore PromiseStoreSnapshot;

		/** The promises a derivation reached, so the rest carries no instruction of the current byte code. */
		TSet<FGuid> ReachedPromiseIDs;

		/** The promises the last run produced elements for. */
		TSet<FGuid> KeptPromiseIDs;
	};
}
