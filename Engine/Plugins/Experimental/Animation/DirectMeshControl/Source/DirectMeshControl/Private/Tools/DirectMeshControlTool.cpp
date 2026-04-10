// Copyright Epic Games, Inc. All Rights Reserved.


#include "Tools/DirectMeshControlTool.h"

#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "ContextObjectStore.h"
#include "DirectMeshControlComponent.h"
#include "DirectMeshControlUtilities.h"
#include "InteractiveToolManager.h"
#include "IPersonaEditorModeManager.h"
#include "ToolTargetManager.h"
#include "PreviewMesh.h"
#include "ModelingToolTargetUtil.h"
#include "PersonaModule.h"
#include "SkeletalDebugRendering.h"
#include "SkeletalMeshAttributes.h"
#include "SkeletalRenderPublic.h"
#include "ToolSetupUtil.h"
#include "BaseBehaviors/ClickDragBehavior.h"
#include "BaseBehaviors/MouseHoverBehavior.h"
#include "Behaviors/MultiButtonClickDragBehavior.h"
#include "Polygroups/PolygroupSet.h"
#include "Polygroups/PolygroupUtil.h"
#include "Selection/PolygonSelectionMechanic.h"
#include "SkeletalMesh/SkinWeightsPaintTool.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "Util/ColorConstants.h"
#include "Components/SkeletalMeshComponent.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Selection/GeometrySelector.h"
#include "Animation/MeshDeformer.h"
#include "RenderResource.h"
#include "RHI.h"
#include "SkeletalMeshLODRenderDataMeshAdapter.h"
#include "ToolBuilderUtil.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"
#include "TargetInterfaces/SkeletalMeshBackedTarget.h"
#include "DynamicMeshToMeshDescription.h"
#include "MeshDescription.h"
#include "DynamicSubmesh3.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "LODUtilities.h"
#include "OptimusDeformer.h"
#include "OptimusDeformerInstance.h"
#include "OptimusResourceDescription.h"
#include "SkeletalMeshAttributes.h"
#include "StaticToSkeletalMeshConverter.h"
#include "Animation/SkeletalMeshActor.h"
#include "Animation/Skeleton.h"
#include "Components/Viewport.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"

#define LOCTEXT_NAMESPACE "UDirectMeshControlTool"

/**
 * UDirectMeshControlToolBuilder
 */

bool UDirectMeshControlToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	return SceneState.TargetManager->CountSelectedAndTargetable(SceneState, GetTargetRequirements()) == 1;
}

const FToolTargetTypeRequirements& UDirectMeshControlToolBuilder::GetTargetRequirements() const
{
	static const FToolTargetTypeRequirements TypeRequirements(UPrimitiveComponentBackedTarget::StaticClass());
	return TypeRequirements;
}

UInteractiveTool* UDirectMeshControlToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UDirectMeshControlTool* NewTool = NewObject<UDirectMeshControlTool>(SceneState.ToolManager);
	
	UToolTarget* Target = SceneState.TargetManager->BuildFirstSelectedTargetable(SceneState, GetTargetRequirements());
	NewTool->SetTarget(Target);
	NewTool->Init(SceneState);
	
	return NewTool;
}

namespace PolyGroupTool
{
	
void CleanComponent(USceneComponent* Component)
{
	if (Component)
	{
		Component->DetachFromComponent(FDetachmentTransformRules::KeepRelativeTransform);
		Component->UnregisterComponent();
		Component->SetVisibility(false);
		Component->DestroyComponent();
	}		
}

}

/**
 * UDirectMeshControlTool
 */

void UDirectMeshControlTool::Init(const FToolBuilderState& InSceneState)
{
	TargetWorld = InSceneState.World;

	const UContextObjectStore* ContextObjectStore = InSceneState.ToolManager->GetContextObjectStore();
	EditorContext = ContextObjectStore->FindContext<USkeletalMeshEditorContextObjectBase>();
	PersonaModeManagerContext = ContextObjectStore->FindContext<UPersonaEditorModeManagerContext>();
}

void UDirectMeshControlTool::Setup()
{
	Super::Setup();

	ISkeletalMeshBackedTarget* SkeletalMeshBackedTarget = Cast<ISkeletalMeshBackedTarget>(Target); 
	SourceSkeletalMesh = SkeletalMeshBackedTarget ? SkeletalMeshBackedTarget->GetSkeletalMesh() : nullptr;
	if (!SourceSkeletalMesh.Get())
	{
		return;
	}

	FToolBuilderState State; GetToolManager()->GetContextQueriesAPI()->GetCurrentSelectionState(State);
	UActorComponent* ActorComponent = ToolBuilderUtil::FindFirstComponent(State, [&](UActorComponent* Component)
	{
		return IsValid(Component) && Component->IsA<USkeletalMeshComponent>();
	});
	SourceSkeletalMeshComponent = Cast<USkeletalMeshComponent>(ActorComponent);
	if (!SourceSkeletalMeshComponent.Get())
	{
		return;
	}
	
	SourceSkeletalMeshComponent->SetAlwaysUseMeshDeformer(true);
	SourceSkeletalMeshComponent->SetForcedLOD(1);

	SetupProperties();
	SetupPreviewMesh();
	SetupBehaviors();
	SetupPolyGroupSelection();
	
	if (EditorContext.IsValid())
	{
		EditorContext->BindTo(this);
		EditorContext->ToggleBoneManipulation(true);
	}
}

