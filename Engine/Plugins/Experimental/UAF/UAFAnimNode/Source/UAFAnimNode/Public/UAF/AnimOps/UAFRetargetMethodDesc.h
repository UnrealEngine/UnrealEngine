// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimOps/UAFRetargetAnimOp.h"

#include "UAFRetargetMethodDesc.generated.h"

namespace UE::UAF
{
	class FUAFAnimGraphUpdateContext;

	/**
	 * FUAFRetargetMethodDesc
	 *
	 * Describes a retargeting method and creates its runtime op. Derive in any plugin to add a method,
	 * it automatically appears in the retarget method pickers. Method settings are UPROPERTYs on the
	 * derived struct. An unset method means plain remapping.
	 */
	USTRUCT()
	struct FUAFRetargetMethodDesc
	{
		GENERATED_BODY()

		virtual ~FUAFRetargetMethodDesc() = default;

		/**
		 * Creates an op that retargets source input into the active target set.
		 * Failed ops leave input unchanged for fallback remapping. Null selects plain remapping.
		 */
		virtual TUniquePtr<FUAFRetargetAnimOp> CreateOp() const
		{
			return nullptr;
		}

		/**
		 * Resolves the method's variable bindings against the graph's variables and writes them into
		 * the op's runtime variable storage. Called by the owning node every PreUpdate because variable
		 * access is only available during the update phase.
		 */
		virtual void EvaluateVariableBindings(const FUAFAnimGraphUpdateContext& InContext, FUAFAnimOp* InOp) const
		{
		}

	};
}
