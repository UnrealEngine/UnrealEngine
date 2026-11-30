// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UObject/ObjectMacros.h"

#include "UAFSubTreeInput.generated.h"

namespace UE::UAF
{
	/**
	 * The type of a sub tree input.
	 * A sub tree input is a Parameter variable that holds a node for the asset to play, e.g. through a Sub Tree Input node.
	 * An anim tree graph authors a sub tree input as a pose input pin on the node that plays the asset.
	 * The graph compiles the node linked to that pin into the parameter.
	 * This type wraps FUAFAnimNodeDescEx so that only variables declared as sub tree inputs become pose pins.
	 */
	USTRUCT(BlueprintType, DisplayName = "UAF Sub Tree Input")
	struct FUAFSubTreeInput
	{
		GENERATED_BODY()

		/** The node to play. */
		UPROPERTY(EditAnywhere, Category = "Sub Tree")
		FUAFAnimNodeDescEx SubTree;

		/**
		 * Returns whether the host's parameter bindings wrote this value into the variable.
		 * Then the host authored SubTree, so a Sub Tree Input node resolves the bindings of SubTree against the host's variables.
		 * Returns false for the asset's own default, which resolves against the asset's variables.
		 */
		bool IsSuppliedByHost() const
		{
			return bSuppliedByHost;
		}

	private:
		// Only the bindings that apply the value can mark it, because the mark changes which variables a Sub Tree Input node reads.
		friend struct FAssetParameterBindingsInstance;

		// Not serialized: FAssetParameterBindingsInstance sets it each time it applies the value.
		bool bSuppliedByHost = false;
	};
}
