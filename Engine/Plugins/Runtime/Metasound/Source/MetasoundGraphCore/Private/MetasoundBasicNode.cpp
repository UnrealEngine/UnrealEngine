// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundBasicNode.h"

#include "MetasoundNodeInterface.h"
#include "Templates/SharedPointer.h"

namespace Metasound
{
	FBasicNode::FBasicNode(FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InClassMetadata)
	: NodeData(MoveTemp(InNodeData))
	, ClassMetadata(MoveTemp(InClassMetadata))
	{
	}

	/** Return the name of this specific instance of the node class. */
	const FName& FBasicNode::GetInstanceName() const
	{
		return NodeData.Name;
	}

	/** Return the ID of this specific instance of the node class. */
	const FGuid& FBasicNode::GetInstanceID() const
	{
		return NodeData.ID;
	}

	/** Return the type name of this node. */
	const FNodeClassMetadata& FBasicNode::GetMetadata() const
	{
		return *ClassMetadata;
	}

	const FVertexInterface& FBasicNode::GetVertexInterface() const
	{
		return NodeData.Interface;
	}
}
