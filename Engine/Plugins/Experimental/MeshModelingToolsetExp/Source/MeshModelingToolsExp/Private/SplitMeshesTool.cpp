// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SplitMeshesTool.h"
#include "ComponentSourceInterfaces.h"
#include "Drawing/PreviewGeometryActor.h"
#include "InteractiveToolManager.h"
#include "ToolTargetManager.h"
#include "ToolBuilderUtil.h"
#include "ToolSetupUtil.h"
#include "ModelingToolTargetUtil.h"
#include "ModelingObjectsCreationAPI.h"
#include "Selection/ToolSelectionUtil.h"
#include "VertexConnectedComponents.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshTransforms.h"
#include "DynamicSubmesh3.h"
#include "Selections/GeometrySelectionUtil.h"
#include "Util/ColorConstants.h"
#include "Misc/ScopedSlowTask.h"

#include "TargetInterfaces/DynamicMeshProvider.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"

#if WITH_EDITOR
#include "AssetUtils/DeleteAssetUtil.h" // for discarding assets created before a cancel
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(SplitMeshesTool)

using namespace UE::Geometry;

#define LOCTEXT_NAMESPACE "USplitMeshesTool"

/*
 * ToolBuilder
 */
const FToolTargetTypeRequirements& USplitMeshesToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements({
		UMaterialProvider::StaticClass(),
		UDynamicMeshProvider::StaticClass(),
		UPrimitiveComponentBackedTarget::StaticClass()
		});
	return TypeRequirements;
}

UMultiTargetWithSelectionTool* USplitMeshesToolBuilder::CreateNewTool(const FToolBuilderState& SceneState) const
{
	return NewObject<USplitMeshesTool>(SceneState.ToolManager);
}



/*
 * Tool
 */


void USplitMeshesTool::Setup()
{
	UInteractiveTool::Setup();

	OutputTypeProperties = NewObject<UCreateMeshObjectTypeProperties>(this);
	OutputTypeProperties->InitializeDefaultWithAuto();
	OutputTypeProperties->OutputType = UCreateMeshObjectTypeProperties::AutoIdentifier;
	OutputTypeProperties->RestoreProperties(this, TEXT("OutputTypeFromInputTool"));
	OutputTypeProperties->WatchProperty(OutputTypeProperties->OutputType, [this](FString) { OutputTypeProperties->UpdatePropertyVisibility(); });
	AddToolPropertySource(OutputTypeProperties);

	BasicProperties = NewObject<USplitMeshesToolProperties>(this);
	BasicProperties->RestoreProperties(this);
	BasicProperties->WatchProperty(BasicProperties->SplitMethod, [this](ESplitMeshesMethod) { UpdateSplitMeshes(); });
	BasicProperties->WatchProperty(BasicProperties->ConnectVerticesThreshold, [this](double) { UpdateSplitMeshes(); });
	BasicProperties->WatchProperty(BasicProperties->bShowPreview, [this](bool bShowPreview) { UpdatePreviewVisibility(bShowPreview); });
	AddToolPropertySource(BasicProperties);

	static FGetMeshParameters GetMeshParams;
	GetMeshParams.bWantMeshTangents = true;
	
	SourceMeshes.SetNum(Targets.Num());
	bool bHasSelection = false;
	for (int32 k = 0; k < Targets.Num(); ++k)
	{
		SourceMeshes[k].Mesh = UE::ToolTarget::GetDynamicMeshCopy(Targets[k], GetMeshParams);
		SourceMeshes[k].Materials = UE::ToolTarget::GetMaterialSet(Targets[k]).Materials;
		bHasSelection = bHasSelection || HasGeometrySelection(k);
	}
	BasicProperties->bIsInSelectionMode = bHasSelection;

	PerTargetPreviews.Reserve(Targets.Num());
	for (int32 TargetIdx = 0; TargetIdx < Targets.Num(); ++TargetIdx)
	{
		UPreviewGeometry* PreviewGeom = PerTargetPreviews.Add_GetRef(NewObject<UPreviewGeometry>(this));
		PreviewGeom->CreateInWorld(UE::ToolTarget::GetTargetActor(Targets[TargetIdx])->GetWorld(), UE::ToolTarget::GetLocalToWorldTransform(Targets[TargetIdx]));
	}
	PreviewMaterial = ToolSetupUtil::GetVertexColorMaterial(GetToolManager(), false);

	UpdateSplitMeshes();

	SetToolDisplayName(LOCTEXT("ToolName", "Split"));
}

