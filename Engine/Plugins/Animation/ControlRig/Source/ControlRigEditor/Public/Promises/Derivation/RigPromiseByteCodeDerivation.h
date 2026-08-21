// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Promises/RigPromise.h"

#define UE_API CONTROLRIGEDITOR_API

struct FRigVMByteCode;

namespace UE::ControlRigEditor::Promises
{
	/** A promise derived from a spawn site of the byte code. */
	struct FRigByteCodeDerivedPromise
	{
		FRigPromise Promise;

		/** Whether one run can reach the spawn site more than once, which is what leaves the count without a ceiling. */
		bool bRepeatable = false;
	};

	/**
	 * The result of one byte-code promise derivation.
	 * Mostly a place holder to return a more detailed report in the future (e.g. which count shapes went unrecognised)
	 */
	struct FRigPromiseByteCodeDerivationResult
	{
		TArray<FRigByteCodeDerivedPromise> Promises;

		/** If true, an import skeleton node sits in the graph */
		bool bWithImportSkeleton = false;
	};

	/**
	 * Derives a promise for every element a construction event can spawn.
	 *
	 * The byte code states what the graph can do, so a site inside a branch no run took is derived like
	 * any other. Reads no hierarchy, so nothing here depends on a rig having constructed.
	 */
	class FRigPromiseByteCodeDerivation
	{
	public:
		UE_API explicit FRigPromiseByteCodeDerivation(const FRigVMByteCode& InByteCode);

		[[nodiscard]] UE_API FRigPromiseByteCodeDerivationResult Compute() const;

		/** The first instruction of each construction event. An element the editor imports for a rig carries one of these. */
		[[nodiscard]] TArray<int32> CollectConstructionEntryInstructions() const;

	private:
		const FRigVMByteCode& ByteCode;
	};
}

#undef UE_API
