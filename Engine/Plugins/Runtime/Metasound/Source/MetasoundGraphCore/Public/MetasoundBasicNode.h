// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetasoundNodeInterface.h"
#include "Templates/SharedPointer.h"

namespace Metasound
{
	class METASOUNDGRAPHCORE_API FBasicNode : public INode
	{
		public:
			/** Construct a basic node.
			 *
			 * @param InNodeData - Information unique to this node instance. 
			 * @param InClassMetadata - Shared object representing the node class.
			 */
			FBasicNode(FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InClassMetadata);

			virtual ~FBasicNode() = default;

			/** Return the name of this specific instance of the node class. */
			virtual const FName& GetInstanceName() const override;

			/** Return the ID of this specific instance of the node class. */
			virtual const FGuid& GetInstanceID() const override;

			/** Return metadata associated with this node. */
			virtual const FNodeClassMetadata& GetMetadata() const override;

			/** Return the interface associated with this node instance. */
			virtual const FVertexInterface& GetVertexInterface() const override;

			/** Set the default literal for an input vertex. */
			virtual void SetDefaultInput(const FVertexName& InVertexName, const FLiteral& InLiteral) override;

			/** Return the configuration for this node. */
			virtual TSharedPtr<const IOperatorData> GetOperatorData() const override;

		private:

			FNodeData NodeData;
			TSharedRef<const FNodeClassMetadata> ClassMetadata;
	};
}