void UDirectMeshControlTool::SetupPreviewMesh()
{
	PreviewMesh = NewObject<UPreviewMesh>(this);
	PreviewMesh->bBuildSpatialDataStructure = true;
	{
		PreviewMesh->CreateInWorld(TargetWorld.Get(), FTransform::Identity);
		if (SourceSkeletalMeshComponent.IsValid())
		{	
			PreviewMesh->GetActor()->AttachToComponent(SourceSkeletalMeshComponent.Get(), FAttachmentTransformRules::KeepWorldTransform);
		}
	}

	FTransform WorldTransform = UE::ToolTarget::GetLocalToWorldTransform(Target);
	PreviewMesh->SetTransform(WorldTransform);

	ToolSetupUtil::ApplyRenderingConfigurationToPreview(PreviewMesh, Target);
	PreviewMesh->SetTangentsMode(EDynamicMeshComponentTangentsMode::AutoCalculated);
	PreviewMesh->ReplaceMesh(UE::ToolTarget::GetDynamicMeshCopy(Target));

	// probably not needed
	PreviewMesh->SetMaterials({UMaterialInstanceDynamic::Create(UE::DMC::GetMaterial(), PreviewMesh->GetActor())});
	const FColor DummyColor(0);
	PreviewMesh->SetTriangleColorFunction([DummyColor](const FDynamicMesh3*, int)
	{
		return DummyColor;
	}, UPreviewMesh::ERenderUpdateMode::FastUpdate);

	// configure secondary render material for selected triangles
	UMaterialInterface* SelectionMaterial = ToolSetupUtil::GetSelectionMaterial(FLinearColor::Yellow, GetToolManager());
	if (SelectionMaterial != nullptr)
	{
		PreviewMesh->SetSecondaryRenderMaterial(SelectionMaterial);
	}

	// FIXME: This setting really belongs on the underlying mesh.
	UDynamicMeshComponent* DynamicMeshComponent = Cast<UDynamicMeshComponent>(PreviewMesh->GetRootComponent());
	DynamicMeshComponent->SetVertexColorSpaceTransformMode(EDynamicMeshVertexColorTransformMode::LinearToSRGB);

	if (SourceSkeletalMesh.IsValid())
	{
		if (Properties->bSubMeshes)
		{
			GenerateDMCSubSkeletalMeshes();
		}
		UpdateVisualization();
	}
	
	PreviewMesh->SetVisible(false);
}

void UDirectMeshControlTool::CleanDMCSubSkeletalMeshes()
{
	for (TWeakObjectPtr<USkeletalMeshComponent>& SubComponent: SubComponents)
	{
		if (SubComponent.IsValid())
		{
			AActor* SubMeshActor = Properties->bAttachToActor ? SubComponent->GetOwner() : nullptr;
			PolyGroupTool::CleanComponent(SubComponent.Get());
			SubComponent = nullptr;
				
			if (SubMeshActor)
			{
				SubMeshActor->Destroy();
				SubMeshActor = nullptr;
			}
		}
	}
	SubComponents.Reset();
}

