// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/DataflowTemplateTool.h"

#include "Components/DynamicMeshComponent.h"
#include "ContextObjectStore.h"
#include "Dataflow/DataflowGraph.h"
#include "Dataflow/DataflowMesh.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowObjectInterface.h"
#include "Dataflow/DataflowTerminalNode.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshIndexMappings.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "DynamicMeshEditor.h"
#include "DynamicSubmesh3.h"
#include "Engine/World.h"
#include "InteractiveToolManager.h"
#include "Materials/MaterialInterface.h"
#include "ModelingToolTargetUtil.h"
#include "Nodes/DataflowToolsMeshTerminalNode.h"
#include "PreviewMesh.h"
#include "ReferenceSkeleton.h"
#include "Selection/StoredMeshSelectionUtil.h"
#include "Selections/GeometrySelectionUtil.h"
#include "SkeletalMesh/SkeletalMeshEditingInterface.h"
#include "TargetInterfaces/DynamicMeshCommitter.h"
#include "TargetInterfaces/DynamicMeshProvider.h"
#include "TargetInterfaces/MaterialProvider.h"
#include "TargetInterfaces/SkeletonProvider.h"
#include "ToolContextInterfaces.h"
#include "ToolTargetManager.h"
#include "TargetInterfaces/SceneComponentBackedTarget.h"
#include "ToolTargets/ToolTarget.h"

#define LOCTEXT_NAMESPACE "UDataflowTemplateTool"

namespace UE::DataflowTools::Private
{
	/**
	 * Replaces RegionTriangles of EditedMesh with RegionResult and welds the seam where the border is unchanged.
	 * Returns the added triangles.
	 */
	static TSet<int32> ReplaceRegion(UE::Geometry::FDynamicMesh3& EditedMesh, const TArray<int32>& RegionTriangles, const UE::Geometry::FDynamicMesh3& RegionResult)
	{
		using namespace UE::Geometry;

		// Vertices shared with the rest of the mesh: their open edges are the outer side of the seam
		const TSet<int32> RegionTriangleSet(RegionTriangles);
		TSet<int32> OuterBorderVertices;
		for (const int32 TriangleID : RegionTriangles)
		{
			const FIndex3i Triangle = EditedMesh.GetTriangle(TriangleID);
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 VertexID = Triangle[Corner];
				for (const int32 NeighborTriangleID : EditedMesh.VtxTrianglesItr(VertexID))
				{
					if (!RegionTriangleSet.Contains(NeighborTriangleID))
					{
						OuterBorderVertices.Add(VertexID);
						break;
					}
				}
			}
		}

		FDynamicMeshEditor Editor(&EditedMesh);
		constexpr bool bRemoveIsolatedVertices = true;
		Editor.RemoveTriangles(RegionTriangles, bRemoveIsolatedVertices);

		if (EditedMesh.HasAttributes() && RegionResult.HasAttributes())
		{
			constexpr bool bClearExisting = false;
			EditedMesh.Attributes()->EnableMatchingAttributes(*RegionResult.Attributes(), bClearExisting);
		}

		FMeshIndexMappings Mappings;
		Editor.AppendMesh(&RegionResult, Mappings);

		TSet<int32> NewRegionTriangles;
		NewRegionTriangles.Reserve(RegionResult.TriangleCount());
		TSet<int32> SeamEdges;
		
		for (const int32 ResultTriangleID : RegionResult.TriangleIndicesItr())
		{
			const int32 TriangleID = Mappings.GetNewTriangle(ResultTriangleID);
			NewRegionTriangles.Add(TriangleID);
			const FIndex3i TriangleEdges = EditedMesh.GetTriEdges(TriangleID);
			for (int32 Side = 0; Side < 3; ++Side)
			{
				const int32 EdgeID = TriangleEdges[Side];
				if (EditedMesh.IsBoundaryEdge(EdgeID))
				{
					SeamEdges.Add(EdgeID);
				}
			}
		}
		
		for (const int32 VertexID : OuterBorderVertices)
		{
			for (const int32 EdgeID : EditedMesh.VtxEdgesItr(VertexID))
			{
				const FIndex2i EdgeVertices = EditedMesh.GetEdgeV(EdgeID);
				if (EditedMesh.IsBoundaryEdge(EdgeID) && OuterBorderVertices.Contains(EdgeVertices.A) && OuterBorderVertices.Contains(EdgeVertices.B))
				{
					SeamEdges.Add(EdgeID);
				}
			}
		}

