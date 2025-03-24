// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundVertex.h"
#include "Templates/SharedPointer.h"


namespace Metasound
{
	class IOperatorData;

	class METASOUNDGRAPHCORE_API FNode : public INode
	{
		public:
			FNode(const FVertexName& InInstanceName, const FGuid& InInstanceID, const FNodeClassMetadata& InInfo, TSharedPtr<const IOperatorData> InOperatorData={});

			virtual ~FNode() = default;

			/** Return the name of this specific instance of the node class. */
			virtual const FVertexName& GetInstanceName() const override;

			/** Return the ID of this specific instance of the node class. */
			virtual const FGuid& GetInstanceID() const override;

			/** Return metadata associated with this node. */
			virtual const FNodeClassMetadata& GetMetadata() const override;

			virtual const FVertexInterface& GetVertexInterface() const override;

			virtual void SetDefaultInput(const FVertexName& InVertexName, const FLiteral& InLiteral) override;

			virtual TSharedPtr<const IOperatorData> GetOperatorData() const override;
		private:

			FVertexName InstanceName;
			FGuid InstanceID;
			FNodeClassMetadata Info;
			TSharedPtr<const IOperatorData> OperatorData;
	};
}