void UDirectMeshControlTool::GenerateDMCSubSkeletalMeshes()
{
	CleanDMCSubSkeletalMeshes();
	
	using namespace UE::Geometry;

	const FDynamicMesh3* Mesh = PreviewMesh->GetMesh();
	static const FName LayerName("dmc-polygroup");
	
	const FGroupSubMeshes& GroupSubMeshes = UE::DMC::GetSubMeshes(SourceSkeletalMesh.Get(), Mesh, LayerName);

	UOptimusDeformer* MeshDeformer = UE::DMC::GetDeformer();
	
	AActor* SourceSKMActor = SourceSkeletalMeshComponent->GetOwner();

	const TArray<TObjectPtr<USkeletalMesh>>& SubMeshes = GroupSubMeshes.GetSubSkeletalMeshes();
	for (const auto& [GroudID, SubMeshIndex] : GroupSubMeshes.GetGroupIdToSubMesh())
	{
		USkeletalMesh* SubSkeletalMesh = SubMeshes.IsValidIndex(SubMeshIndex) ? SubMeshes[SubMeshIndex].Get() : nullptr;
		if (ensure(SubSkeletalMesh))
		{
			USkeletalMeshComponent* SubSkeletalMeshComponent;
			if (Properties->bAttachToActor)
			{
				AActor* SubMeshActor = PreviewMesh->GetWorld()->SpawnActor<AActor>();
				
				USceneComponent* RootComp = NewObject<USceneComponent>(SubMeshActor);
				RootComp->RegisterComponent();
				SubMeshActor->SetRootComponent(RootComp);
				
				//SubSkeletalMeshComponent = NewObject<USkeletalMeshComponent>(SubMeshActor);
				SubSkeletalMeshComponent = NewObject<UDirectMeshControlComponent>(SubMeshActor);
	
				SubSkeletalMeshComponent->SetSkeletalMesh(SubSkeletalMesh);
				SubSkeletalMeshComponent->RegisterComponent();
				SubSkeletalMeshComponent->AttachToComponent(RootComp, FAttachmentTransformRules::KeepWorldTransform);
				
				SubMeshActor->AttachToActor(SourceSKMActor, FAttachmentTransformRules::KeepWorldTransform);
				
				if (UE::DMC::UseMaterialHover())
				{
					UMaterialInstanceDynamic* MaterialInstance = UMaterialInstanceDynamic::Create(UE::DMC::GetMaterial(), SubMeshActor);
					MaterialInstance->SetScalarParameterValue(TEXT("Hovered"), 1.f);
					SubSkeletalMeshComponent->SetMaterial(0, MaterialInstance);
				}
			}
			else
			{
				//SubSkeletalMeshComponent = NewObject<USkeletalMeshComponent>(SourceSKMActor);
				SubSkeletalMeshComponent = NewObject<UDirectMeshControlComponent>(SourceSKMActor);
				SubSkeletalMeshComponent->SetSkeletalMesh(SubSkeletalMesh);
				SubSkeletalMeshComponent->AttachToComponent(SourceSkeletalMeshComponent.Get(), FAttachmentTransformRules::KeepWorldTransform);
				SubSkeletalMeshComponent->RegisterComponent();
			}

			SubSkeletalMeshComponent->SetMeshDeformer(MeshDeformer);
			if (!UE::DMC::UseMaterialHover())
			{
				UOptimusDeformerInstance* MeshDeformerInstance = Cast<UOptimusDeformerInstance>(SubSkeletalMeshComponent->GetMeshDeformerInstance());
				if (ensure(MeshDeformerInstance))
				{
					FColor Color = LinearColors::SelectFColor(GroudID);
					Color.A = 255.f;
					ensure(MeshDeformerInstance->SetLinearColorVariable(UE::DMC::GetColorVarName(), FLinearColor(Color)));
				}
			}
			
			SubSkeletalMeshComponent->SetRelativeLocation(Properties->OffsetSub);
			const int32 Index = SubComponents.Add(SubSkeletalMeshComponent);
			PolyGroupToSubMesh.Emplace(GroudID, Index);
		}
	}
}

void UDirectMeshControlTool::SetupProperties()
{
	ToolPropertyObjects.Add(this);
	
	Properties = NewObject<UDirectMeshControlProperties>(this);
	Properties->Initialize(this);
	Properties->RestoreProperties(this);
	AddToolPropertySource(Properties);

	Properties->WatchProperty(Properties->Alpha, [this](float) { UpdateVisualization(); });
	Properties->WatchProperty(Properties->Offset, [this](FVector InOffset)
	{
		FTransform Transform = PreviewMesh->GetTransform();
		Transform.SetLocation(InOffset);
		PreviewMesh->SetTransform(Transform);
	});

	Properties->WatchProperty(Properties->OffsetSub, [this](FVector InOffset)
	{
		for (TWeakObjectPtr<USkeletalMeshComponent>& SubComponent: SubComponents)
		{
			if (SubComponent.IsValid())
			{
				SubComponent->SetRelativeLocation(InOffset);
			}
		}
	});
	
	Properties->WatchProperty(Properties->Action, [this](EDMCAction)
	{
		if (IPersonaEditorModeManager* ModeManager = PersonaModeManagerContext.IsValid() ? PersonaModeManagerContext->GetPersonaEditorModeManager() : nullptr)
		{
			if (Properties->Action == EDMCAction::None || Properties->Action == EDMCAction::Pose)
			{
				ModeManager->ActivateMode(FPersonaEditModes::SkeletonSelection);	
			}
			else
			{
				ModeManager->DeactivateMode(FPersonaEditModes::SkeletonSelection);	
			}
		}
		
		PreviewMesh->FastNotifySecondaryTrianglesChanged();
		UpdateVisualization();
	});
	
	Properties->WatchProperty(Properties->bSubMeshes, [this](bool bNewValue)
	{
		if (PreviewMesh)
		{	
			if (bNewValue)
			{
				GenerateDMCSubSkeletalMeshes();
			}
			else
			{
				CleanDMCSubSkeletalMeshes();
			}
		}
	});
}

