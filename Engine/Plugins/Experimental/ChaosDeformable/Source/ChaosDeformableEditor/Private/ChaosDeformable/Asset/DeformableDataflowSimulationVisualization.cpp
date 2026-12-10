// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosDeformable/Asset/DeformableDataflowSimulationVisualization.h"
#include "ChaosDeformable/DeformableComponent.h"
#include "Dataflow/DataflowEditorToolkit.h"
#include "Dataflow/DataflowSimulationViewportClient.h"
#include "Dataflow/DataflowSimulationScene.h"

#define LOCTEXT_NAMESPACE "ChaosDeformableAssetDataflowSimulationVisualization"

namespace UE::Chaos::Deformable
{
	const FName FDeformableDataflowSimulationVisualization::Name = FName("DeformableDataflowSimulationVisualization");

	FName FDeformableDataflowSimulationVisualization::GetName() const
	{
		return Name;
	}

	void FDeformableDataflowSimulationVisualization::ExtendSimulationVisualizationMenu(const TSharedPtr<FDataflowSimulationViewportClient>& ViewportClient, FMenuBuilder& MenuBuilder)
	{
		if (ViewportClient)
		{
			if (TSharedPtr<FDataflowEditorToolkit> Toolkit = ViewportClient->GetDataflowEditorToolkit().Pin())
			{
				if (const TSharedPtr<FDataflowSimulationScene>& SimulationScene = Toolkit->GetSimulationScene())
				{
					if (const UDeformableComponent* const DeformableComponent = GetDeformableComponent(SimulationScene.Get()))
					{
						DeformableEditorSimulationVisualization.RefreshMenusForDeformableComponent(DeformableComponent);  // Update the menus' content before building them
						DeformableEditorSimulationVisualization.ExtendViewportShowMenu(MenuBuilder, ViewportClient.ToSharedRef());
					}
				}
			}
		}
	}

	const UDeformableComponent* FDeformableDataflowSimulationVisualization::GetDeformableComponent(const FDataflowSimulationScene* SimulationScene) const
	{
		if (SimulationScene)
		{
			if (const TObjectPtr<AActor> PreviewActor = SimulationScene->GetPreviewActor())
			{
				return PreviewActor->GetComponentByClass<UDeformableComponent>();
			}
		}
		return nullptr;
	}

	void FDeformableDataflowSimulationVisualization::Draw(const FDataflowSimulationScene* SimulationScene, FPrimitiveDrawInterface* PDI)
	{
		DeformableEditorSimulationVisualization.DebugDrawSimulation(GetDeformableComponent(SimulationScene), PDI);
	}

	void FDeformableDataflowSimulationVisualization::DrawCanvas(const FDataflowSimulationScene* SimulationScene, FCanvas* Canvas, const FSceneView* SceneView)
	{
		DeformableEditorSimulationVisualization.DebugDrawSimulationTexts(GetDeformableComponent(SimulationScene), Canvas, SceneView);
	}

	FText FDeformableDataflowSimulationVisualization::GetDisplayString(const FDataflowSimulationScene* SimulationScene) const
	{
		return DeformableEditorSimulationVisualization.GetDisplayString(GetDeformableComponent(SimulationScene));
	}
}  // End namespace UE::Chaos::Deformable

#undef LOCTEXT_NAMESPACE 
 