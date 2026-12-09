// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MetaHumanConformFromCustomMeshInteractiveTool.h"
#include "StructUtils/StructView.h"

#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextObjectStore.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "InteractiveToolManager.h"
#include "InteractiveToolsContext.h"
#include "MetaHumanLandmarkTrackingEditTool.h"
#include "MetaHumanRigEvaluatedState.h"
#include "MetaHumanSkeletalMeshEditTool.h"
#include "ToolContextInterfaces.h"
#include "Tools/CharacterEditToolRegistry.h"
#include "Tools/MetaHumanConformPreview.h"
#include "Tools/MetaHumanConformTargetPreviewMaterialConfig.h"
#include "Tools/MetaHumanConformTargetScene.h"
#include "Tools/MetaHumanCustomMeshContourMechanic.h"
#include "Tools/MaterialEditing/CharacterMaterialEditTool.h"
#include "Widgets/SWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanConformFromCustomMeshInteractiveTool)

#define LOCTEXT_NAMESPACE "MetaHumanConformFromCustomMeshInteractiveTool"

bool UMetaHumanConformFromCustomMeshInteractiveToolBuilder::CanBuildToolWithReason(const FToolBuilderState& SceneState, FText& OutReason) const
{
	const UCharacterEditToolRegistry* Registry =
		SceneState.ToolManager ? SceneState.ToolManager->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>() : nullptr;
	const UMetaHumanSkeletalMeshEditTool* Host = Registry ? Registry->Find<UMetaHumanSkeletalMeshEditTool>(ToolName) : nullptr;
	const IToolsContextQueriesAPI* Queries = SceneState.ToolManager ? SceneState.ToolManager->GetContextQueriesAPI() : nullptr;
	if (!Host || !IsValid(Host->GetAttachedTargets().FaceMesh))
	{
		OutReason = LOCTEXT("NoHead", "Open a character with an editable head mesh to use From Custom Mesh.");
		return false;
	}
	if (!Queries || !IsValid(Queries->GetCurrentEditingWorld()))
	{
		OutReason = LOCTEXT("NoWorld", "The character preview scene is not available.");
		return false;
	}
	OutReason = FText::GetEmpty();
	return true;
}

bool UMetaHumanConformFromCustomMeshInteractiveToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	FText Reason;
	return CanBuildToolWithReason(SceneState, Reason);
}

UInteractiveTool* UMetaHumanConformFromCustomMeshInteractiveToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UMetaHumanConformFromCustomMeshInteractiveTool* Tool = NewObject<UMetaHumanConformFromCustomMeshInteractiveTool>(SceneState.ToolManager);
	Tool->ToolName = ToolName;
	Tool->DisplayName = DisplayName;
	Tool->TargetPreviewMaterialConfig = TargetPreviewMaterialConfig;
	Tool->PreviewMaterialToolName = PreviewMaterialToolName;
	Tool->LandmarkTrackingToolName = LandmarkTrackingToolName;
	Tool->GrayAppearanceName = GrayAppearanceName;
	return Tool;
}

