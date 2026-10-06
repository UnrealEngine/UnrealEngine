// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::UAF
{
	class FUAFAnimGraphUpdateContext;
}

namespace UE::UAF
{
	/**
	 * TUAFInlineAnimNode
	 *
	 * Wraps an anim node to allow their usage inline withour incurring an extra heap allocation.
	 * This is suitable when a node knows the type of its child and it can be hardcoded.
	 */
	template <class AnimNodeType>
	class TUAFInlineAnimNode
	{
	public:
		explicit TUAFInlineAnimNode(FUAFAnimGraphUpdateContext& Context);

		// For an owner built by the clone path. The wrapped node is wired up by the owner's PostNetSerialize.
		explicit TUAFInlineAnimNode(EForceInit);

		// Returns a mutable pointer to the wrapped anim node
		[[nodiscard]] AnimNodeType* Get();

		// Indirection operator to facilitate usage
		[[nodiscard]] AnimNodeType* operator->();
		[[nodiscard]] const AnimNodeType* operator->() const;

		// Coerce to base type implicitly
		[[nodiscard]] operator AnimNodeType& ();
		[[nodiscard]] operator const AnimNodeType& () const;

		// Begins the destruction of the wrapped node unless it has already begun
		// An inline node is never queued for destruction. The base FUAFAnimNode::BeginDestroy of the owner begins it
		// when the node is in the owner's children. An owner that can detach its inline node must call this from its
		// own BeginDestroy override, so that the node's children are destroyed before the owner is.
		void BeginDestroy(FUAFAnimGraphUpdateContext& Context);

	private:
		// The inline anim node we wrap
		AnimNodeType Node;
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	template <class AnimNodeType>
	inline TUAFInlineAnimNode<AnimNodeType>::TUAFInlineAnimNode(FUAFAnimGraphUpdateContext& Context)
		: Node(Context)
	{
		// Add a reference we never remove, so ref counted pointers will never delete this inline instance
		Node.AddRef();
		Node.bIsInline = true;
	}

	template <class AnimNodeType>
	inline TUAFInlineAnimNode<AnimNodeType>::TUAFInlineAnimNode(EForceInit)
		: Node(ForceInit)
	{
		// Same reference the context constructor takes: an inline node lives in this wrapper, so a ref
		// counted pointer must never delete it
		Node.AddRef();
		Node.bIsInline = true;
	}

	template <class AnimNodeType>
	inline AnimNodeType* TUAFInlineAnimNode<AnimNodeType>::Get()
	{
		return &Node;
	}

	template <class AnimNodeType>
	inline AnimNodeType* TUAFInlineAnimNode<AnimNodeType>::operator->()
	{
		return &Node;
	}

	template <class AnimNodeType>
	inline const AnimNodeType* TUAFInlineAnimNode<AnimNodeType>::operator->() const
	{
		return &Node;
	}

	template <class AnimNodeType>
	inline TUAFInlineAnimNode<AnimNodeType>::operator AnimNodeType& ()
	{
		return Node;
	}

	template <class AnimNodeType>
	inline TUAFInlineAnimNode<AnimNodeType>::operator const AnimNodeType& () const
	{
		return Node;
	}

	template <class AnimNodeType>
	inline void TUAFInlineAnimNode<AnimNodeType>::BeginDestroy(FUAFAnimGraphUpdateContext& Context)
	{
		Node.ConditionalBeginDestroy(Context);
	}
}
