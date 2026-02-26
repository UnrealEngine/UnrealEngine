// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeInterfaceId.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	class FUAFAnimNode;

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
		virtual FUAFAnimNodePtr GetSource() const = 0;

		// Returns the target node we are transitioning towards to
		virtual FUAFAnimNodePtr GetTarget() const = 0;

		// Returns whether or not the transition has completed
		virtual bool IsComplete() const = 0;
	};
}

#undef UE_API
