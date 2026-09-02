// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Promises/RigPromise.h"
#include "Promises/RigPromiseStore.h"

class UControlRig;

namespace UE::ControlRigEditor::Promises
{
	struct FRigPromiseByteCodeDerivationResult;

	/**
	 * The result of one promise derivation.
	 * Mostly a place holder to return a more detailed report in the future (e.g. which promises are no longer tenable)
	 */
	struct FRigPromiseDerivationResult
	{
		bool bPromisesChanged = false;
	};

	/**
	 * Derives promises from a rig.
	 *
	 * Writes a derived store onto each module instance of a modular rig, so the rig reference is read-only
	 * while the instances it holds are not.
	 */
	class FRigPromiseDerivation
		: FNoncopyable
	{
	public:
		FRigPromiseDerivation(
			const UControlRig& InConstructedRig,
			const FRigPromiseByteCodeDerivationResult& InByteCodeDerived,
			FRigPromiseStore& InOutPromiseStore);

		/** The derivation result is held by reference, so a temporary would dangle before the compute runs. */
		FRigPromiseDerivation(
			const UControlRig&,
			FRigPromiseByteCodeDerivationResult&&,
			FRigPromiseStore&) = delete;

		FRigPromiseDerivationResult ComputeAfterConstruction();

	private:
		/** Matches the anchor of the derived promise, since an instruction index only holds for the compile it came from. */
		[[nodiscard]] const FRigPromise* FindStoredPromise(
			const FRigPromise& InDerived,
			const TSet<FRigPromiseKey>& InTakenPromiseKeys) const;

		const UControlRig& ConstructedRig;

		const FRigPromiseByteCodeDerivationResult& ByteCodeDerived;

		FRigPromiseStore& PromiseStore;
	};
}