		FMergeCoincidentMeshEdges MergeSeam(&EditedMesh);
		MergeSeam.EdgesToMerge = &SeamEdges;
		MergeSeam.bWeldAttrsOnMergedEdges = true;
		MergeSeam.Apply();

		// Merging edges discards vertices, never triangles
		return NewRegionTriangles;
	}
}

bool UDataflowTemplateTool::IsValidTemplate(const UDataflow& TemplateAsset)
{
	return !FindMeshInputVariable(TemplateAsset).IsNone() && FindMeshTerminalNode(TemplateAsset) != nullptr;
}

FName UDataflowTemplateTool::FindMeshInputVariable(const UDataflow& TemplateAsset)
{
	if (const UPropertyBag* const VariablesStruct = TemplateAsset.Variables.GetPropertyBagStruct())
	{
		for (const FPropertyBagPropertyDesc& Desc : VariablesStruct->GetPropertyDescs())
		{
			const UClass* const VariableClass = Cast<const UClass>(Desc.ValueTypeObject);
			if (Desc.ValueType == EPropertyBagPropertyType::Object &&
				Desc.ContainerTypes.Num() == 0 &&
				VariableClass && 
				VariableClass->IsChildOf(UDataflowMesh::StaticClass()))
			{
				return Desc.Name;
			}
		}
	}
	return NAME_None;
}

const FDataflowToolsMeshTerminalNode* UDataflowTemplateTool::FindMeshTerminalNode(const UDataflow& TemplateAsset)
{
	const TSharedPtr<const UE::Dataflow::FGraph> TemplateGraph = TemplateAsset.GetDataflow();
	if (!TemplateGraph)
	{
		return nullptr;
	}

	// Only registered filter types are indexed by the graph, FDataflowTerminalNode is one of them
	for (const TSharedPtr<FDataflowNode>& Node : TemplateGraph->GetFilteredNodes(FDataflowTerminalNode::StaticType()))
	{
		if (Node && Node->IsActive())
		{
			if (const FDataflowToolsMeshTerminalNode* const MeshTerminalNode = Node->AsType<const FDataflowToolsMeshTerminalNode>())
			{
				return MeshTerminalNode;
			}
		}
	}
	return nullptr;
}

const FToolTargetTypeRequirements& UDataflowTemplateToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements ToolRequirements({
		UMaterialProvider::StaticClass(),
		UDynamicMeshProvider::StaticClass(),
		UDynamicMeshCommitter::StaticClass(),
		USceneComponentBackedTarget::StaticClass(),
		USkeletonProvider::StaticClass()
	});
	
	return ToolRequirements;
}

bool UDataflowTemplateToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	return SceneState.TargetManager->CountSelectedAndTargetable(SceneState, GetTargetRequirements()) == 1;
}

UInteractiveTool* UDataflowTemplateToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UToolTarget* const Target = SceneState.TargetManager->BuildFirstSelectedTargetable(SceneState, GetTargetRequirements());

	UDataflowTemplateTool* NewTool = NewObject<UDataflowTemplateTool>(SceneState.ToolManager);
	NewTool->SetTemplatePath(TemplatePath);
	NewTool->SetTarget(Target);
	NewTool->SetWorld(SceneState.World);

	UE::Geometry::FGeometrySelection Selection;
	if (UE::Geometry::GetCurrentGeometrySelectionForTarget(SceneState, Target, Selection))
	{
		NewTool->SetGeometrySelection(MoveTemp(Selection));
	}
	
	return NewTool;
}

void UDataflowTemplateTool::SetWorld(UWorld* InWorld)
{
	TargetWorld = InWorld;
}

