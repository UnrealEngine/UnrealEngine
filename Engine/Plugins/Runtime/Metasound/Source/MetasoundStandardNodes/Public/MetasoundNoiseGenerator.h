// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MetasoundFacade.h"
#include "MetasoundVertex.h"


namespace Metasound
{
	class METASOUNDSTANDARDNODES_API FNoiseNode : public FNodeFacade
	{
	public:
		FNoiseNode(const FVertexName& InName, const FGuid& InInstanceID, int32 InDefaultSeed);
		FNoiseNode(const FNodeInitData& InInitData);
		FNoiseNode(FNodeData InNodeData, TSharedRef<const FNodeClassMetadata> InClassMetadata);

		UE_DEPRECATED(5.6, "The default seed is stored on the vertex interface of the node")
		int32 GetDefaultSeed() const { return INDEX_NONE; }

		static FNodeClassMetadata CreateNodeClassMetadata();
	private:
	};
}
