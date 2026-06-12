// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	struct FUAFAnimNodeDesc;
	struct FUAFModifierAnimNodeDesc;

	/**
	 * FUAFModifierAnimNode
	 *
	 * Base struct for modifier anim node instance data. Modifiers have a single child that they wrap.
	 */
	struct FUAFModifierAnimNode : public FUAFAnimNode
	{
		static constexpr FUAFAnimNodeInterfaceId InterfaceId = FUAFAnimNodeInterfaceId::MakeFromString(TEXT("FUAFModifierAnimNode"));
		
		// Returns whether or not this modifier has a valid child
		bool HasChild() const;

		// Returns the modifier child, can be an invalid pointer if no child has been initialized
		const FUAFAnimNodePtr& GetChild() const;
		
		// Public accessor to dynamically assign the child of this modifier after the modifier was constructed
		// Nodes may want to override this if they need to update internal state when their child changes
		UE_API virtual void SetChild(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodePtr& Child);
		
	protected:
		UE_API explicit FUAFModifierAnimNode(FUAFAnimGraphUpdateContext& Context);

		// Initializes the modifier with the specified child
		UE_API void InitializeModifier(FUAFAnimGraphUpdateContext& Context, const FUAFModifierAnimNodeDesc& ModifierData);
		UE_API void InitializeModifier(FUAFAnimGraphUpdateContext& Context, const TInstancedStruct<FUAFAnimNodeDesc>& Child);
		UE_API void InitializeModifier(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodePtr& Child);
		
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;

		// Sets the modifier child
		void SetChild(const FUAFAnimNodePtr& NewChild);

	private:
		// Hide base implementation in favor of a simpler API
		using FUAFAnimNode::GetChildAt;
		using FUAFAnimNode::GetFirstChild;
		using FUAFAnimNode::SetChildAt;
		using FUAFAnimNode::AddChild;
		using FUAFAnimNode::RemoveChild;
		using FUAFAnimNode::RemoveChildAt;
		using FUAFAnimNode::HasChildren;
		using FUAFAnimNode::GetChildren;
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	inline bool FUAFModifierAnimNode::HasChild() const
	{
		return GetFirstChild().IsValid();
	}

	inline const FUAFAnimNodePtr& FUAFModifierAnimNode::GetChild() const
	{
		return GetFirstChild();
	}

	inline void FUAFModifierAnimNode::SetChild(const FUAFAnimNodePtr& NewChild)
	{
		SetChildAt(0, NewChild);
	}
}

#undef UE_API