void UDirectMeshControlTool::SetupBehaviors()
{
	static constexpr int PRE_INDIRECT_GIZMO_PRIORITY = FInputCapturePriority::DEFAULT_GIZMO_PRIORITY-2;
	
	// Add middle mouse input behavior for indirect manipulation
	ULocalClickDragInputBehavior* MiddleClickDragBehavior = NewObject<ULocalClickDragInputBehavior>(this);
	MiddleClickDragBehavior->Initialize();
	MiddleClickDragBehavior->SetDefaultPriority(PRE_INDIRECT_GIZMO_PRIORITY);
	MiddleClickDragBehavior->SetUseMiddleMouseButton();

	MiddleClickDragBehavior->CanBeginClickDragFunc = [this](const FInputDeviceRay& InRay)
	{
		if (Properties->Action == EDMCAction::Pose)
		{
			if (CurrentBone == INDEX_NONE)
			{
				const int32 HoveredPolyGroup = GetHoveredPolyGroup(InRay);
				if (HoveredPolyGroup != CurrentPolyGroup)
				{
					CurrentPolyGroup = HoveredPolyGroup;
					UpdateVisualization();
				}

				const int32* BoneFromPolyGroup = CurrentPolyGroup != INDEX_NONE ? PolyGroupToBone.Find(CurrentPolyGroup) : nullptr;
				CurrentBone = BoneFromPolyGroup ? *BoneFromPolyGroup : INDEX_NONE;
			}

			if (CurrentBone != INDEX_NONE)
			{
				if (SourceSkeletalMesh.IsValid())
				{
					bRebuild = true;
					const FReferenceSkeleton& ReferenceSkeleton = SourceSkeletalMesh->GetRefSkeleton();
					GetNotifier()->Notify({ReferenceSkeleton.GetBoneName(CurrentBone)}, ESkeletalMeshNotifyType::BonesSelected);
				}
			}
			else
			{
				GetNotifier()->Notify({}, ESkeletalMeshNotifyType::BonesSelected);
			}
		}
		
		static const FInputRayHit InvalidRayHit;
		return InvalidRayHit;
	};
	AddInputBehavior(MiddleClickDragBehavior);

	// Add left/right mouse input behavior for indirect manipulation
	UMultiButtonClickDragBehavior* MultiIndirectClickDragBehavior = NewObject<UMultiButtonClickDragBehavior>(this);
	MultiIndirectClickDragBehavior->Initialize();
	MultiIndirectClickDragBehavior->SetDefaultPriority(PRE_INDIRECT_GIZMO_PRIORITY);
	MultiIndirectClickDragBehavior->EnableButton(EKeys::LeftMouseButton);
	MultiIndirectClickDragBehavior->EnableButton(EKeys::MiddleMouseButton);
	MultiIndirectClickDragBehavior->EnableButton(EKeys::RightMouseButton);
	MultiIndirectClickDragBehavior->ModifierCheckFunc = FInputDeviceState::IsCtrlKeyDown;
	MultiIndirectClickDragBehavior->CanBeginClickDragFunc = [this](const FInputDeviceRay& InRay)
	{
		if (Properties->Action == EDMCAction::Pose)
		{
			if (CurrentBone == INDEX_NONE)
			{
				const int32 HoveredPolyGroup = GetHoveredPolyGroup(InRay);
				if (HoveredPolyGroup != CurrentPolyGroup)
				{
					CurrentPolyGroup = HoveredPolyGroup;
					UpdateVisualization();
				}

				const int32* BoneFromPolyGroup = CurrentPolyGroup != INDEX_NONE ? PolyGroupToBone.Find(CurrentPolyGroup) : nullptr;
				CurrentBone = BoneFromPolyGroup ? *BoneFromPolyGroup : INDEX_NONE;
			}

			if (CurrentBone != INDEX_NONE)
			{
				if (SourceSkeletalMesh.IsValid())
				{
					bRebuild = true;
					const FReferenceSkeleton& ReferenceSkeleton = SourceSkeletalMesh->GetRefSkeleton();
					GetNotifier()->Notify({ReferenceSkeleton.GetBoneName(CurrentBone)}, ESkeletalMeshNotifyType::BonesSelected);
				}
			}
			else
			{
				GetNotifier()->Notify({}, ESkeletalMeshNotifyType::BonesSelected);
			}
		}
		
		static const FInputRayHit InvalidRayHit;
		return InvalidRayHit;
	};
	AddInputBehavior(MultiIndirectClickDragBehavior);

	// Add hover behavior
	UMouseHoverBehavior* HoverBehavior = NewObject<UMouseHoverBehavior>(this);	
	HoverBehavior->Initialize(this);
	HoverBehavior->SetDefaultPriority(PRE_INDIRECT_GIZMO_PRIORITY);
	AddInputBehavior(HoverBehavior, this);
}