void USplitMeshesTool::UpdatePreviewVisibility(bool bShowPreview)
{
	checkSlow(Targets.Num() == SplitMeshes.Num());
	for (int32 PreviewIdx = 0; PreviewIdx < PerTargetPreviews.Num(); ++PreviewIdx)
	{
		PerTargetPreviews[PreviewIdx]->SetAllVisible(bShowPreview);
		UE::ToolTarget::SetSourceObjectVisible(Targets[PreviewIdx], !bShowPreview || SplitMeshes[PreviewIdx].bNoComponents);
	}
}

bool USplitMeshesTool::CanAccept() const
{
	return Super::CanAccept();
}

void USplitMeshesTool::OnShutdown(EToolShutdownType ShutdownType)
{
	for (UPreviewGeometry* PreviewGeom : PerTargetPreviews)
	{
		PreviewGeom->Disconnect();
	}

	// make sure source objects are visible
	for (int32 ComponentIdx = 0; ComponentIdx < Targets.Num(); ComponentIdx++)
	{
		UE::ToolTarget::ShowSourceObject(Targets[ComponentIdx]);
	}

	OutputTypeProperties->SaveProperties(this, TEXT("OutputTypeFromInputTool"));
	BasicProperties->SaveProperties(this);

	if (ShutdownType == EToolShutdownType::Accept)
	{
		const int32 TotalNewMeshes = CountNewMeshes();

		GetToolManager()->BeginUndoTransaction(LOCTEXT("SplitMeshesToolTransactionName", "Split Meshes"));

		TArray<AActor*> NewSelectedActors;
		TArray<UObject*> NewAssets;
		TSet<AActor*> DeleteActors;
		int32 MeshIndex = 0;
		bool bCancelled = false;

		// Each output mesh is a separate asset build, so splitting into many parts can take a while.
		FScopedSlowTask SlowTask(static_cast<float>(TotalNewMeshes), LOCTEXT("SplitMeshesCreating", "Creating Meshes..."));
		SlowTask.MakeDialogDelayed(0.5f, true);

		for (int32 ti = 0; ti < Targets.Num() && bCancelled == false; ++ti)
		{
			FComponentsInfo& SplitInfo = SplitMeshes[ti];
			if (SplitInfo.bNoComponents)
			{
				continue;
			}
			AActor* TargetActor = UE::ToolTarget::GetTargetActor(Targets[ti]);
			check(TargetActor != nullptr);

			FTransform3d SourceTransform = UE::ToolTarget::GetLocalToWorldTransform(Targets[ti]);
			FString AssetName = TargetActor->GetActorNameOrLabel();

			FCreateMeshObjectParams BaseMeshObjectParams;
			BaseMeshObjectParams.TargetWorld = GetTargetWorld();

			if (OutputTypeProperties->OutputType == UCreateMeshObjectTypeProperties::AutoIdentifier)
			{
				UE::ToolTarget::ConfigureCreateMeshObjectParams(Targets[ti], BaseMeshObjectParams);
			}
			else
			{
				OutputTypeProperties->ConfigureCreateMeshObjectParams(BaseMeshObjectParams);
			}

			bool bAllPartsCreated = true;
			int32 NumComponents = SplitInfo.Meshes.Num();
			for (int32 k = 0; k < NumComponents; ++k)
			{
				if (SlowTask.ShouldCancel())
				{
					bCancelled = true;
					bAllPartsCreated = false;
					break;
				}
				SlowTask.EnterProgressFrame(1.0f, FText::Format(
					LOCTEXT("SplitMeshesProgress", "Creating Mesh {0} of {1}..."), ++MeshIndex, TotalNewMeshes));

				FCreateMeshObjectParams NewMeshObjectParams = BaseMeshObjectParams;
				NewMeshObjectParams.BaseName = FString::Printf(TEXT("%s_%d"), *AssetName, k);
				FTransform3d PartTransform = SourceTransform;
				PartTransform.SetTranslation(SourceTransform.GetTranslation() + SplitInfo.Origins[k]);
				NewMeshObjectParams.Transform = (FTransform)PartTransform;
				if (BasicProperties->bTransferMaterials)
				{
					NewMeshObjectParams.Materials = SplitInfo.Materials[k];
				}
				NewMeshObjectParams.SetMesh(MoveTemp(SplitInfo.Meshes[k]));

				FCreateMeshObjectResult Result = UE::Modeling::CreateMeshObject(GetToolManager(), MoveTemp(NewMeshObjectParams));
				if (Result.IsOK())
				{
					NewSelectedActors.Add(Result.NewActor);
					// null for output types that are Actor-only, such as Volumes and Dynamic Mesh Actors
					if (Result.NewAsset != nullptr)
					{
						NewAssets.Add(Result.NewAsset);
					}
				}
				else
				{
					// creation can also be cancelled by the interactive asset-path prompt
					bAllPartsCreated = false;
				}
			}

			// only remove a source once all of its parts exist, so nothing is deleted without a replacement
			if (bAllPartsCreated)
			{
				DeleteActors.Add(TargetActor);
			}
		}

		if (bCancelled)
		{
			SlowTask.EnterProgressFrame(0.0f, LOCTEXT("SplitMeshesRemoving", "Removing created Meshes..."));

			// destroys the Actors spawned so far and drops the transaction, so the undo history is left as it was
			// and nothing in the undo buffer still refers to the new assets
			GetToolManager()->CancelUndoTransaction();

			// the assets are created outside the transaction, so they have to be removed directly
			int32 RemovedCount = 0;
#if WITH_EDITOR
			RemovedCount = UE::AssetUtils::DeleteNewlyCreatedAssets(NewAssets);
#endif
			GetToolManager()->DisplayMessage(
				FText::Format(LOCTEXT("SplitMeshesCancelled", "Split cancelled. Removed {0} of {1} Meshes that had been created."), RemovedCount, NewAssets.Num()),
				EToolMessageLevel::UserWarning);
		}
		else
		{
			for (AActor* DeleteActor : DeleteActors)
			{
				DeleteActor->Destroy();
			}

			if (NewSelectedActors.Num() > 0)
			{
				ToolSelectionUtil::SetNewActorSelection(GetToolManager(), NewSelectedActors);
			}

			GetToolManager()->EndUndoTransaction();
		}
	}
}