void UMetaHumanConformFromCustomMeshInteractiveTool::Setup()
{
	Super::Setup();
	bShuttingDown = false;
	bHostUnavailable = false;
	StartupError = FText::GetEmpty();
	SetToolDisplayName(DisplayName);
	UCharacterMaterialEditTool* PreviewMaterialTool = nullptr;
	if (const UCharacterEditToolRegistry* Registry = GetToolManager()->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>())
	{
		EditTool = Registry->Find<UMetaHumanSkeletalMeshEditTool>(ToolName);
		LandmarkTrackingTool = Registry->Find<UMetaHumanLandmarkTrackingEditTool>(LandmarkTrackingToolName);
		PreviewMaterialTool = Registry->Find<UCharacterMaterialEditTool>(PreviewMaterialToolName);
	}
	Properties = NewObject<UMetaHumanConformFromCustomMeshInteractiveToolProperties>(this);
	Properties->RestoreProperties(this);
	AddToolPropertySource(Properties);
	if (!GetHeadMesh() || !GetPreviewWorld())
	{
		bHostUnavailable = true;
		StartupError = LOCTEXT("StartupFailed", "The editable head or preview scene is no longer available. Reopen the character to continue.");
		GetToolManager()->DisplayMessage(StartupError, EToolMessageLevel::UserError);
		return;
	}
	Preview = NewObject<UMetaHumanConformPreview>(this);
	Preview->Initialize(GetPreviewWorld(), GetToolManager()->GetContextObjectStore(), Properties, PreviewMaterialTool, GrayAppearanceName,
		FSimpleDelegate::CreateWeakLambda(this, [this]() { OnPropertyModifiedDirectlyByTool.Broadcast(Properties); }));
	Preview->OnTargetRemoving.AddWeakLambda(this,
		[this](FName Slot)
		{
			if (Slot == TEXT("Head") && (ActiveTargetKey.IsValid() || GetTargetScene()->GetNumTargetMeshes() > 0))
			{
				ReleaseTarget();
				OnTargetChanged.Broadcast();
			}
		});
	Preview->PrepareTarget.BindWeakLambda(this,
		[this](FName Slot, UObject* Asset)
		{
			if (bShuttingDown || bHostUnavailable || !Properties || Slot != TEXT("Head") || FSoftObjectPath(Asset) != Properties->HeadMesh.ToSoftObjectPath())
			{
				return false;
			}
			ReleaseTarget();
			return true;
		});
	Preview->OnTargetInstalled.AddWeakLambda(this,
		[this](FName Slot, UObject* Asset)
		{
			if (GetTargetScene()->GetNumTargetMeshes() > 0)
			{
				ActiveTargetKey.AssetPath = FSoftObjectPath(Asset);
			}
			OnTargetChanged.Broadcast();
		});
	UMetaHumanSkeletalMeshEditTool* Host = EditTool.Get();
	FaceMeshUpdatedHandle = Host->OnFaceMeshUpdated.AddUObject(this, &ThisClass::HandleHeadMeshUpdated);
	FaceStateChangedHandle = Host->OnFaceStateChanged.AddUObject(this, &ThisClass::HandleEditStateChanged);
	CommittedHandle = Host->OnCommitted.AddUObject(this, &ThisClass::HandleEditStateCommitted);
	TargetsInvalidatedHandle = Host->OnTargetsInvalidated.AddUObject(this, &ThisClass::HandleHostTargetsInvalidated);
	SetupMechanics();
	UpdateTargetSelection();
}

void UMetaHumanConformFromCustomMeshInteractiveTool::CancelActiveInteraction()
{
	// Consumers terminate ITF capture before resources disappear. Cancel only this host's interaction.
	TGuardValue<bool> CancellingGuard(bCancellingInteraction, true);
	OnTargetChanging.Broadcast();
	if (UInteractiveToolsContext* Context = GetTypedOuter<UInteractiveToolsContext>(); Context && Context->InputRouter)
	{
		Context->InputRouter->ForceTerminateSource(this);
	}
	if (EditTool.IsValid())
	{
		EditTool->CancelInteraction();
	}
}

void UMetaHumanConformFromCustomMeshInteractiveTool::ReleaseTarget()
{
	CancelActiveInteraction();
	if (GetTargetScene())
	{
		GetTargetScene()->ClearTargetMeshes();
	}
	ActiveTargetKey = {};
}

void UMetaHumanConformFromCustomMeshInteractiveTool::UpdateTargetSelection()
{
	if (!Preview || !Properties || bHostUnavailable || bShuttingDown)
	{
		return;
	}
	ReleaseTarget();
	OnTargetChanged.Broadcast();
	// A repeated selection still rebuilds after the old scene was cleared.
	Preview->SetSelections({});
	TArray<FMetaHumanTargetPreviewSelection> Selections;
	if (!Properties->HeadMesh.IsNull())
	{
		Selections.Add({ TEXT("Head"), Properties->HeadMesh.ToSoftObjectPath(),
			TargetPreviewMaterialConfig ? TargetPreviewMaterialConfig->FindMaterialPath(TEXT("Head")) : FSoftObjectPath() });
	}
	Preview->SetSelections(MoveTemp(Selections));
}

