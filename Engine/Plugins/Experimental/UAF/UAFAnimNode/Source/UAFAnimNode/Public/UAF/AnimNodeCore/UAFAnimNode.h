// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeInterfaceId.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	class FUAFAnimGraphUpdateContext;

	/**
	 * FUAFAnimNode
	 *
	 * An anim node instance
	 */
	class FUAFAnimNode
	{
	public:
		virtual ~FUAFAnimNode() = default;

		// Called during the update pass
		UE_API virtual void Update(FUAFAnimGraphUpdateContext& Context, float DeltaTime);

		// Returns a pointer to the specified interface or nullptr if the interface is not supported by the current node data
		template<typename InterfaceType> InterfaceType* GetInterface();
		template<typename InterfaceType> const InterfaceType* GetInterface() const;
		virtual void* GetInterface(FUAFAnimNodeInterfaceId Id);
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	template<typename InterfaceType>
	inline InterfaceType* FUAFAnimNode::GetInterface()
	{
		return static_cast<InterfaceType*>(GetInterface(InterfaceType::InterfaceId));
	}

	template<typename InterfaceType>
	inline const InterfaceType* FUAFAnimNode::GetInterface() const
	{
		return static_cast<const InterfaceType*>(const_cast<FUAFAnimNode*>(this)->GetInterface(InterfaceType::InterfaceId));
	}

	inline void* FUAFAnimNode::GetInterface(FUAFAnimNodeInterfaceId Id)
	{
		return nullptr;
	}
}

#undef UE_API