void UDirectMeshControlTool::SetupPolyGroupSelection()
{
	using namespace UE::Geometry;
	
	if (!PreviewMesh)
	{
		return;
	}
	
	// set up vertex selection mechanic
	SelectionMechanic = NewObject<UPolygonSelectionMechanic>(this);
	SelectionMechanic->Setup(this);
	SelectionMechanic->SetIsEnabled(false);
	// the property is disabled and managed thru customization
	SetToolPropertySourceEnabled(SelectionMechanic->Properties, false);
	SelectionMechanic->SetSelectionDragToolUpdateType(ESelectionDragToolUpdateType::OnRelease);
	SelectionMechanic->Properties->bDisplayPolygroupReliantControls = false;

	SelectionMechanic->Properties->bSelectVertices = false;
	SelectionMechanic->Properties->bSelectEdges = false;
	SelectionMechanic->Properties->bSelectFaces = true;
	SelectionMechanic->SetShowSelectableCorners(false);

	// adjust selection rendering for this context
	SelectionMechanic->PolyEdgesRenderer.PointColor = FLinearColor(0.78f, 0.f, 0.78f);
	SelectionMechanic->PolyEdgesRenderer.PointSize = 5.0f;
	SelectionMechanic->PolyEdgesRenderer.DepthBias = 0.01f;
	
	SelectionMechanic->HilightRenderer.PointColor = FLinearColor::Red;
	SelectionMechanic->HilightRenderer.PointSize = 10.0f;
	
	SelectionMechanic->SelectionRenderer.LineThickness = 0.0f;
	SelectionMechanic->SelectionRenderer.DepthBias = 0.01f;
	SelectionMechanic->SelectionRenderer.PointColor = FLinearColor::Yellow;
	SelectionMechanic->SelectionRenderer.PointSize = 5.0f;
	SelectionMechanic->SetShowEdges(false);

	const FDynamicMesh3* Mesh = PreviewMesh->GetMesh();
	static const FName LayerName("dmc-polygroup");
	const FDynamicMeshTriangleLabelAttribute* LabelsLayer = FindTriangleLabelLayerByName(*Mesh, LayerName);
	if (ensure(LabelsLayer))
	{
		TMap<FName, int32> BoneToID;
		PolygroupAttrib = MakeUnique<FDynamicMeshPolygroupAttribute>(const_cast<FDynamicMesh3*>(Mesh));
		
		for (int32 Index = 0; Index < Mesh->TriangleCount(); Index++)
		{
			const FName BoneName = LabelsLayer->GetValue(Index);
			if (int32* GroupID = BoneToID.Find(BoneName))
			{
				PolygroupAttrib->SetValue(Index, *GroupID);	
			}
			else
			{
				PolygroupAttrib->SetValue(Index, BoneToID.Num());
				BoneToID.Emplace(BoneName, BoneToID.Num());
			}
		}
		
		const FReferenceSkeleton& ReferenceSkeleton = SourceSkeletalMesh->GetRefSkeleton();
		for (const auto& [BoneName, GroupID]: BoneToID)
		{
			PolyGroupToBone.Emplace(GroupID, ReferenceSkeleton.FindBoneIndex(BoneName));
		}
	}

	// initialize the polygon selection mechanic
	PreviewMesh->ProcessMesh([this](const FDynamicMesh3& Mesh)
	{
		Topology = MakeUnique<FGroupTopology>(&Mesh, PolygroupAttrib.Get(), true);
		ActiveGroupSet = PolygroupAttrib.IsValid() ? MakeUnique<FPolygroupSet>(&Mesh, PolygroupAttrib.Get()) : MakeUnique<FPolygroupSet>(&Mesh);
		MeshSpatial = MakeShared<FDynamicMeshAABBTree3>();
		MeshSpatial->SetMesh(&Mesh);
		SelectionMechanic->Initialize(&Mesh, FTransform::Identity, TargetWorld.Get(), Topology.Get(), [this]() { return &GetSpatial(); });
	});

	// triangles rendering
	PreviewMesh->EnableSecondaryTriangleBuffers([this](const FDynamicMesh3* Mesh, int32 TriangleID)
	{
		return Properties->Action == EDMCAction::Select &&
				SelectionMechanic->Properties->bSelectFaces &&
				SelectionMechanic->GetActiveSelection().IsSelectedTriangle(Mesh, Topology.Get(), TriangleID);
	});
	SelectionMechanic->OnSelectionChanged.AddWeakLambda(this, [this]()
	{
		PreviewMesh->FastNotifySecondaryTrianglesChanged();
	});
	SelectionMechanic->OnFaceSelectionPreviewChanged.AddWeakLambda(this, [this]()
	{
		PreviewMesh->FastNotifySecondaryTrianglesChanged();
	});
}

void UDirectMeshControlTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (ShutdownType == EToolShutdownType::Accept)
	{
		// TBD
	}
	
	const bool bDetachActor = Properties->bAttachToActor;
	
	
	Super::Shutdown(ShutdownType);
	
	if (SelectionMechanic)
    {
    	SelectionMechanic->Shutdown();
    	SelectionMechanic = nullptr;
    }
	
	// remove preview mesh
	if (PreviewMesh != nullptr)
	{
		PreviewMesh->SetVisible(false);
		PreviewMesh->Disconnect();
		PreviewMesh = nullptr;
	}

	{
		CleanDMCSubSkeletalMeshes();
	}

	// save properties	
	Properties->SaveProperties(this);
	
	if (EditorContext.IsValid())
	{
		EditorContext->ShowSkeleton();
		EditorContext->UnbindFrom(this);
	}
}

void UDirectMeshControlTool::RegisterActions(FInteractiveToolActionSet& InOutActionSet)
{
	Super::RegisterActions(InOutActionSet);
}

void UDirectMeshControlTool::OnClickPress(const FInputDeviceRay& InRay)
{
}

void UDirectMeshControlTool::OnClickDrag(const FInputDeviceRay& InDragPos)
{
}

void UDirectMeshControlTool::OnClickRelease(const FInputDeviceRay& InReleasePos)
{
}

void UDirectMeshControlTool::OnTerminateDragSequence()
{}

int32 UDirectMeshControlTool::GetHoveredPolyGroup(const FInputDeviceRay& InRay) const
{
	if (PreviewMesh)
	{
		if (Properties && Properties->bHitProxy)
		{
			if (LastScreenPosition != InRay.ScreenPosition)
			{
				LastScreenPosition = InRay.ScreenPosition;
				LastHit = INDEX_NONE;
			
				FViewport* Viewport = GetToolManager()->GetContextQueriesAPI()->GetFocusedViewport();
				HHitProxy* HitProxy = Viewport ? Viewport->GetHitProxy(InRay.ScreenPosition[0], InRay.ScreenPosition[1]) : nullptr;
			
				if (const HActor* ActorProxy = HitProxyCast<HActor>(HitProxy))
				{
					if (const UPrimitiveComponent* PrimitiveComponent = ActorProxy->PrimComponent)
					{
						for (const auto&[GroupId, SubMeshIndex]: PolyGroupToSubMesh)
						{
							USkeletalMeshComponent* SkeletalMeshComponent =
								SubComponents.IsValidIndex(SubMeshIndex) ? SubComponents[SubMeshIndex].Get() : nullptr;
							if (SkeletalMeshComponent && SkeletalMeshComponent == PrimitiveComponent)
							{
								LastHit = GroupId; 
								break;
							}
						}
					}
				}
				
				return LastHit;
			}
			
			return LastHit;
		}

		FHitResult Hit;
		const FRay& WorldRay = InRay.WorldRay;
		
		PreviewMesh->SetVisible(true);
		if (PreviewMesh->FindRayIntersection(WorldRay, Hit))
		{
			PreviewMesh->SetVisible(false);
			return ActiveGroupSet->GetGroup(Hit.FaceIndex);
		}
		PreviewMesh->SetVisible(false);
	}
	return INDEX_NONE;
}

FInputRayHit UDirectMeshControlTool::BeginHoverSequenceHitTest(const FInputDeviceRay& InRay)
{
	if (bRebuild)
	{
		const bool bRebuildSpatial = Properties->Action == EDMCAction::Pose;
		PreviewMesh->NotifyDeferredEditCompleted(UPreviewMesh::ERenderUpdateMode::FastUpdate, EMeshRenderAttributeFlags::Positions, bRebuildSpatial);
		bRebuild = false;
	}
	
	static const FInputRayHit InvalidRayHit;
	if (Properties->Action != EDMCAction::Pose)
	{
		return InvalidRayHit;
	}

	const int32 PolyGroup = GetHoveredPolyGroup(InRay);
	if (PolyGroup == INDEX_NONE)
	{
		if (PolyGroup != CurrentPolyGroup)
		{
			CurrentPolyGroup = PolyGroup;
			UpdateVisualization();
		}
		CurrentBone = INDEX_NONE;
		GetNotifier()->Notify({}, ESkeletalMeshNotifyType::BonesSelected);
		
		return InvalidRayHit;
	}

	const int32* BoneIndex = PolyGroupToBone.Find(PolyGroup);
	if (!BoneIndex)
	{
		return InvalidRayHit;
	}
	
	FInputRayHit RayHit;
	RayHit.bHit = true;
	return RayHit;
}