void UDataflowTemplateTool::Setup()
{
	UInteractiveTool::Setup();
	SetToolDisplayName(LOCTEXT("ToolName", "Dataflow Template"));

	Properties = NewObject<UDataflowTemplateToolProperties>(this);
	InstanceOwner = NewObject<UDataflowInstanceOwner>(this);
	EvaluatedMesh = NewObject<UDataflowMesh>(this);

	if (UDataflow* const TemplateAsset = Cast<UDataflow>(TemplatePath.TryLoad()))
	{
		InstanceOwner->GetDataflowInstance().SetDataflowAsset(TemplateAsset);
		Properties->Template = TemplateAsset;

		MeshInputVariableName = FindMeshInputVariable(*TemplateAsset);
		Properties->Variables = TemplateAsset->Variables;
		if (!MeshInputVariableName.IsNone())
		{
			Properties->Variables.RemovePropertyByName(MeshInputVariableName);
		}
	}

	SkeletalMeshEditorContext = GetToolManager()->GetContextObjectStore()->FindContext<USkeletalMeshEditorContextObjectBase>();

	SourceMesh = UE::ToolTarget::GetDynamicMeshCopy(Target);
	const auto IsPartialRegion = [this](TArray<int32>& Triangles)
	{
		Triangles.RemoveAll([this](int32 TriangleID)
		{
			return !SourceMesh.IsTriangle(TriangleID);
		});
		return !Triangles.IsEmpty() && Triangles.Num() < SourceMesh.TriangleCount();
	};
	
	if (GeometrySelection.IsSet())
	{
		TSet<int32> SelectedTriangles;
		UE::Geometry::EnumerateSelectionTriangles(GeometrySelection.GetValue(), SourceMesh, [&SelectedTriangles](int32 TriangleID)
		{
			SelectedTriangles.Add(TriangleID);
		});
		
		SelectionTriangles = SelectedTriangles.Array();
		if (!IsPartialRegion(SelectionTriangles))
		{
			SelectionTriangles.Reset();
		}
	}
	
	if (SkeletalMeshEditorContext.IsValid())
	{
		IsolationTriangles = SkeletalMeshEditorContext->GetIsolatedTriangles();
		if (!IsPartialRegion(IsolationTriangles))
		{
			IsolationTriangles.Reset();
		}
	}
	
	Properties->bToolHasSelection = !SelectionTriangles.IsEmpty();

	AddToolPropertySource(Properties);

	if (const ISkeletonProvider* const SkeletonProvider = Cast<ISkeletonProvider>(Target))
	{
		SkeletonProvider->GetSkeleton().GetBoneAbsoluteTransforms(ComponentSpaceTransformsRefPose);
	}

	UE::ToolTarget::HideSourceObject(Target);

	PreviewMesh = NewObject<UPreviewMesh>(this);
	PreviewMesh->CreateInWorld(TargetWorld.Get(), UE::ToolTarget::GetLocalToWorldTransform(Target));
	PreviewMesh->SetMaterials(UE::ToolTarget::GetMaterialSet(Target).Materials);
	
	if (UDynamicMeshComponent* const PreviewComponent = Cast<UDynamicMeshComponent>(PreviewMesh->GetRootComponent()))
	{
		SkeletalMeshToolsHelper::SetupPreviewTangentMode(PreviewComponent);

		// Triangles out of the region go to the hidden secondary buffers
		PreviewComponent->EnableSecondaryTriangleBuffers([this](const UE::Geometry::FDynamicMesh3*, int32 TriangleID)
		{
			return bShowOnlyVisibleTriangles && !VisibleTriangles.Contains(TriangleID);
		});
		
		PreviewComponent->SetSecondaryBuffersVisibility(false);
	}

	PoseChangeDetector.GetNotifier().AddWeakLambda(this, [this](SkeletalMeshToolsHelper::FPoseChangeDetector::FPayload Payload)
	{
		using namespace SkeletalMeshToolsHelper;
		if (Payload.CurrentState == FPoseChangeDetector::PoseJustChanged || Payload.CurrentState == FPoseChangeDetector::PoseChanged)
		{
			bPosePreviewMesh = true;
		}
	});

	if (SkeletalMeshEditorContext.IsValid())
	{
		SkeletalMeshEditorContext->ToggleBoneManipulation(true);
	}

	UpdateResult();
}

