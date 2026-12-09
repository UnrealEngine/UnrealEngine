// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionRVTTransformer.h"

#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionDependencyInterface.h"
#include "MeshPartitionEditorModule.h"
#include "MeshPartitionPreviewSection.h"
#include "MeshPartitionPreviewComponents.h"
#include "VT/RuntimeVirtualTexture.h"

namespace UE::MeshPartition
{

bool FRVTTransformer::Prepare(TNotNull<AActor*> InSection) const
{
	TInlineComponentArray<MeshPartition::UPreviewMeshComponent*> PreviewMeshes(InSection);

	for (MeshPartition::UPreviewMeshComponent* PreviewMeshComponent : PreviewMeshes)
	{
		PreviewMeshComponent->RuntimeVirtualTextures = RuntimeVirtualTextures;
		PreviewMeshComponent->MarkRenderStateDirty();
	}

	return true;
}

UE::Tasks::FTask FRVTTransformer::Launch(MeshPartition::FTransformerContext& InTransformerContext) const
{
	return UE::Tasks::Launch(TEXT("FRVTTransformer::SetRuntimeVirtualTextures"), [this, &InTransformerContext]()
		{
			SetRuntimeVirtualTextures(InTransformerContext);
		},
		UE::Tasks::ETaskPriority::Normal,
		UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);
}

void FRVTTransformer::GatherDependencies(MeshPartition::IDependencyInterface& InDependencies) const
{
	for (URuntimeVirtualTexture* RuntimeVirtualTexture : RuntimeVirtualTextures)
	{
		if (RuntimeVirtualTexture == nullptr)
		{
			continue;
		}

		// We are just assigning the Virtual Textures, not doing something based on their content.
		InDependencies += RuntimeVirtualTexture->GetPathName();
	}
}

void FRVTTransformer::SetRuntimeVirtualTextures(const MeshPartition::FTransformerContext& InTransformerContext) const
{
	TSet<AActor*> Sections;
	
	for (const MeshPartition::FTransformerUnit& TransformerUnit : InTransformerContext.TransformerUnits)
	{
		AActor* Section = MeshPartition::ResolveSection(TransformerUnit);

		if (Section == nullptr)
		{
			continue;
		}

		Sections.Emplace(Section);
	}
	
	for (AActor* Section : Sections)
	{
		if (MeshPartition::APreviewSection* PreviewSection = Cast<MeshPartition::APreviewSection>(Section))
		{
			PreviewSection->SetRuntimeVirtualTextures(RuntimeVirtualTextures);
		}
		else if (MeshPartition::ACompiledSection* CompiledSection = Cast<MeshPartition::ACompiledSection>(Section))
		{
			CompiledSection->SetRuntimeVirtualTextures(RuntimeVirtualTextures);
		}
		else
		{
			checkf(false, TEXT("This should never happen. Transformers should only be applied on Preview or Compiled sections at the moment."));
		}
	}
}

} // namespace UE::MeshPartition