void UDirectMeshControlTool::OnBeginHover(const FInputDeviceRay& InRay)
{
	CurrentPolyGroup = INDEX_NONE;
	CurrentBone = INDEX_NONE;
	
	if (Properties->Action == EDMCAction::Pose)
	{
		GetNotifier()->Notify({}, ESkeletalMeshNotifyType::BonesSelected);
		UpdateVisualization();
	}
}

bool UDirectMeshControlTool::OnUpdateHover(const FInputDeviceRay& InRay)
{
	if (Properties->Action != EDMCAction::Pose)
	{
		return false;
	}
	
	const int32 HoveredPolyGroup = GetHoveredPolyGroup(InRay);
	if (HoveredPolyGroup != CurrentPolyGroup)
	{
		CurrentPolyGroup = HoveredPolyGroup;
		UpdateVisualization();
	}

	const int32* BoneFromPolyGroup = CurrentPolyGroup != INDEX_NONE ? PolyGroupToBone.Find(CurrentPolyGroup) : nullptr;
	const int32 BoneIndex = BoneFromPolyGroup ? *BoneFromPolyGroup : INDEX_NONE;
	if (BoneIndex != CurrentBone)
	{
		CurrentBone = BoneIndex;
		// if (CurrentBone != INDEX_NONE)
		// {
		// 	const FReferenceSkeleton& ReferenceSkeleton = WeakMesh->GetRefSkeleton();
		// 	GetNotifier()->Notify({ReferenceSkeleton.GetBoneName(CurrentBone)}, ESkeletalMeshNotifyType::BonesSelected);
		// }
		// else
		{
			GetNotifier()->Notify({}, ESkeletalMeshNotifyType::BonesSelected);
		}
	}
	
	return CurrentPolyGroup != INDEX_NONE;
}

void UDirectMeshControlTool::OnEndHover()
{}

void UDirectMeshControlTool::OnTick(float DeltaTime)
{
	if (SelectionMechanic)
	{
		SelectionMechanic->SetIsEnabled(Properties->Action == EDMCAction::Select);
		SelectionMechanic->Tick(DeltaTime);
	}
}

FInputRayHit UDirectMeshControlTool::CanBeginClickDragSequence(const FInputDeviceRay& InRay)
{
	ensure(false);
	static const FInputRayHit InvalidRayHit;
	return InvalidRayHit;
}

void UDirectMeshControlTool::HandleSkeletalMeshModified(const TArray<FName>& InBoneNames, const ESkeletalMeshNotifyType InNotifyType)
{
	if (GetNotifier()->Notifying())
	{
		return;
	}

	switch (InNotifyType)
	{
		case ESkeletalMeshNotifyType::BonesAdded:
			Selection = InBoneNames;
			break;
		case ESkeletalMeshNotifyType::BonesRemoved:
			Selection.RemoveAll([&InBoneNames](const FName& BoneName)
			{
				return InBoneNames.Contains(BoneName);
			});
			break;
		case ESkeletalMeshNotifyType::BonesMoved:
			break;
		case ESkeletalMeshNotifyType::BonesSelected:
			Selection.Reset();
			Selection = InBoneNames;
			break;
		case ESkeletalMeshNotifyType::BonesRenamed:
			Selection = InBoneNames;
			break;
		case ESkeletalMeshNotifyType::HierarchyChanged:
			break;
		default:
			break;
	}
}

void UDirectMeshControlTool::DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI)
{
	Super::DrawHUD(Canvas, RenderAPI);

	if (SelectionMechanic && Properties->Action == EDMCAction::Select)
	{
		SelectionMechanic->DrawHUD(Canvas, RenderAPI);
	}
}

void UDirectMeshControlTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	if (SelectionMechanic && Properties->Action == EDMCAction::Select)
	{
		SelectionMechanic->Render(RenderAPI);
	}
}

void UDirectMeshControlTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	Super::OnPropertyModified(PropertySet, Property);
}

FBox UDirectMeshControlTool::GetWorldSpaceFocusBox()
{
	return USingleSelectionTool::GetWorldSpaceFocusBox();
}

FName UDirectMeshControlTool::GetCurrentBone() const
{
	return Selection.IsEmpty() ? NAME_None : Selection.Last(); 
}

TArray<int32> UDirectMeshControlTool::GetSelectedBoneIndexes() const
{
	TArray<int32> Indexes;

	if (SourceSkeletalMesh.IsValid())
	{
		const FReferenceSkeleton& ReferenceSkeleton = SourceSkeletalMesh->GetRefSkeleton();
		Algo::Transform(Selection, Indexes, [&](const FName& BoneName)
		{
			return ReferenceSkeleton.FindRawBoneIndex(BoneName);
		});
	}
	
	return Indexes;
}