void UDataflowTemplateTool::Shutdown(EToolShutdownType ShutdownType)
{
	// A property edited in the same frame as Accept has not been evaluated by OnTick yet
	if (ShutdownType == EToolShutdownType::Accept && bResultDirty)
	{
		UpdateResult();
	}

	if (SkeletalMeshEditorContext.IsValid())
	{
		SkeletalMeshEditorContext->ToggleBoneManipulation(false);
	}

	if (PreviewMesh)
	{
		PreviewMesh->Disconnect();
		PreviewMesh = nullptr;
	}

	if (Target && Target->IsValid())
	{
		UE::ToolTarget::ShowSourceObject(Target);

		if (ShutdownType == EToolShutdownType::Accept && bHasValidResult)
		{
			GetToolManager()->BeginUndoTransaction(LOCTEXT("ApplyTransaction", "Apply Dataflow Template"));
			
			constexpr bool bModifiedTopology = true;
			UE::ToolTarget::CommitDynamicMeshUpdate(Target, ResultMesh, bModifiedTopology);

			GetToolManager()->EndUndoTransaction();
		}
	}

	UInteractiveTool::Shutdown(ShutdownType);
}

void UDataflowTemplateTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	UInteractiveTool::OnPropertyModified(PropertySet, Property);
	bResultDirty = true;
}

void UDataflowTemplateTool::OnTick(float DeltaTime)
{
	if (bResultDirty)
	{
		UpdateResult();
	}

	if (SkeletalMeshEditorContext.IsValid())
	{
		PoseChangeDetector.CheckPose(GetComponentSpaceBoneTransforms(), SkeletalMeshEditorContext->GetMorphTargetWeights());
	}
	
	if (bPosePreviewMesh)
	{
		bPosePreviewMesh = false;
		PosePreviewMesh();
	}
}

void UDataflowTemplateTool::UpdateResult()
{
	using namespace UE::Geometry;

	bResultDirty = false;
	bHasValidResult = false;
	GetToolManager()->DisplayMessage(FText::GetEmpty(), EToolMessageLevel::UserWarning);

	const UDataflow* const TemplateAsset = InstanceOwner->GetDataflowInstance().GetDataflowAsset();
	const FDataflowToolsMeshTerminalNode* const TerminalNode = TemplateAsset ? FindMeshTerminalNode(*TemplateAsset) : nullptr;

	const TArray<int32>& RegionTriangles = GetRegionTriangles();
	bShowOnlyVisibleTriangles = !RegionTriangles.IsEmpty();
	VisibleTriangles = TSet<int32>(RegionTriangles);

	if (!TerminalNode || MeshInputVariableName.IsNone())
	{
		GetToolManager()->DisplayMessage(
			LOCTEXT("InvalidTemplate", "The Dataflow template must have a DataflowMesh variable and an active Dataflow Tools Mesh Terminal node."),
			EToolMessageLevel::UserWarning);
		PreviewMesh->UpdatePreview(&SourceMesh);
		PosePreviewMesh();
		return;
	}

	UDataflowMesh* const InputMesh = NewObject<UDataflowMesh>(InstanceOwner);
	if (!RegionTriangles.IsEmpty())
	{
		FDynamicSubmesh3 Region(&SourceMesh, RegionTriangles);
		InputMesh->SetDynamicMesh(MoveTemp(Region.GetSubmesh()));
	}
	else
	{
		InputMesh->SetDynamicMesh(SourceMesh);
	}
	InputMesh->SetMaterials(TArray<TObjectPtr<UMaterialInterface>>(UE::ToolTarget::GetMaterialSet(Target).Materials));

	FDataflowVariableOverrides& VariableOverrides = InstanceOwner->GetDataflowInstance().GetVariableOverrides();
	VariableOverrides.OverrideVariables(Properties->Variables);
	VariableOverrides.OverrideVariableObject(MeshInputVariableName, InputMesh);

	// The cache lives in the context: a new context per run re-evaluates the whole graph
	UE::Dataflow::FEngineContext Context(InstanceOwner);

	TOptional<FText> FirstEvaluationError;
	Context.GetOnContextLogMulticast().AddLambda([&FirstEvaluationError](const UE::Dataflow::FContext::FLogMessage& Message)
	{
		if (Message.Severity == EMessageSeverity::Error && !FirstEvaluationError.IsSet())
		{
			FirstEvaluationError = Message.Text;
		}
	});

	// The owner provides the variables and the result goes to a separate asset, as in CanvasDataflowBridge
	EvaluatedMesh->SetDynamicMesh(FDynamicMesh3());
	TerminalNode->Evaluate(Context);
	TerminalNode->SetAssetValue(EvaluatedMesh, Context);
	OnEvaluationCompleted(FirstEvaluationError);
}

