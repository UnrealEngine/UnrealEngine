// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Promises/RigPromise.h"

#define UE_API CONTROLRIGEDITOR_API

class UControlRig;

namespace UE::ControlRigEditor::Promises
{
	/**
	 * The result of one post-construct promise derivation.
	 * Mostly a place holder to return a more detailed report in the future (e.g. which elements reached no promise)
	 */
	struct FRigPromisePostConstructDerivationResult
	{
		/**
		 * One promise per static element, each covering exactly one element and carrying no spawn site.
		 *
		 * The ID is the one the element carries as metadata, invalid where the element carries none.
		 */
		TArray<FRigPromise> Promises;
	};

	/**
	 * Derives a promise for every element a construction holds that no spawn created.
	 *
	 * A static element yields a whole promise here, because the byte-code derivation produces none for it.
	 * A spawned element yields nothing, since the byte code already covers what a spawn produces and one
	 * run of a graph carries nothing about the next. Reads a constructed hierarchy and writes nothing.
	 */
	class FRigPromisePostConstructDerivation
	{
	public:
		UE_NONCOPYABLE(FRigPromisePostConstructDerivation)

		UE_API explicit FRigPromisePostConstructDerivation(const UControlRig& InConstructedRig UE_LIFETIMEBOUND);

		[[nodiscard]] UE_API FRigPromisePostConstructDerivationResult Compute() const;

	private:
		const UControlRig& ConstructedRig;
	};
}

#undef UE_API
