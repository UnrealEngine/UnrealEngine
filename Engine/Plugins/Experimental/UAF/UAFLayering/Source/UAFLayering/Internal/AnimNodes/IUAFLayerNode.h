// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeInterfaceId.h"

namespace UE::UAF::Layering
{
	struct IUAFLayerNode
	{
		static constexpr FUAFAnimNodeInterfaceId InterfaceId = FUAFAnimNodeInterfaceId::MakeFromString(TEXT("IUAFLayerNode"));

		virtual ~IUAFLayerNode() = default;
		virtual void ResetBlendState() = 0;
		virtual bool IsFullyBlendedOut() const = 0;
		virtual bool IsLayerBlendingOut() const = 0;
	};
}