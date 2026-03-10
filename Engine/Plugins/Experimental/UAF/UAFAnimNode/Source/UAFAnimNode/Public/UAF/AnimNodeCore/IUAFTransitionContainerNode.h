// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeInterfaceId.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

namespace UE::UAF
{
	/**
	 * IUAFTransitionContainerNode
	 *
	 * Interface implemented by Nodes which use transitions, in order to be notified when the transition completes
	 */
	struct IUAFTransitionContainerNode
	{
		static constexpr FUAFAnimNodeInterfaceId InterfaceId = FUAFAnimNodeInterfaceId::MakeFromString(TEXT("IUAFTransitionContainerNode"));

		virtual ~IUAFTransitionContainerNode() = default;

		// Called by transitions when they complete
		virtual void NotifyTransitionComplete() = 0;
	};
	
}
