// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescInterfaceId.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

#include "UAFAnimNodeDesc.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	/**
	 * FUAFAnimNodeDesc
	 *
	 * Base struct for anim node shared data description.
	 * Node data must live at least as long as node instances that use it.
	 */
	USTRUCT(meta=(ShowTooltip=true, Hidden))
	struct FUAFAnimNodeDesc
	{
		GENERATED_BODY()
	
		virtual ~FUAFAnimNodeDesc() = default;

		// Makes a new node instance from this node data.
		//
		// This function must always give a valid node. It must never return null, even when the data is
		// incomplete or incorrect. Instead, return MakeAnimNode<FUAFNullPoseNode>(Context), and write a log
		// message or fail an ensure if the condition is an error.
		[[nodiscard]] UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const;

		// Returns a pointer to the specified interface or nullptr if the interface is not supported by the current node data
		template<typename InterfaceType> [[nodiscard]] InterfaceType* GetInterface();
		template<typename InterfaceType> [[nodiscard]] const InterfaceType* GetInterface() const;

		[[nodiscard]] virtual void* GetInterface(FUAFAnimNodeDescInterfaceId Id);
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	template <typename InterfaceType>
	inline InterfaceType* FUAFAnimNodeDesc::GetInterface()
	{
		return static_cast<InterfaceType*>(GetInterface(InterfaceType::InterfaceId));
	}

	template <typename InterfaceType>
	inline const InterfaceType* FUAFAnimNodeDesc::GetInterface() const
	{
		return static_cast<const InterfaceType*>(const_cast<FUAFAnimNodeDesc*>(this)->GetInterface(InterfaceType::InterfaceId));
	}

	inline void* FUAFAnimNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id)
	{
		return nullptr;
	}
}

#undef UE_API
