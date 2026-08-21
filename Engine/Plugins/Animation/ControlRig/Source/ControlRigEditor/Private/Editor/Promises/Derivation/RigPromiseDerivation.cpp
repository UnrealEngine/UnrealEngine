// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPromiseDerivation.h"

#include "Misc/AssertionMacros.h"
#include "Promises/Derivation/RigPromiseByteCodeDerivation.h"

namespace UE::ControlRigEditor::Promises
{
	const FRigPromise& FRigPromiseDerivation::FMergedPromise::GetDerivedPromise() const
	{
		check(ByteCodeDerived);

		return ByteCodeDerived->Promise;
	}

	FRigPromiseDerivation::FRigPromiseDerivation(const UControlRig& InConstructedRig, FRigPromiseStore& InOutPromiseStore)
		: ConstructedRig(InConstructedRig)
		, PromiseStore(InOutPromiseStore)
	{
	}

	FRigPromiseDerivationResult FRigPromiseDerivation::ComputeAfterConstruction()
	{
		return FRigPromiseDerivationResult();
	}

	TArray<FRigPromiseDerivation::FMergedPromise> FRigPromiseDerivation::MergeBySpawnPath(TConstArrayView<FRigByteCodeDerivedPromise> InByteCodeDerivedPromises, TConstArrayView<FRigPostConstructDerivedPromise> InPostConstructDerivedPromises) const
	{
		return TArray<FMergedPromise>();
	}

	void FRigPromiseDerivation::ApplyMergedPromises(TConstArrayView<FMergedPromise> InMergedPromises)
	{
	}

	FRigPromise* FRigPromiseDerivation::FindStoredPromise(const FRigPromise& InDerived, const TSet<FGuid>& InTakenPromiseIDs)
	{
		return nullptr;
	}

	void FRigPromiseDerivation::ApplyToStoredPromise(const FMergedPromise& InMergedPromise, FRigPromise& InOutStoredPromise) const
	{
	}

	void FRigPromiseDerivation::FileByTenability()
	{
	}
}
