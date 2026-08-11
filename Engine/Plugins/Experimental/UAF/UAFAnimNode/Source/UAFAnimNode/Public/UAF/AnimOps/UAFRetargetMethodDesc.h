// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"

#include "UAFRetargetMethodDesc.generated.h"

namespace UE::UAF
{
	template <typename AllocatorType, typename SetAllocator>
	struct TReferencePose;
	using FReferencePose = TReferencePose<FDefaultAllocator, FDefaultSetAllocator>;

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
		 * Creates the method's op. The op consumes one pose and produces one pose in the active named set.
		 * A null op (the base implementation) selects plain remapping.
		 * @param InSourceRefPose    Address of the node's source bind pose pointer, which the node refreshes
		 *                           every frame. Ops keep this address and read through it during evaluation,
		 *                           they must not copy the pointed-to value.
		 */
		virtual TUniquePtr<FUAFAnimOp> CreateOp(const FReferencePose* const* InSourceRefPose) const
		{
			return nullptr;
		}
	};
}
