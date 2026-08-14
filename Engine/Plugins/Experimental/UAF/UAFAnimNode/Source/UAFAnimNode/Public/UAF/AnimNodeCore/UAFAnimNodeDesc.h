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

		// Creates a new node instance based on the current node data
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