int32 USplitMeshesTool::CountNewMeshes() const
{
	int32 Count = 0;
	for (const FComponentsInfo& SplitInfo : SplitMeshes)
	{
		Count += SplitInfo.bNoComponents ? 0 : SplitInfo.Meshes.Num();
	}
	return Count;
}


void USplitMeshesTool::UpdateSplitMeshes()
{
	SplitMeshes.Reset();
	SplitMeshes.SetNum(SourceMeshes.Num());
	NoSplitCount = 0;

	int32 VisColorIdx = 0;

	for (int32 si = 0; si < SourceMeshes.Num(); ++si)
	{
		FComponentsInfo& SplitInfo = SplitMeshes[si];
		const FDynamicMesh3* SourceMesh = &SourceMeshes[si].Mesh;
		const TArray<UMaterialInterface*> SourceMaterials = SourceMeshes[si].Materials;

		TArray<TArray<int32>> ComponentTriIndices;
		int32 NumComponents = 0;

		auto FillComponentTriIndicesFromTriIDs = [&ComponentTriIndices, &NumComponents, SourceMesh](TFunctionRef<int32(int32)> TIDtoID)
			{
				TMap<int32, int32> ComponentIDMap;
				for (int32 TID : SourceMesh->TriangleIndicesItr())
				{
					int32 CompID = TIDtoID(TID);
					int32* FoundIdx = ComponentIDMap.Find(CompID);
					int32 UseIdx = -1;
					if (FoundIdx)
					{
						UseIdx = *FoundIdx;
					}
					else
					{
						UseIdx = ComponentTriIndices.AddDefaulted();
						ComponentIDMap.Add(CompID, UseIdx);
					}
					ComponentTriIndices[UseIdx].Add(TID);
				}
				NumComponents = ComponentTriIndices.Num();
			};

		// triangles of the geometry selection, and of the rest of the mesh; only filled when there is a selection
		TArray<int32> SelectedTriangles;
		TArray<int32> UnselectedTriangles;

		const bool bMeshHasGeometrySelection = HasGeometrySelection(si);
		if (bMeshHasGeometrySelection)
		{
			// when there is a geometry selection, ignore any computations the Split Tool would normally have done to
			// decide where to split the mesh; instead split into 2 meshes: the selected geometry, and everything else
			TSet<int32> SelectionTriangles;
			UE::Geometry::EnumerateSelectionTriangles(GetGeometrySelection(si), *SourceMesh,
				[&](int32 TriangleID) { SelectionTriangles.Add(TriangleID); });

			SelectedTriangles = SelectionTriangles.Array();
			for (int32 TID : SourceMesh->TriangleIndicesItr())
			{
				if (SelectionTriangles.Contains(TID) == false)
				{
					UnselectedTriangles.Add(TID);
				}
			}

			// a selection covering the whole mesh is not a split; splitting anyway would emit an empty second mesh
			NumComponents = (UnselectedTriangles.Num() > 0) ? 2 : 1;
		}
		else if (BasicProperties->SplitMethod == ESplitMeshesMethod::ByMeshTopology || BasicProperties->SplitMethod == ESplitMeshesMethod::ByVertexOverlap)
		{
			FVertexConnectedComponents Components(SourceMesh->MaxVertexID());
			Components.ConnectTriangles(*SourceMesh);
			if (BasicProperties->SplitMethod == ESplitMeshesMethod::ByVertexOverlap)
			{
				Components.ConnectCloseVertices(*SourceMesh, BasicProperties->ConnectVerticesThreshold, 2);
			}
			FillComponentTriIndicesFromTriIDs([&](int32 TID)->int32 { return Components.GetComponent(SourceMesh->GetTriangle(TID).A); });
		}
		else if (BasicProperties->SplitMethod == ESplitMeshesMethod::ByPolyGroup)
		{
			FillComponentTriIndicesFromTriIDs([&](int32 TID)->int32 { return SourceMesh->GetTriangleGroup(TID); });
		}
		else if (BasicProperties->SplitMethod == ESplitMeshesMethod::ByMaterialID)
		{
			if (SourceMesh->HasAttributes())
			{
				if (const FDynamicMeshMaterialAttribute* MaterialID = SourceMesh->Attributes()->GetMaterialID())
				{
					FillComponentTriIndicesFromTriIDs([&](int32 TID)->int32 { return MaterialID->GetValue(TID); });
				}
			}
		}
		
		if (NumComponents < 2)
		{
			PerTargetPreviews[si]->RemoveAllTriangleSets();
			SplitInfo.bNoComponents = true;
			NoSplitCount++;
			continue;
		}
		SplitInfo.bNoComponents = false;

		SplitInfo.Meshes.SetNum(NumComponents);
		SplitInfo.Materials.SetNum(NumComponents);
		SplitInfo.Origins.SetNum(NumComponents);
		for (int32 k = 0; k < NumComponents; ++k)
		{
			FDynamicSubmesh3 SubmeshCalc;
			if (bMeshHasGeometrySelection)
			{
				// k == 0 is the selected geometry, k == 1 is the rest of the mesh
				SubmeshCalc = FDynamicSubmesh3(SourceMesh, (k == 0) ? SelectedTriangles : UnselectedTriangles);
			}
			else
			{
				// if statement should always be true- components should always have been calculated & populated when there's no geometry selection
				if (ensure(!ComponentTriIndices.IsEmpty()))
				{
					SubmeshCalc = FDynamicSubmesh3(SourceMesh, ComponentTriIndices[k]);
				}
			}

			FDynamicMesh3& Submesh = SubmeshCalc.GetSubmesh();
			TArray<UMaterialInterface*> NewMaterials;

			// remap materials
			FDynamicMeshMaterialAttribute* MaterialIDs = Submesh.HasAttributes() ? Submesh.Attributes()->GetMaterialID() : nullptr;
			if (MaterialIDs)
			{
				TArray<int32> UniqueIDs;
				for (int32 tid : Submesh.TriangleIndicesItr())
				{
					int32 MaterialID = MaterialIDs->GetValue(tid);
					int32 Index = UniqueIDs.IndexOfByKey(MaterialID);
					if (Index == INDEX_NONE)
					{
						int32 NewMaterialID = UniqueIDs.Num();
						UniqueIDs.Add(MaterialID);
						NewMaterials.Add(SourceMaterials.IsValidIndex(MaterialID) ? SourceMaterials[MaterialID] : nullptr);
						MaterialIDs->SetValue(tid, NewMaterialID);
					}
					else
					{
						MaterialIDs->SetValue(tid, Index);
					}
				}
			}
			
			// TODO: Consider whether to expose bCenterPivots as an option to the user
			constexpr bool bCenterPivots = false;
			FVector3d Origin = FVector3d::ZeroVector;
			if (bCenterPivots)
			{
				// reposition mesh
				FAxisAlignedBox3d Bounds = Submesh.GetBounds();
				Origin = Bounds.Center();
				MeshTransforms::Translate(Submesh, -Origin);
			}

			SplitInfo.Meshes[k] = MoveTemp(Submesh);
			SplitInfo.Materials[k] = MoveTemp(NewMaterials);
			SplitInfo.Origins[k] = Origin;
		}

		PerTargetPreviews[si]->CreateOrUpdateTriangleSet(TEXT("Components"), 1, [&](int32, TArray<FRenderableTriangle>& Triangles)
			{	
				for (const UE::Geometry::FDynamicMesh3& Mesh : SplitInfo.Meshes)
				{
					++VisColorIdx;
					FColor MeshColor = LinearColors::SelectFColor(VisColorIdx);

					for (int32 TID : Mesh.TriangleIndicesItr())
					{
						FVector3d Normal = Mesh.GetTriNormal(TID);
						FIndex3i Tri = Mesh.GetTriangle(TID);
						FRenderableTriangleVertex A(Mesh.GetVertex(Tri.A), FVector2D(0, 0), Normal, MeshColor);
						FRenderableTriangleVertex B(Mesh.GetVertex(Tri.B), FVector2D(1, 0), Normal, MeshColor);
						FRenderableTriangleVertex C(Mesh.GetVertex(Tri.C), FVector2D(1, 1), Normal, MeshColor);
						Triangles.Add(FRenderableTriangle(PreviewMaterial, A, B, C));
					}
				}
			}, SourceMeshes[si].Mesh.TriangleCount());
	}

	const int32 NewMeshCount = CountNewMeshes();
	if (BasicProperties->NumNewMeshes != NewMeshCount)
	{
		BasicProperties->NumNewMeshes = NewMeshCount;
		NotifyOfPropertyChangeByTool(BasicProperties);
	}
	GetToolManager()->DisplayMessage(
		FText::Format(LOCTEXT("SplitCountMessage", "Split Meshes into parts. Accept will create {0} new Meshes."), NewMeshCount),
		EToolMessageLevel::UserNotification);

	if (NoSplitCount > 0)
	{
		GetToolManager()->DisplayMessage(
			FText::Format(LOCTEXT("NoComponentsMessage", "{0} of {1} Input Meshes cannot be Split."), NoSplitCount, SourceMeshes.Num()), EToolMessageLevel::UserWarning);
	}
	else
	{
		GetToolManager()->DisplayMessage(FText(), EToolMessageLevel::UserWarning);
	}

	UpdatePreviewVisibility(BasicProperties->bShowPreview);

}



#undef LOCTEXT_NAMESPACE