void UMetaHumanConformFromCustomMeshInteractiveTool::Shutdown(EToolShutdownType ShutdownType)
{
	bShuttingDown = true;
	if (Preview)
	{
		Preview->StopLoading();
	}
	ReleaseTarget();
	ShutdownMechanics();
	if (UMetaHumanSkeletalMeshEditTool* Host = EditTool.Get())
	{
		Host->OnFaceMeshUpdated.Remove(FaceMeshUpdatedHandle);
		Host->OnFaceStateChanged.Remove(FaceStateChangedHandle);
		Host->OnCommitted.Remove(CommittedHandle);
		Host->OnTargetsInvalidated.Remove(TargetsInvalidatedHandle);
	}
	if (Properties)
	{
		Properties->SaveProperties(this);
	}
	Properties = nullptr;
	if (Preview)
	{
		Preview->Shutdown();
		Preview = nullptr;
	}
	EditTool.Reset();
	LandmarkTrackingTool.Reset();
	OnTargetChanging.Clear();
	OnTargetChanged.Clear();
	OnTargetPlacementChanged.Clear();
	OnHeadMeshUpdated.Clear();
	OnEditStateChanged.Clear();
	OnEditStateCommitted.Clear();
	OnContourMechanicChanged.Clear();
	Super::Shutdown(ShutdownType);
}

void UMetaHumanConformFromCustomMeshInteractiveTool::OnTick(float DeltaTime)
{
	Super::OnTick(DeltaTime);
	if (bShuttingDown)
	{
		return;
	}
	if (bHostUnavailable)
	{
		return;
	}
	if (Preview && (!GetHeadMesh() || !GetPreviewWorld()))
	{
		bHostUnavailable = true;
		Preview->Cancel();
		ReleaseTarget();
		OnTargetChanged.Broadcast();
		StartupError = LOCTEXT("HostLost", "The editable head or preview scene is no longer available. Close this tool and reopen the character.");
		return;
	}
	if (Preview)
	{
		Preview->Tick();
	}
	TickMechanics(DeltaTime);
}

void UMetaHumanConformFromCustomMeshInteractiveTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	Super::Render(RenderAPI);
	if (!bShuttingDown && !bHostUnavailable)
	{
		RenderMechanics(RenderAPI);
	}
}

void UMetaHumanConformFromCustomMeshInteractiveTool::DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI)
{
	Super::DrawHUD(Canvas, RenderAPI);
	if (!bShuttingDown && !bHostUnavailable)
	{
		DrawHUDMechanics(Canvas, RenderAPI);
	}
}

void UMetaHumanConformFromCustomMeshInteractiveTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	Super::OnPropertyModified(PropertySet, Property);
	if (PropertySet != Properties || !Property || bShuttingDown)
	{
		return;
	}
	const FName Name = Property->GetFName();
	if (Preview && Preview->HandlePropertyModified(Name))
	{
		return;
	}
	if (Name == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromCustomMeshInteractiveToolProperties, HeadMesh))
	{
		UpdateTargetSelection();
	}
	else if (Name == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromCustomMeshInteractiveToolProperties, TargetMeshOffset))
	{
		CancelActiveInteraction();
		if (GetTargetScene())
		{
			Preview->UpdatePlacement();
		}
		OnTargetPlacementChanged.Broadcast();
	}
}

void UMetaHumanConformFromCustomMeshInteractiveTool::HandleHostTargetsInvalidated()
{
	CancelActiveInteraction();
	OnHeadMeshUpdated.Broadcast();
}

void UMetaHumanConformFromCustomMeshInteractiveTool::HandleHeadMeshUpdated(bool)
{
	OnHeadMeshUpdated.Broadcast();
}

void UMetaHumanConformFromCustomMeshInteractiveTool::HandleEditStateChanged()
{
	OnEditStateChanged.Broadcast();
}

void UMetaHumanConformFromCustomMeshInteractiveTool::HandleEditStateCommitted(FConstStructView Payload)
{
	OnEditStateCommitted.Broadcast();
}

UMetaHumanConformTargetScene* UMetaHumanConformFromCustomMeshInteractiveTool::GetTargetScene() const
{
	return Preview ? Preview->GetScene() : nullptr;
}

UMetaHumanSkeletalMeshEditTool* UMetaHumanConformFromCustomMeshInteractiveTool::GetEditTool() const
{
	return EditTool.Get();
}