FDynamicMeshAABBTree3& UDirectMeshControlTool::GetSpatial()
{
	if (bSpatialDirty)
	{
		MeshSpatial->Build();
		bSpatialDirty = false;
	}
	return *MeshSpatial;
}

void UDirectMeshControlTool::UpdateVisualization()
{
	if (!PreviewMesh)
	{
		return;
	}

	// {
	// 	TSet<int> Triangles;
	// 	if (ActiveGroupSet)
	// 	{
	// 		PreviewMesh->SetTriangleColorFunction([this, &Triangles](const FDynamicMesh3* Mesh, int TriangleID)
	// 	   {
	// 		   const int32 GroupId = ActiveGroupSet->GetGroup(TriangleID);
	// 		   FColor Color = UE::Geometry::LinearColors::SelectFColor(GroupId);
	//
	// 		   // const int32* BoneIndex = PolyGroupToBone.Find(GroupId);
	// 		   // if (BoneIndex)
	// 		   // {
	// 		   // 	FLinearColor BoneColor = SkeletalDebugRendering::GetSemiRandomColorForBone(*BoneIndex);
	// 		   // 	Color = BoneColor.ToFColor(false);
	// 		   // }
	// 		
	// 		   Color.A = (uint8)(0.5f + Properties->Alpha * 255.f);
	// 		
	// 		   if (Properties->Action == EDMCAction::Pose)
	// 		   {
	// 			   if (/*!BoneIndex || */GroupId != CurrentPolyGroup)
	// 			   {
	// 				   Color.A = 0;
	// 			   }
	// 		   }
	// 		   return Color;
	// 	   }, 
	// 	   UPreviewMesh::ERenderUpdateMode::FastUpdate);
	// 	}
	// }

	{
		
		
		const bool bPosing = Properties->Action == EDMCAction::Pose;
		const float Alpha = Properties->Alpha;
		for (const auto&[GroupId, SubMeshIndex]: PolyGroupToSubMesh)
		{
			if (SubComponents.IsValidIndex(SubMeshIndex) && SubComponents[SubMeshIndex].IsValid())
			{
				USkeletalMeshComponent* SkeletalMeshComponent = SubComponents[SubMeshIndex].Get();
				UOptimusDeformerInstance* MeshDeformerInstance = Cast<UOptimusDeformerInstance>(SkeletalMeshComponent->GetMeshDeformerInstance());
				if (ensure(MeshDeformerInstance))
				{
					const bool bCurrentGroup = GroupId == CurrentPolyGroup;
					if (!UE::DMC::UseMaterialHover())
					{
						FColor Color = UE::Geometry::LinearColors::SelectFColor(GroupId);
						Color.A = bPosing && !bCurrentGroup ? 0 : static_cast<uint8>(0.5f + Alpha * 255.f);
						MeshDeformerInstance->SetLinearColorVariable(UE::DMC::GetColorVarName(), FLinearColor(Color));
					}
					else
					{
						if (UMaterialInstanceDynamic* MaterialInstance = Cast<UMaterialInstanceDynamic>(SkeletalMeshComponent->GetMaterial(0)))
						{
							MaterialInstance->SetScalarParameterValue(TEXT("Hovered"), bPosing && !bCurrentGroup ? 0.f : Alpha);
						}
					}
				}
			}
		}
	}
}

void UDirectMeshControlProperties::Initialize(UDirectMeshControlTool* InParentTool)
{
	ParentTool = InParentTool;
}

void UDirectMeshControlProperties::Assign()
{
	if (!ParentTool.IsValid() || !ParentTool->SourceSkeletalMesh.IsValid() || !ParentTool->PreviewMesh || !ParentTool->SelectionMechanic)
	{
		return;
	}

	const FReferenceSkeleton& RefSkeleton = ParentTool->SourceSkeletalMesh->GetRefSkeleton();
	const int32 FindRawBoneIndex = RefSkeleton.FindRawBoneIndex(ParentTool->GetCurrentBone());

	const TSet<int32> GroupIDs = ParentTool->SelectionMechanic->GetActiveSelection().SelectedGroupIDs;
	for (int32 GroupId: GroupIDs)
	{
		ParentTool->PolyGroupToBone.FindOrAdd(GroupId) = FindRawBoneIndex;
	}

	ParentTool->GetNotifier()->Notify({}, ESkeletalMeshNotifyType::BonesSelected);
	ParentTool->SelectionMechanic->ClearSelection();
	ParentTool->UpdateVisualization();
	ParentTool->PreviewMesh->FastNotifySecondaryTrianglesChanged();
}

void UDirectMeshControlProperties::DefaultAssign()
{

}

#undef LOCTEXT_NAMESPACE