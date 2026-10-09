// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/SkeletonConstructionVisualization.h"

#include "Dataflow/DataflowConstructionViewportClient.h"
#include "Dataflow/DataflowEditorCommands.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"

#define LOCTEXT_NAMESPACE "SkeletonConstructionVisualization"

namespace UE::Dataflow
{
	FName FSkeletonConstructionVisualization::Name = FName("SkeletonConstructionVisualization");

	TSharedPtr<const std::atomic<bool>> FSkeletonConstructionVisualization::GetBonesVisibility()
	{
		if (const IDataflowConstructionVisualization* const Visualization =
			FDataflowConstructionVisualizationRegistry::GetInstance().GetVisualization(Name))
		{
			return static_cast<const FSkeletonConstructionVisualization*>(Visualization)->BonesVisible;
		}
		return nullptr;
	}

	void FSkeletonConstructionVisualization::ExtendViewportShowMenu(
		const TSharedPtr<FDataflowConstructionViewportClient>& ViewportClient,
		FMenuBuilder& MenuBuilder)
	{
		MenuBuilder.BeginSection(TEXT("SkeletonVisualization"), LOCTEXT("SkeletonVisualizationSectionName", "Skeleton"));
		{
			MenuBuilder.AddMenuEntry(FDataflowEditorCommands::Get().ToggleBonesVisibility);
		}
		MenuBuilder.EndSection();
	}

	void FSkeletonConstructionVisualization::BindCommands(
		const TSharedPtr<FDataflowConstructionViewportClient>& ViewportClient,
		FUICommandList& CommandList)
	{
		const TSharedRef<std::atomic<bool>> SharedBonesVisible = BonesVisible;
		const TWeakPtr<FDataflowConstructionViewportClient> WeakViewportClient = ViewportClient;

		CommandList.MapAction(
			FDataflowEditorCommands::Get().ToggleBonesVisibility,
			FExecuteAction::CreateLambda([SharedBonesVisible, WeakViewportClient]()
			{
				SharedBonesVisible->store(!SharedBonesVisible->load());
				if (const TSharedPtr<FDataflowConstructionViewportClient> PinnedViewportClient = WeakViewportClient.Pin())
				{
					PinnedViewportClient->Invalidate();
				}
			}),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([SharedBonesVisible]()
			{
				return SharedBonesVisible->load();
			}));
	}
}

#undef LOCTEXT_NAMESPACE
