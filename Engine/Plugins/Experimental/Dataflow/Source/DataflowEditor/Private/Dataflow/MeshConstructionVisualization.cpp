// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/MeshConstructionVisualization.h"
#include "Components/DynamicMeshComponent.h"
#include "Dataflow/DataflowConstructionViewportClient.h"
#include "Dataflow/DataflowConstructionScene.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"

#define LOCTEXT_NAMESPACE "MeshConstructionVisualization"

namespace UE::Dataflow
{
	FName FMeshConstructionVisualization::Name = FName("MeshConstructionVisualization");

	void FMeshConstructionVisualization::ExtendViewportShowMenu(const TSharedPtr<FDataflowConstructionViewportClient>& ViewportClient, FMenuBuilder& MenuBuilder)
	{
		MenuBuilder.BeginSection(TEXT("MeshVisualization"), LOCTEXT("MeshVisualizationSectionName", "Mesh"));
		{
			const FUIAction MeshNormalsToggleAction(
				FExecuteAction::CreateLambda([this, ViewportClient]()
					{
						bMeshNormalsVisualizationEnabled = !bMeshNormalsVisualizationEnabled;
						if (ViewportClient)
						{
							ViewportClient->Invalidate();
						}
					}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this]()
					{
						return bMeshNormalsVisualizationEnabled;
					}));

			MenuBuilder.AddMenuEntry(LOCTEXT("MeshVisualization_NormalsEnabled", "Normals"),
				LOCTEXT("MeshVisualization_NormalsEnabled_TooltipText", "Draw mesh vertex normals"),
				FSlateIcon(),
				MeshNormalsToggleAction,
				NAME_None,
				EUserInterfaceActionType::ToggleButton);
		}
		MenuBuilder.EndSection();
	}

	void FMeshConstructionVisualization::Draw(const FDataflowConstructionScene* ConstructionScene, FPrimitiveDrawInterface* PDI)
	{
		if (bMeshNormalsVisualizationEnabled && ConstructionScene && PDI)
		{
			for (const UDynamicMeshComponent* const DynamicMeshComponent : ConstructionScene->GetDynamicMeshComponents())
			{
				if (const UE::Geometry::FDynamicMesh3* const Mesh = DynamicMeshComponent->GetMesh())
				{
					if (Mesh->HasAttributes())
					{
						if (const UE::Geometry::FDynamicMeshNormalOverlay* const NormalOverlay = Mesh->Attributes()->PrimaryNormals())
						{
							PDI->AddReserveLines(SDPG_World, NormalOverlay->ElementCount());

							for (int32 ElementIndex = 0; ElementIndex < NormalOverlay->MaxElementID(); ++ElementIndex)
							{
								if (NormalOverlay->IsElement(ElementIndex))
								{
									constexpr float LineLength = 2.0f;
									constexpr float LineThickness = 0.01f;
									constexpr FColor LineColor(15, 15, 240);

									const int32 ParentVtx = NormalOverlay->GetParentVertex(ElementIndex);
									const FVector Normal = (FVector)NormalOverlay->GetElement(ElementIndex);
									const FVector Origin = (FVector)Mesh->GetVertex(ParentVtx);
									PDI->DrawLine(Origin, Origin + LineLength * Normal, LineColor , SDPG_World, LineThickness);
								}
							}
						}
					}
				}
			}
		}
	}

}

#undef LOCTEXT_NAMESPACE 