void UDataflowTemplateTool::OnEvaluationCompleted(const TOptional<FText>& EvaluationError)
{
	using namespace UE::DataflowTools::Private;

	// Nodes failing with an error usually forward their input, so an error invalidates the result
	if (EvaluationError.IsSet() || !EvaluatedMesh->GetDynamicMesh() || EvaluatedMesh->GetDynamicMeshRef().TriangleCount() == 0)
	{
		GetToolManager()->DisplayMessage(
			EvaluationError.IsSet()
				? FText::Format(LOCTEXT("EvaluationError", "The Dataflow template evaluation failed: {0}"), EvaluationError.GetValue())
				: LOCTEXT("NoMesh", "The Dataflow template produced no mesh: check its variables and that its terminal Mesh input is connected."),
			EToolMessageLevel::UserWarning);
		PreviewMesh->UpdatePreview(&SourceMesh);
		PosePreviewMesh();
		return;
	}

	const TArray<int32>& RegionTriangles = GetRegionTriangles();
	if (!RegionTriangles.IsEmpty())
	{
		ResultMesh = SourceMesh;
		VisibleTriangles = ReplaceRegion(ResultMesh, RegionTriangles, EvaluatedMesh->GetDynamicMeshRef());
	}
	else
	{
		ResultMesh = EvaluatedMesh->GetDynamicMeshRef();
	}
	bHasValidResult = true;

	PreviewMesh->UpdatePreview(&ResultMesh, UPreviewMesh::ERenderUpdateMode::FullUpdate);
	PosePreviewMesh();
}

const TArray<int32>& UDataflowTemplateTool::GetRegionTriangles() const
{
	const bool bUseSelectionAsRegion = Properties->bIsolateGeometrySelection && !SelectionTriangles.IsEmpty();
	return bUseSelectionAsRegion ? SelectionTriangles : IsolationTriangles;
}

void UDataflowTemplateTool::PosePreviewMesh()
{
	using namespace UE::Geometry;

	const TArray<FTransform>& ComponentSpaceTransforms = GetComponentSpaceBoneTransforms();
	if (!SkeletalMeshEditorContext.IsValid() ||
		ComponentSpaceTransforms.IsEmpty() ||
		ComponentSpaceTransforms.Num() != ComponentSpaceTransformsRefPose.Num())
	{
		return;
	}

	const TArray<FMatrix> BoneMatrices = SkeletalMeshToolsHelper::ComputeBoneMatrices(ComponentSpaceTransformsRefPose, ComponentSpaceTransforms);
	const TMap<FName, float> MorphTargetWeights = SkeletalMeshEditorContext->GetMorphTargetWeights();
	const FDynamicMesh3& UnposedMesh = bHasValidResult ? ResultMesh : SourceMesh;

	constexpr bool bRebuildSpatial = false;
	PreviewMesh->DeferredEditMesh([&UnposedMesh, &BoneMatrices, &MorphTargetWeights](FDynamicMesh3& VisualMesh)
	{
		SkeletalMeshToolsHelper::GetPosedMesh([&VisualMesh](SkeletalMeshToolsHelper::FVertInfo VertInfo, const FVector& PosedPosition)
		{
			VisualMesh.SetVertex(VertInfo.VertID, PosedPosition);
		},
		UnposedMesh, BoneMatrices, NAME_None, MorphTargetWeights);

		FMeshNormals::QuickRecomputeOverlayNormals(VisualMesh);
	},
	bRebuildSpatial);
	
	PreviewMesh->NotifyDeferredEditCompleted(
		UPreviewMesh::ERenderUpdateMode::FastUpdate,
		EMeshRenderAttributeFlags::Positions | EMeshRenderAttributeFlags::VertexNormals,
		bRebuildSpatial);
}

const TArray<FTransform>& UDataflowTemplateTool::GetComponentSpaceBoneTransforms()
{
	if (SkeletalMeshEditorContext.IsValid())
	{
		return SkeletalMeshEditorContext->GetComponentSpaceBoneTransforms(Target);
	}
	return ComponentSpaceTransformsRefPose;
}

#undef LOCTEXT_NAMESPACE
