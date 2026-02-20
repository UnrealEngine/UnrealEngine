// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDataInterfaceId.h"

#include "UAFAnimNodeData.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	class FUAFAnimGraphUpdateContext;
	class FUAFAnimNode;

	/**
	 * FUAFAnimNodeData
	 *
	 * Base struct for anim node shared data.
	 * Node data must live at least as long as node instances that use it.
	 */
	USTRUCT()
	struct FUAFAnimNodeData
	{
		GENERATED_BODY()
	
		virtual ~FUAFAnimNodeData() = default;
	
		// Creates a new node instance based on the current node data
		UE_API virtual TSharedPtr<FUAFAnimNode> CreateInstance(FUAFAnimGraphUpdateContext& Context) const;

		// Returns a pointer to the specified interface or nullptr if the interface is not supported by the current node data
		template<typename InterfaceType> InterfaceType* GetInterface();
		template<typename InterfaceType> const InterfaceType* GetInterface() const;

	protected:
		virtual void* GetInterface(FUAFAnimNodeDataInterfaceId Id);
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	template <typename InterfaceType>
	inline InterfaceType* FUAFAnimNodeData::GetInterface()
	{
		return static_cast<InterfaceType*>(GetInterface(InterfaceType::InterfaceId));
	}

	template <typename InterfaceType>
	inline const InterfaceType* FUAFAnimNodeData::GetInterface() const
	{
		return static_cast<const InterfaceType*>(const_cast<FUAFAnimNodeData*>(this)->GetInterface(InterfaceType::InterfaceId));
	}

	inline void* FUAFAnimNodeData::GetInterface(FUAFAnimNodeDataInterfaceId Id)
	{
		return nullptr;
	}
}

#undef UE_API
