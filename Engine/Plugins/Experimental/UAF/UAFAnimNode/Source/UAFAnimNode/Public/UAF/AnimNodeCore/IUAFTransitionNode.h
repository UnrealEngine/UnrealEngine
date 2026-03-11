// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeInterfaceId.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	/**
	 * IUAFTransitionNode
	 *
	 * Interface implemented by blend transitions
	 */
	struct IUAFTransitionNode
	{
		static constexpr FUAFAnimNodeInterfaceId InterfaceId = FUAFAnimNodeInterfaceId::MakeFromString(TEXT("IUAFTransitionNode"));

		virtual ~IUAFTransitionNode() = default;

		// Returns the source node we are transitioning away from
		[[nodiscard]] virtual const FUAFAnimNodePtr& GetSource() const = 0;

		// Returns the target node we are transitioning towards to
		[[nodiscard]] virtual const FUAFAnimNodePtr& GetTarget() const = 0;

		// Un-parents the source node and returns it
		// Can only be called when the transition has completed as this is used to steal ownership
		[[nodiscard]] virtual FUAFAnimNodePtr ReleaseSource() = 0;

		// Un-parents the target node and returns it
		// Can only be called when the transition has completed as this is used to steal ownership
		[[nodiscard]] virtual FUAFAnimNodePtr ReleaseTarget() = 0;

		// Returns whether or not the transition has completed
		[[nodiscard]] virtual bool IsComplete() const = 0;
	};
}

#undef UE_API
