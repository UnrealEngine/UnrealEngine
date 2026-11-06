// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/SkeletonConstructionVisualization.h"

#include "Dataflow/DataflowBoneDrawing.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"

#define LOCTEXT_NAMESPACE "SkeletonConstructionVisualization"

namespace UE::Dataflow
{
	FName FSkeletonConstructionVisualization::Name = FName("SkeletonConstructionVisualization");

	void FSkeletonConstructionVisualization::ExtendViewportShowMenu(
		const TSharedPtr<FDataflowConstructionViewportClient>& ViewportClient,
		FMenuBuilder& MenuBuilder)
	{
		MenuBuilder.BeginSection(TEXT("SkeletonVisualization"), LOCTEXT("SkeletonVisualizationSectionName", "Skeleton"));
		{
			BoneDrawing::ExtendMenu(MenuBuilder);
		}
		MenuBuilder.EndSection();
	}

	void FSkeletonConstructionVisualization::BindCommands(
		const TSharedPtr<FDataflowConstructionViewportClient>& ViewportClient,
		FUICommandList& CommandList)
	{
		BoneDrawing::BindCommands(CommandList);
	}
}

#undef LOCTEXT_NAMESPACE
