// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionTransformerPipeline.h"

#ifdef WITH_EDITOR
#include "MeshPartitionDependencyInterface.h"
#include "UObject/Class.h"
#endif // WITH_EDITOR

namespace UE::MeshPartition
{

#if WITH_EDITOR

void UTransformerPipeline::GatherDependencies(MeshPartition::IDependencyInterface& InDependencies) const
{
	for (const TInstancedStruct<UE::MeshPartition::FTransformer>& Transformer : Transformers)
	{
		if (!Transformer.IsValid())
		{
			continue;
		}

		// Include code versions in the build hash used by both compiled-section reuse modes.
		const UScriptStruct* TransformerStruct = Transformer.GetScriptStruct();
		if (TransformerStruct->HasMetaData(TEXT("MegaMeshClassVersion")))
		{
			InDependencies += TransformerStruct->GetIntMetaData(TEXT("MegaMeshClassVersion"));
		}

		Transformer.Get().GatherDependencies(InDependencies);
	}
}

#endif // WITH_EDITOR

} // namespace UE::MeshPartition
