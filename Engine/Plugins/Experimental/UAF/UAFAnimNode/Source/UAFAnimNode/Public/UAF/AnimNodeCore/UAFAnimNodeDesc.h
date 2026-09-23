// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescInterfaceId.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

#include "UAFAnimNodeDesc.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	struct FUAFAnimNodeDesc;

	/**
	 * Descriptors that an interface query has yet to look at.
	 *
	 * A descriptor that wraps another adds what it wraps here rather than answering for it. FindInterface
	 * pops the stack until it finds the interface or runs out of descriptors.
	 *
	 * This uses a heap fallback where FUAFAnimNodeVisitorStack uses TMemStackAllocator, because descriptor queries
	 * run in editor and UI code outside of any FMemMark scope.
	 */
	using FUAFAnimNodeDescVisitorStack = TArray<FUAFAnimNodeDesc*, TInlineAllocator<8>>;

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

		// Returns a pointer to the specified interface from this descriptor or from a descriptor it wraps,
		// or nullptr when none of them implements it
		template<typename InterfaceType> [[nodiscard]] InterfaceType* FindInterface();
		template<typename InterfaceType> [[nodiscard]] const InterfaceType* FindInterface() const;

		/**
		 * Returns a pointer to the specified interface when this descriptor implements it, or nullptr.
		 *
		 * Add the descriptors this one wraps to VisitorStack instead of answering on their behalf. A
		 * descriptor that answers for what it wraps makes Cast report an interface it does not implement,
		 * and a caller that writes back through that answer replaces the wrong descriptor.
		 *
		 * The stack is last in, first out. A descriptor that wraps several descriptors adds them in reverse
		 * order, so that they are queried in the order they are declared.
		 */
		[[nodiscard]] virtual void* GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack);

	private:
		// Internal implementation of FindInterface call
		[[nodiscard]] UE_API void* FindInterfaceImpl(FUAFAnimNodeDescInterfaceId Id);
	};

	// Casts a descriptor to the specified interface type, returns null if the descriptor doesn't implement it
	// This asks the descriptor alone. Use FindInterface to reach a descriptor it wraps as well
	template<class InterfaceType> [[nodiscard]] InterfaceType* Cast(FUAFAnimNodeDesc* Desc);
	template<class InterfaceType> [[nodiscard]] const InterfaceType* Cast(const FUAFAnimNodeDesc* Desc);

	// Casts a descriptor to the specified interface type, asserts if the descriptor doesn't implement it
	// Like Cast, this asks the descriptor alone
	template<class InterfaceType> [[nodiscard]] InterfaceType* CastChecked(FUAFAnimNodeDesc* Desc);
	template<class InterfaceType> [[nodiscard]] const InterfaceType* CastChecked(const FUAFAnimNodeDesc* Desc);

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	template <typename InterfaceType>
	inline InterfaceType* FUAFAnimNodeDesc::FindInterface()
	{
		return static_cast<InterfaceType*>(FindInterfaceImpl(InterfaceType::InterfaceId));
	}

	template <typename InterfaceType>
	inline const InterfaceType* FUAFAnimNodeDesc::FindInterface() const
	{
		return const_cast<FUAFAnimNodeDesc*>(this)->FindInterface<InterfaceType>();
	}

	inline void* FUAFAnimNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack)
	{
		return nullptr;
	}

	template<class InterfaceType>
	inline InterfaceType* Cast(FUAFAnimNodeDesc* Desc)
	{
		if (Desc == nullptr)
		{
			return nullptr;
		}

		// The descriptors this one wraps are discarded: a cast reports what Desc implements itself
		FUAFAnimNodeDescVisitorStack VisitorStack;
		void* Result = Desc->GetInterface(InterfaceType::InterfaceId, VisitorStack);

		return Result != nullptr ? static_cast<InterfaceType*>(Result) : nullptr;
	}

	template<class InterfaceType>
	inline const InterfaceType* Cast(const FUAFAnimNodeDesc* Desc)
	{
		return Cast<InterfaceType>(const_cast<FUAFAnimNodeDesc*>(Desc));
	}

	template<class InterfaceType>
	inline InterfaceType* CastChecked(FUAFAnimNodeDesc* Desc)
	{
		if (Desc == nullptr)
		{
			return nullptr;
		}

		FUAFAnimNodeDescVisitorStack VisitorStack;
		void* Result = Desc->GetInterface(InterfaceType::InterfaceId, VisitorStack);
		checkf(Result != nullptr, TEXT("Attempted to cast an anim node descriptor to an interface it does not implement."));

		return Result != nullptr ? static_cast<InterfaceType*>(Result) : nullptr;
	}

	template<class InterfaceType>
	inline const InterfaceType* CastChecked(const FUAFAnimNodeDesc* Desc)
	{
		return CastChecked<InterfaceType>(const_cast<FUAFAnimNodeDesc*>(Desc));
	}
}

#undef UE_API