USkeletalMesh* UMetaHumanConformFromCustomMeshInteractiveTool::GetHeadMesh() const
{
	return EditTool.IsValid() ? EditTool->GetAttachedTargets().FaceMesh.Get() : nullptr;
}

IToolsContextQueriesAPI* UMetaHumanConformFromCustomMeshInteractiveTool::GetViewportQueries() const
{
	return GetToolManager()->GetContextQueriesAPI();
}

USkeletalMeshComponent* UMetaHumanConformFromCustomMeshInteractiveTool::GetHeadComponent() const
{
	UWorld* World = GetPreviewWorld();
	USkeletalMesh* Mesh = GetHeadMesh();
	if (!IsValid(World) || !IsValid(Mesh))
	{
		return nullptr;
	}
	for (TActorIterator<AActor> Actor(World); Actor; ++Actor)
	{
		TInlineComponentArray<USkeletalMeshComponent*> Components;
		Actor->GetComponents(Components);
		for (USkeletalMeshComponent* Component : Components)
		{
			if (Component->GetSkeletalMeshAsset() == Mesh)
			{
				return Component;
			}
		}
	}
	return nullptr;
}

UWorld* UMetaHumanConformFromCustomMeshInteractiveTool::GetPreviewWorld() const
{
	const IToolsContextQueriesAPI* Queries = GetViewportQueries();
	return Queries ? Queries->GetCurrentEditingWorld() : nullptr;
}

bool UMetaHumanConformFromCustomMeshInteractiveTool::HasReadyTarget() const
{
	return !bShuttingDown && !bHostUnavailable && GetHeadMesh() && GetTargetScene() && ActiveTargetKey.IsValid() && GetTargetScene()->GetNumTargetMeshes() > 0;
}

bool UMetaHumanConformFromCustomMeshInteractiveTool::HitTestTarget(const FRay& Ray, bool bClosestVertex, FMetaHumanConformTargetHitResult& OutHit) const
{
	return HasReadyTarget() && GetTargetScene()->HitTestMesh(Ray, bClosestVertex, OutHit);
}

int32 UMetaHumanConformFromCustomMeshInteractiveTool::SelectHeadVertex(const FRay& ModelRay, FVector& OutLocation, FVector& OutNormal) const
{
	return EditTool.IsValid() ? EditTool->SelectFaceVertex(ModelRay, OutLocation, OutNormal) : INDEX_NONE;
}

FBox UMetaHumanConformFromCustomMeshInteractiveTool::GetTargetBounds() const
{
	return GetTargetScene() ? GetTargetScene()->GetTargetMeshBounds() : FBox(ForceInit);
}

bool UMetaHumanConformFromCustomMeshInteractiveTool::GetEvaluatedHeadVertices(TArray<FVector3f>& OutVertices, TArray<FVector3f>& OutNormals) const
{
	OutVertices.Reset();
	OutNormals.Reset();
	if (!GetHeadMesh() || bHostUnavailable)
	{
		return false;
	}
	const FMetaHumanRigEvaluatedState State = EditTool->GetFaceState()->Evaluate();
	OutVertices = State.Vertices;
	OutNormals = State.VertexNormals;
	return !OutVertices.IsEmpty();
}

void UMetaHumanConformFromCustomMeshInteractiveTool::ClearTarget()
{
	if (Properties)
	{
		Properties->HeadMesh.Reset();
		UpdateTargetSelection();
		OnPropertyModifiedDirectlyByTool.Broadcast(Properties);
	}
}

void UMetaHumanConformFromCustomMeshInteractiveTool::CancelTargetPreview()
{
	if (Preview)
	{
		Preview->Cancel();
	}
	ReleaseTarget();
	OnTargetChanged.Broadcast();
}

bool UMetaHumanConformFromCustomMeshInteractiveTool::IsTargetPreviewBusy() const
{
	return Preview && Preview->IsBusy();
}

FText UMetaHumanConformFromCustomMeshInteractiveTool::GetTargetPreviewStatus() const
{
	if (!StartupError.IsEmpty())
	{
		return StartupError;
	}
	if (Preview && !Preview->GetStatus().IsEmpty())
	{
		return Preview->GetStatus();
	}
	return HasReadyTarget() ? LOCTEXT("Ready", "Head target ready.") : LOCTEXT("SelectTarget", "Select a static or skeletal mesh containing the custom head.");
}

void UMetaHumanConformFromCustomMeshInteractiveTool::SetupMechanics()
{
	ContourMechanic = NewObject<UMetaHumanCustomMeshContourMechanic>(this);
	ContourMechanic->Setup(this);
	OnContourMechanicChanged.Broadcast();
}

void UMetaHumanConformFromCustomMeshInteractiveTool::ShutdownMechanics()
{
	if (ContourMechanic)
	{
		ContourMechanic->Shutdown();
		ContourMechanic = nullptr;
	}
	OnContourMechanicChanged.Broadcast();
}

void UMetaHumanConformFromCustomMeshInteractiveTool::TickMechanics(float DeltaTime)
{
	if (ContourMechanic)
	{
		ContourMechanic->Tick(DeltaTime);
	}
}

void UMetaHumanConformFromCustomMeshInteractiveTool::RenderMechanics(IToolsContextRenderAPI* RenderAPI)
{
	if (ContourMechanic)
	{
		ContourMechanic->Render(RenderAPI);
	}
}

UMetaHumanLandmarkTrackingEditTool* UMetaHumanConformFromCustomMeshInteractiveTool::GetLandmarkTrackingEditTool() const
{
	return LandmarkTrackingTool.Get();
}

bool UMetaHumanConformFromCustomMeshInteractiveTool::GetLandmarkConstraints(FMHTechLandmarkConstraints& OutConstraints) const
{
	OutConstraints = {};
	return HasReadyTarget() && LandmarkTrackingTool.IsValid() && LandmarkTrackingTool->GetConstraintSnapshot(OutConstraints)
		&& OutConstraints.Target == GetActiveTargetKey();
}

bool UMetaHumanConformFromCustomMeshInteractiveTool::BuildLandmarkCaptureRequest(
	bool bAutoFrame, FMHTechLandmarkCaptureRequest& OutRequest, FText& OutError) const
{
	OutRequest = {};
	OutError = FText::GetEmpty();
	if (!HasReadyTarget() || !GetViewportQueries() || !GetPreviewWorld())
	{
		OutError = LOCTEXT("NoCaptureTarget", "The target or preview scene is not available.");
		return false;
	}
	OutRequest.World = GetPreviewWorld();
	OutRequest.Target = GetActiveTargetKey();
	OutRequest.TargetTransform = GetTargetScene()->GetMeshTransform();
	for (int32 Index = 0; Index < GetTargetScene()->GetNumTargetMeshes(); ++Index)
	{
		OutRequest.Components.Add(GetTargetScene()->GetTargetMeshComponent(Index));
	}
	FViewCameraState View;
	GetViewportQueries()->GetCurrentViewState(View);
	OutRequest.Camera.Location = View.Position;
	OutRequest.Camera.Rotation = View.Orientation.Rotator();
	OutRequest.Camera.ProjectionMode = View.bIsOrthographic ? ECameraProjectionMode::Orthographic : ECameraProjectionMode::Perspective;
	OutRequest.Camera.OrthoWidth = View.OrthoWorldCoordinateWidth;
	OutRequest.Camera.FOV = View.HorizontalFOVDegrees;
	OutRequest.Camera.AspectRatio = float(OutRequest.ImageSize.X) / OutRequest.ImageSize.Y;
	if (bAutoFrame)
	{
		const FBox Bounds = GetTargetBounds();
		if (!Bounds.IsValid || Bounds.GetExtent().IsNearlyZero())
		{
			OutError = LOCTEXT("BadCaptureBounds", "The target has no usable head bounds.");
			return false;
		}
		const float Radius = Bounds.GetExtent().Size();
		OutRequest.Camera.Location = Bounds.GetCenter() + FVector(0, Radius * 2.5f, Radius * 0.2f);
		OutRequest.Camera.Rotation = (Bounds.GetCenter() - OutRequest.Camera.Location).Rotation();
		OutRequest.Camera.ProjectionMode = ECameraProjectionMode::Perspective;
		OutRequest.Camera.FOV = 50;
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
