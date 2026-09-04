// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/MetaHumanSkeletalMeshEditManipulatorMechanic.h"

// Core
#include "Math/Plane.h"
#include "Math/Vector2D.h"

// Engine
#include "Components/StaticMeshComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineDefines.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneView.h"
#include "UnrealClient.h"

// InteractiveToolsFramework
#include "BaseBehaviors/ClickDragBehavior.h"
#include "BaseBehaviors/KeyAsModifierInputBehavior.h"
#include "BaseBehaviors/MouseHoverBehavior.h"
#include "InputState.h"
#include "InteractiveTool.h"
#include "InteractiveToolManager.h"
#include "InteractiveToolObjects.h"
#include "ToolContextInterfaces.h"

// UnrealEd
#include "EditorViewportClient.h"

// MetaHumanTechEditTools
#include "MetaHumanSkeletalMeshEditTool.h"

// MetaHumanTechEditInteractiveTools
#include "MetaHumanTechEditInteractiveToolsLog.h"
#include "MetaHumanTechEditInteractiveToolsSettings.h"
#include "Tools/MetaHumanSkeletalMeshEditInteractiveTool.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanSkeletalMeshEditManipulatorMechanic)

namespace
{
	/** ID for the Ctrl modifier. Shared by every behavior below that reports it. */
	constexpr int CtrlModifierID = 1;

	/** Default uniform world scale for sculpt (landmark) handles. */
	constexpr float SculptManipulatorScale = 0.0017f;

	/** Default uniform world scale for move (gizmo) handles. */
	constexpr float MoveManipulatorScale = 0.0035f;

	/** Uniform world scale for the fallback engine shape, which is authored at a different size than the gizmo meshes. */
	constexpr float FallbackManipulatorScale = 0.004f;

	/** Name of the material scalar parameter that tints a manipulator red when Ctrl-hovered for removal. */
	const TCHAR* MarkedParamName = TEXT("Marked");

	/** Name of the material scalar parameter that tints a manipulator while the cursor is over it. */
	const TCHAR* HoverParamName = TEXT("Hover");

	/** Stand-in handle mesh used when no manipulator mesh is configured, so the tool stays usable rather than invisible. */
	const TCHAR* FallbackManipulatorMeshPath = TEXT("/Engine/BasicShapes/Sphere.Sphere");

	// Parity with the reference Move tool's gizmo boundary constraint: how much the per-region gizmo position box is
	// shrunk before clamping, whether it is expanded to include the current position, and the elasticity of the soft
	// bound beyond the box.
	constexpr float GizmoBBoxReduction = 0.2f;
	constexpr bool bGizmoExpandBoundsToCurrent = true;
	constexpr float GizmoBBoxSoftBound = 0.2f;

	/**
	 * Constrains a gizmo translation to the region's press-time position bounds with a soft (sigmoid) allowance
	 * beyond the box: inside the bounds the handle moves freely, past them it eases to a near-stop rather than
	 * being hard-clamped. Returns the constrained delta relative to InBeginPosition.
	 */
	FVector3f ConstrainGizmoTranslation(const FVector3f& InBeginPosition, const FVector3f& InMinPosition, const FVector3f& InMaxPosition, const FVector3f& InDelta)
	{
		FVector3f NewPosition = InBeginPosition + InDelta;
		const FVector3f BoundedPosition = NewPosition.BoundToBox(InMinPosition, InMaxPosition);
		const FVector3f BoundDelta = NewPosition - BoundedPosition;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			// Inside the box BoundDelta is 0 and this leaves the position untouched; outside, the sigmoid saturates
			// so the handle can only ease a little past the model bounds.
			NewPosition[Axis] = BoundedPosition[Axis] + 2.0f / (1.0f + FMath::Exp(-2.0f * BoundDelta[Axis] * GizmoBBoxSoftBound)) - 1.0f;
		}
		return NewPosition - InBeginPosition;
	}

	void ApplyHandleScale(UStaticMeshComponent* InComponent, float InScale)
	{
		if (IsValid(InComponent))
		{
			InComponent->SetWorldScale3D(FVector(InScale));
		}
	}

	/**
	 * Drives the manipulator material's "Hover" scalar parameter so the handle under the cursor is tinted
	 * (the gizmo materials color the hovered handle rather than rescaling it).
	 */
	void SetManipulatorHovered(UStaticMeshComponent* InComponent, bool bInHovered)
	{
		if (IsValid(InComponent))
		{
			if (UMaterialInstanceDynamic* ManipulatorMaterial = Cast<UMaterialInstanceDynamic>(InComponent->GetMaterial(0)))
			{
				// TODO: Make the name of the parameter configurable through UMetaHumanTechEditInteractiveToolsSettings
				ManipulatorMaterial->SetScalarParameterValue(HoverParamName, bInHovered ? 1.0f : 0.0f);
			}
		}
	}

	/**
	 * Drives the manipulator material's "Marked" scalar parameter, which the reference sculpt tool uses to tint
	 * a handle red while Ctrl-hovering it (it is about to be removed).
	 */
	void SetManipulatorMarked(UStaticMeshComponent* InComponent, bool bInMarked)
	{
		if (IsValid(InComponent))
		{
			if (UMaterialInstanceDynamic* ManipulatorMaterial = Cast<UMaterialInstanceDynamic>(InComponent->GetMaterial(0)))
			{
				ManipulatorMaterial->SetScalarParameterValue(MarkedParamName, bInMarked ? 1.0f : 0.0f);
			}
		}
	}

	FInputRayHit MakeHit(double InHitDepth)
	{
		FInputRayHit Hit;
		Hit.bHit = true;
		Hit.HitDepth = InHitDepth;
		return Hit;
	}

	FInputRayHit MakeMiss()
	{
		FInputRayHit Miss;
		Miss.bHit = false;
		return Miss;
	}
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::Setup(UInteractiveTool* InParentTool)
{
	UInteractionMechanic::Setup(InParentTool);

	UClickDragInputBehavior* ClickDragBehavior = NewObject<UClickDragInputBehavior>(this);
	ClickDragBehavior->Initialize(this);
	ClickDragBehavior->Modifiers.RegisterModifier(CtrlModifierID, FInputDeviceState::IsCtrlKeyDown);
	GetParentTool()->AddInputBehavior(ClickDragBehavior);

	UMouseHoverBehavior* HoverBehavior = NewObject<UMouseHoverBehavior>(this);
	HoverBehavior->Initialize(this);
	HoverBehavior->Modifiers.RegisterModifier(CtrlModifierID, FInputDeviceState::IsCtrlKeyDown);
	GetParentTool()->AddInputBehavior(HoverBehavior);

	// Neither behavior above keeps bCtrlToggle current where an ADD starts. Click-drag caches its modifier only
	// after CanBeginClickDragSequence already ran. Hover only captures over a handle, not over bare face geometry.
	// This behavior polls the key on every event and never captures, so bCtrlToggle stays correct everywhere.
	// The static_cast just picks one of the two IModifierToggleBehaviorTarget bases; both reach the same override.
	UKeyAsModifierInputBehavior* CtrlModifierBehavior = NewObject<UKeyAsModifierInputBehavior>(this);
	CtrlModifierBehavior->Initialize(static_cast<IClickDragBehaviorTarget*>(this), CtrlModifierID, FInputDeviceState::IsCtrlKeyDown);
	GetParentTool()->AddInputBehavior(CtrlModifierBehavior);
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::Shutdown()
{
	if (UMetaHumanSkeletalMeshEditTool* Tool = GetEditTool(); Tool && OnFaceStateChangedHandle.IsValid())
	{
		Tool->OnFaceStateChanged.Remove(OnFaceStateChangedHandle);
	}
	OnFaceStateChangedHandle.Reset();

	// No interaction to cancel here: UInteractiveToolManager::DeactivateTool deregisters the tool from the input
	// router before calling Tool::Shutdown, and that deregistration force-ends the active click-drag capture, which
	// routes through OnTerminateDragSequence and cancels the model interaction. Cancelling again would double-restore.
	DestroyManipulators();

	UInteractionMechanic::Shutdown();
}

UMetaHumanSkeletalMeshEditTool* UMetaHumanSkeletalMeshEditManipulatorMechanic::GetEditTool() const
{
	// Resolved per access rather than cached on the mechanic: the shell tool holds the single model reference, so
	// there is no second copy here that could fall out of sync with it.
	if (const UMetaHumanSkeletalMeshEditInteractiveTool* HostTool = Cast<UMetaHumanSkeletalMeshEditInteractiveTool>(GetParentTool()))
	{
		return HostTool->GetEditTool();
	}

	return nullptr;
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::SetManipulatorMode(EMetaHumanSkeletalMeshEditManipulatorMode InMode)
{
	// Called exactly once, from Setup, before any drag can start: the shell builds one mechanic instance per mode
	// and never switches it. Not safe to call while a drag is in progress — it tears down the handles without
	// ending the model interaction BeginInteraction opened on press.
	check(DraggingManipulator == INDEX_NONE);
	check(!OnFaceStateChangedHandle.IsValid());

	ManipulatorMode = InMode;
	BaseManipulatorScale = (ManipulatorMode == EMetaHumanSkeletalMeshEditManipulatorMode::Sculpt) ? SculptManipulatorScale : MoveManipulatorScale;
	SetManipulatorScale(BaseManipulatorScale * SizeMultiplier);

	CreateManipulators();

	if (UMetaHumanSkeletalMeshEditTool* Tool = GetEditTool())
	{
		// OnFaceStateChanged rather than the base OnChanged: these handles visualize face state only, and the model
		// broadcasts a face change even when the face is reproduced as a dependency of a body edit.
		OnFaceStateChangedHandle = Tool->OnFaceStateChanged.AddUObject(this, &UMetaHumanSkeletalMeshEditManipulatorMechanic::UpdateManipulatorPositions);
	}
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::SetManipulatorScale(float InScale)
{
	// Private, and every caller passes BaseManipulatorScale * SizeMultiplier, so the effective scale stored here can
	// never diverge from the two inputs the header documents it as the product of.
	ManipulatorScale = InScale;
	for (UStaticMeshComponent* ManipulatorComponent : ManipulatorComponents)
	{
		ApplyHandleScale(ManipulatorComponent, ManipulatorScale);
	}
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::SetSizeMultiplier(float InSizeMultiplier)
{
	// Fold the tool's Size property into the mode base scale.
	SizeMultiplier = InSizeMultiplier;
	SetManipulatorScale(BaseManipulatorScale * SizeMultiplier);
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::SetSpeed(float InSpeed)
{
	DragSpeed = InSpeed;
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::SetHideWhileDragging(bool bInHideWhileDragging)
{
	bHideWhileDragging = bInHideWhileDragging;
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::SetSymmetric(bool bInSymmetric)
{
	bSymmetric = bInSymmetric;
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::SetAddPreviewLineLength(float InLength)
{
	AddPreviewLineLength = InLength;
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::SetManipulatorsHiddenForDrag(bool bInHidden)
{
	for (int32 Index = 0; Index < ManipulatorComponents.Num(); ++Index)
	{
		UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[Index];
		if (!IsValid(ManipulatorComponent))
		{
			continue;
		}

		if (bInHidden)
		{
			// Keep only the dragged handle visible for the duration of the drag.
			ManipulatorComponent->SetVisibility(Index == DraggingManipulator);
		}
		else
		{
			// Restore: a handle is visible unless it evaluates to the origin (placeholder/unused manipulator).
			ManipulatorComponent->SetVisibility(!ManipulatorComponent->GetComponentLocation().IsZero());
		}
	}
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::CreateManipulators()
{
	DestroyManipulators();

	UMetaHumanSkeletalMeshEditTool* Tool = GetEditTool();
	if (!Tool)
	{
		return;
	}

	const IToolsContextQueriesAPI* ContextQueries = GetParentTool()->GetToolManager()->GetContextQueriesAPI();
	UWorld* PreviewWorld = ContextQueries ? ContextQueries->GetCurrentEditingWorld() : nullptr;
	if (!IsValid(PreviewWorld))
	{
		return;
	}

	// The handle visual comes from this module's settings; its material is the manipulator mesh's own slot-0
	// material. The mesh depends on the active mode.
	const bool bSculptMode = (ManipulatorMode == EMetaHumanSkeletalMeshEditManipulatorMode::Sculpt);
	const UMetaHumanTechEditInteractiveToolsSettings* Settings = GetDefault<UMetaHumanTechEditInteractiveToolsSettings>();
	UStaticMesh* ManipulatorMesh = (bSculptMode ? Settings->SculptManipulatorMesh : Settings->MoveManipulatorMesh).LoadSynchronous();

	// Fall back to a built-in shape rather than returning early: an unconfigured mesh setting would otherwise leave
	// the tool with zero handles and no visible cause, which is how a stale config section went unnoticed before.
	if (!IsValid(ManipulatorMesh))
	{
		UE_LOGF(LogMetaHumanTechEditInteractiveTools, Warning,
			"No %ls manipulator mesh is configured in the MetaHuman Tech Edit Interactive Tools settings; falling back to %ls",
			bSculptMode ? TEXT("sculpt") : TEXT("move"),
			FallbackManipulatorMeshPath);

		ManipulatorMesh = LoadObject<UStaticMesh>(nullptr, FallbackManipulatorMeshPath);
		if (!IsValid(ManipulatorMesh))
		{
			UE_LOGF(LogMetaHumanTechEditInteractiveTools, Error,
				"Fallback manipulator mesh %ls could not be loaded; handles will not be shown",
				FallbackManipulatorMeshPath);
			return;
		}

		BaseManipulatorScale = FallbackManipulatorScale;
		SetManipulatorScale(BaseManipulatorScale * SizeMultiplier);
	}

	UMaterialInterface* ManipulatorMaterial = ManipulatorMesh->GetMaterial(0);

	// Unlike NewObject, SpawnActor can legitimately fail (world tearing down, spawn rejected) and returns null; the
	// actor is the outer and attach parent for every handle below, so bail out rather than deref it.
	ManipulatorsActor = PreviewWorld->SpawnActor<AInternalToolFrameworkActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (!IsValid(ManipulatorsActor))
	{
		UE_LOGF(LogMetaHumanTechEditInteractiveTools, Error,
			"Failed to spawn the manipulator container actor in the preview world; handles will not be shown");
		ManipulatorsActor = nullptr;
		return;
	}

	const TArray<FVector3f> ManipulatorPositions = GetActiveManipulatorPositions();
	ManipulatorComponents.Reserve(ManipulatorPositions.Num());
	for (const FVector3f& ManipulatorPosition : ManipulatorPositions)
	{
		UStaticMeshComponent* ManipulatorComponent = NewObject<UStaticMeshComponent>(ManipulatorsActor);
		ManipulatorComponent->SetStaticMesh(ManipulatorMesh);
		ManipulatorComponent->SetWorldScale3D(FVector(ManipulatorScale));
		ManipulatorComponent->SetWorldLocation(FVector(ManipulatorPosition));
		ManipulatorComponent->SetCastShadow(false);
		ManipulatorComponent->SetupAttachment(ManipulatorsActor->GetRootComponent());
		if (IsValid(ManipulatorMaterial))
		{
			ManipulatorComponent->CreateAndSetMaterialInstanceDynamicFromMaterial(0, ManipulatorMaterial);
		}
		ManipulatorComponent->RegisterComponent();

		// Handles that evaluate to the origin are not yet authored; hide them.
		ManipulatorComponent->SetVisibility(!ManipulatorPosition.IsZero());

		ManipulatorComponents.Add(ManipulatorComponent);
	}
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::UpdateManipulatorPositions()
{
	if (!GetEditTool())
	{
		return;
	}

	const TArray<FVector3f> ManipulatorPositions = GetActiveManipulatorPositions();
	if (ManipulatorPositions.Num() != ManipulatorComponents.Num())
	{
		// The handle set changed (e.g. add/remove landmark): rebuild rather than mismatch indices.
		CreateManipulators();
		return;
	}

	// While a drag is in progress with hide-while-dragging on, keep the non-dragged handles hidden: this is called
	// every preview tick via the model's face-state change, so unconditionally restoring visibility here would
	// immediately undo the hide done on press (the manipulators would blink and reappear).
	const bool bHideOthersForDrag = bHideWhileDragging && DraggingManipulator != INDEX_NONE;
	for (int32 Index = 0; Index < ManipulatorPositions.Num(); ++Index)
	{
		if (UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[Index])
		{
			ManipulatorComponent->SetWorldLocation(FVector(ManipulatorPositions[Index]));
			// A handle is visible unless it evaluates to the origin (placeholder/unused manipulator), and additionally
			// hidden if it is a non-dragged handle during a hide-while-dragging drag.
			const bool bVisible = !ManipulatorPositions[Index].IsZero()
				&& (!bHideOthersForDrag || Index == DraggingManipulator);
			ManipulatorComponent->SetVisibility(bVisible);
		}
	}
}

TArray<FVector3f> UMetaHumanSkeletalMeshEditManipulatorMechanic::GetActiveManipulatorPositions() const
{
	UMetaHumanSkeletalMeshEditTool* Tool = GetEditTool();
	if (!Tool)
	{
		return {};
	}

	return ManipulatorMode == EMetaHumanSkeletalMeshEditManipulatorMode::Sculpt
		? Tool->GetFaceLandmarks()
		: Tool->GetFaceGizmos();
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::DestroyManipulators()
{
	HoveredManipulator = INDEX_NONE;
	MarkedManipulator = INDEX_NONE;
	DraggingManipulator = INDEX_NONE;

	// A pending remove names a handle that is about to stop existing. Drop it; do not apply it to the rebuilt set.
	// Leave the press latch and bManipulatorInteractionOpen alone: the release still has to close this interaction.
	ClearPendingManipulatorEdit();

	for (UStaticMeshComponent* ManipulatorComponent : ManipulatorComponents)
	{
		if (IsValid(ManipulatorComponent))
		{
			ManipulatorComponent->DestroyComponent();
		}
	}
	ManipulatorComponents.Reset();

	if (IsValid(ManipulatorsActor))
	{
		ManipulatorsActor->Destroy();
	}
	ManipulatorsActor = nullptr;
}

int32 UMetaHumanSkeletalMeshEditManipulatorMechanic::FindManipulatorUnderRay(const FRay& InWorldRay, FHitResult& OutHit) const
{
	const FVector StartPoint = InWorldRay.Origin;
	const FVector EndPoint = InWorldRay.PointAt(HALF_WORLD_MAX);

	int32 NearestManipulator = INDEX_NONE;
	double NearestDistance = -1.0;

	for (int32 Index = 0; Index < ManipulatorComponents.Num(); ++Index)
	{
		UStaticMeshComponent* ManipulatorComponent = ManipulatorComponents[Index];
		if (!IsValid(ManipulatorComponent) || !ManipulatorComponent->IsVisible())
		{
			continue;
		}

		FHitResult ComponentHit;
		const bool bTraceComplex = false;
		if (ManipulatorComponent->LineTraceComponent(ComponentHit, StartPoint, EndPoint, FCollisionQueryParams(SCENE_QUERY_STAT(MetaHumanEditManipulatorHitTest), bTraceComplex)))
		{
			if (NearestDistance < 0.0 || ComponentHit.Distance < NearestDistance)
			{
				NearestDistance = ComponentHit.Distance;
				NearestManipulator = Index;
				OutHit = ComponentHit;
			}
		}
	}

	return NearestManipulator;
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::OnUpdateModifierState(int InModifierID, bool bInIsOn)
{
	if (InModifierID == CtrlModifierID)
	{
		bCtrlToggle = bInIsOn;
		if (!bInIsOn)
		{
			// Clear here, not on the next hover update: releasing Ctrl is a keyboard event, and the hover behavior
			// skips its target for those. The line would otherwise stay on screen until the mouse next moves.
			ClearAddPreview();
		}
		// Same reasoning for the red tint: a Ctrl release while the cursor sits still over a handle would otherwise
		// leave it marked until the next mouse move.
		UpdateManipulatorMarkedState();
	}
}

int32 UMetaHumanSkeletalMeshEditManipulatorMechanic::FindAddCandidateUnderRay(const FRay& InWorldRay, FVector& OutLocation, FVector& OutNormal) const
{
	UMetaHumanSkeletalMeshEditTool* Tool = GetEditTool();
	if (!Tool || !CanEditManipulatorSet())
	{
		return INDEX_NONE;
	}

	const int32 HitVertexIndex = Tool->SelectFaceVertex(InWorldRay, OutLocation, OutNormal);

	// Skip a vertex that already has a manipulator. Adding a second one there would make two handles at the
	// same spot, which the user could not tell apart or remove on their own.
	if (HitVertexIndex == INDEX_NONE || Tool->HasFaceLandmark(HitVertexIndex))
	{
		return INDEX_NONE;
	}

	return HitVertexIndex;
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::UpdateAddPreview(const FRay& InWorldRay)
{
	FVector HitLocation = FVector::ZeroVector;
	FVector HitNormal = FVector::ZeroVector;
	AddPreviewVertexIndex = FindAddCandidateUnderRay(InWorldRay, HitLocation, HitNormal);
	if (AddPreviewVertexIndex != INDEX_NONE)
	{
		AddPreviewLocation = HitLocation;
		AddPreviewNormal = HitNormal;
	}
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::ClearAddPreview()
{
	AddPreviewVertexIndex = INDEX_NONE;
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::Render(IToolsContextRenderAPI* RenderAPI)
{
	// A length of 0 is how the user turns the preview off.
	if (AddPreviewVertexIndex == INDEX_NONE || AddPreviewLineLength <= 0.0f || !RenderAPI)
	{
		return;
	}

	if (FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface())
	{
		// A short normal off the surface, so the user sees which vertex a Ctrl-click would take.
		const uint8 DepthPriorityGroup = SDPG_World;
		const float Thickness = 0.0f;
		const float DepthBias = 0.0f;
		const bool bScreenSpace = false;
		PDI->DrawLine(AddPreviewLocation,
			AddPreviewLocation + AddPreviewNormal * AddPreviewLineLength,
			FLinearColor::Red,
			DepthPriorityGroup,
			Thickness,
			DepthBias,
			bScreenSpace);
	}
}

bool UMetaHumanSkeletalMeshEditManipulatorMechanic::CanEditManipulatorSet() const
{
	// Move mode has no equivalent: the gizmo set is fixed by the identity model, and the model exposes no
	// add/remove for it.
	return ManipulatorMode == EMetaHumanSkeletalMeshEditManipulatorMode::Sculpt;
}

FInputRayHit UMetaHumanSkeletalMeshEditManipulatorMechanic::CanBeginClickDragSequence(const FInputDeviceRay& InPressPos)
{
	FHitResult Hit;
	if (FindManipulatorUnderRay(InPressPos.WorldRay, Hit) != INDEX_NONE)
	{
		return MakeHit(Hit.Distance);
	}

	// A Ctrl-press on bare face geometry adds a manipulator there, so it has to be captured even though no handle
	// was hit. Without this the press would fall through to the viewport and no add could ever start.
	if (bCtrlToggle)
	{
		FVector HitLocation = FVector::ZeroVector;
		FVector HitNormal = FVector::ZeroVector;
		if (FindAddCandidateUnderRay(InPressPos.WorldRay, HitLocation, HitNormal) != INDEX_NONE)
		{
			return MakeHit(FVector::Distance(InPressPos.WorldRay.Origin, HitLocation));
		}
	}

	return MakeMiss();
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::OnClickPress(const FInputDeviceRay& InPressPos)
{
	UMetaHumanSkeletalMeshEditTool* Tool = GetEditTool();
	if (!Tool)
	{
		return;
	}

	// Latch the modifier for the rest of the interaction. Every later handler checks this latch, not the live
	// bCtrlToggle. That way a Ctrl release before mouse-up cannot turn a landmark edit into an unset-up drag.
	bCtrlToggledOnPress = bCtrlToggle && CanEditManipulatorSet();
	if (bCtrlToggledOnPress)
	{
		// DraggingManipulator stays INDEX_NONE, so OnClickDrag and Tick stay inert. A Ctrl-click resolves at press
		// and applies at release; movement in between is ignored (matches the reference sculpt tool).
		BeginManipulatorEdit(InPressPos);
		return;
	}

	FHitResult Hit;
	DraggingManipulator = FindManipulatorUnderRay(InPressPos.WorldRay, Hit);
	if (DraggingManipulator == INDEX_NONE)
	{
		return;
	}

	// Drag on a camera-facing plane through the grabbed handle. Successive ray/plane intersections give the
	// incremental world translation we forward to the model.
	DragPlaneOrigin = ManipulatorComponents[DraggingManipulator]->GetComponentLocation();
	DragPlaneNormal = -InPressPos.WorldRay.Direction;
	LastDragPoint = FMath::RayPlaneIntersection(InPressPos.WorldRay.Origin, InPressPos.WorldRay.Direction, FPlane(DragPlaneOrigin, DragPlaneNormal));
	PendingDragDelta = FVector::ZeroVector;

	// Freeze the state the whole drag derives from. Safe because TranslateFaceLandmark/SetFaceGizmoPosition build a
	// NEW state from the snapshot handed to them and swap the model's pointer to it - they never write through this
	// reference. That is a property of those two entry points, not of the model as a whole: others (TranslateLandmark,
	// AddLandmark, Reset) do mutate the live state in place, and passing this snapshot to one of those would corrupt it.
	DragStartFaceState = Tool->GetFaceState();
	TotalDragDelta = FVector3f::ZeroVector;

	if (ManipulatorMode == EMetaHumanSkeletalMeshEditManipulatorMode::Move)
	{
		// Read the begin position and the bounds from the frozen snapshot, not the component transform or the live
		// state, so the limit stays fixed for the whole drag instead of recentering on each frame's result.
		DragStartFaceState->GetGizmoPosition(DraggingManipulator, DragStartGizmoPosition);
		DragStartFaceState->GetGizmoPositionBounds(DraggingManipulator, DragGizmoMinBounds, DragGizmoMaxBounds, GizmoBBoxReduction, bGizmoExpandBoundsToCurrent);
	}

	if (bHideWhileDragging)
	{
		SetManipulatorsHiddenForDrag(true);
	}

	Tool->BeginInteraction();
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::BeginManipulatorEdit(const FInputDeviceRay& InPressPos)
{
	UMetaHumanSkeletalMeshEditTool* Tool = GetEditTool();
	if (!Tool)
	{
		return;
	}

	FHitResult Hit;
	const int32 ManipulatorUnderRay = FindManipulatorUnderRay(InPressPos.WorldRay, Hit);
	if (ManipulatorUnderRay != INDEX_NONE)
	{
		// A handle under the cursor wins over the vertex behind it: remove what the user is pointing at.
		PendingRemoveManipulator = ManipulatorUnderRay;
	}
	else
	{
		FVector HitLocation = FVector::ZeroVector;
		FVector HitNormal = FVector::ZeroVector;
		PendingAddVertexIndex = FindAddCandidateUnderRay(InPressPos.WorldRay, HitLocation, HitNormal);
	}

	if (PendingRemoveManipulator == INDEX_NONE && PendingAddVertexIndex == INDEX_NONE)
	{
		// Nothing resolved. Open no interaction, so release has nothing to commit or cancel.
		return;
	}

	// Use the same snapshot-and-commit path as a drag, so the add or remove is one undoable transaction.
	Tool->BeginInteraction();
	bManipulatorInteractionOpen = true;
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::ApplyPendingManipulatorEdit()
{
	if (UMetaHumanSkeletalMeshEditTool* Tool = GetEditTool())
	{
		if (PendingRemoveManipulator != INDEX_NONE)
		{
			Tool->RemoveFaceLandmark(PendingRemoveManipulator);
		}
		else if (PendingAddVertexIndex != INDEX_NONE)
		{
			Tool->AddFaceLandmark(PendingAddVertexIndex);
		}

		// The model op already rebuilt the handles: it broadcasts a face-state change, and
		// UpdateManipulatorPositions rebuilds from the new count. This also covers a symmetric removal,
		// where one remove takes two landmarks and shifts every later index.
		if (bManipulatorInteractionOpen)
		{
			Tool->EndInteraction();
		}
	}

	bCtrlToggledOnPress = false;
	bManipulatorInteractionOpen = false;
	ClearPendingManipulatorEdit();
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::ClearPendingManipulatorEdit()
{
	PendingRemoveManipulator = INDEX_NONE;
	PendingAddVertexIndex = INDEX_NONE;
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::Tick(float DeltaTime)
{
	UInteractionMechanic::Tick(DeltaTime);

	// Apply the accumulated drag once per frame (the parent tool forwards its OnTick here). This coalesces the
	// multiple OS mouse-move events that can arrive between frames into a single model edit and preview regen.
	ApplyPendingDrag();
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::ApplyPendingDrag()
{
	if (DraggingManipulator == INDEX_NONE || PendingDragDelta.IsNearlyZero())
	{
		return;
	}

	UMetaHumanSkeletalMeshEditTool* Tool = GetEditTool();
	if (!Tool || !DragStartFaceState.IsValid())
	{
		PendingDragDelta = FVector::ZeroVector;
		return;
	}

	// Scale by the tool's Speed sensitivity, then accumulate. Both ops re-derive the edit from the press-time
	// snapshot plus this TOTAL delta, so each frame reproduces the manipulator at the absolute cursor offset
	// instead of re-solving the state it already produced last frame.
	TotalDragDelta += FVector3f(PendingDragDelta) * DragSpeed;

	if (ManipulatorMode == EMetaHumanSkeletalMeshEditManipulatorMode::Sculpt)
	{
		// Landmarks take a delta relative to the passed state, so the total goes against the frozen snapshot.
		Tool->TranslateFaceLandmark(DragStartFaceState.ToSharedRef(), DraggingManipulator, TotalDragDelta, bSymmetric);
	}
	else
	{
		// Gizmos take an absolute target. Apply the soft boundary here and pass bEnforceBounds = false: the solver's
		// own hard clamp on top of this would double-restrict the drag and pin the handle near its start.
		const FVector3f ConstrainedDelta = ConstrainGizmoTranslation(DragStartGizmoPosition, DragGizmoMinBounds, DragGizmoMaxBounds, TotalDragDelta);
		const bool bEnforceBounds = false;
		Tool->SetFaceGizmoPosition(DragStartFaceState.ToSharedRef(), DraggingManipulator, DragStartGizmoPosition + ConstrainedDelta, bSymmetric, bEnforceBounds);
	}

	PendingDragDelta = FVector::ZeroVector;
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::OnClickDrag(const FInputDeviceRay& InDragPos)
{
	UMetaHumanSkeletalMeshEditTool* Tool = GetEditTool();
	if (!Tool || DraggingManipulator == INDEX_NONE)
	{
		return;
	}

	const FVector NewPoint = FMath::RayPlaneIntersection(InDragPos.WorldRay.Origin, InDragPos.WorldRay.Direction, FPlane(DragPlaneOrigin, DragPlaneNormal));
	const FVector WorldDelta = NewPoint - LastDragPoint;
	if (WorldDelta.IsNearlyZero())
	{
		return;
	}

	// Only accumulate here — the actual edit (and the expensive mesh regen) is applied once per frame in Tick.
	// Multiple OS mouse-move events can fire between frames; applying each immediately would do N expensive
	// mesh rebuilds per frame.
	PendingDragDelta += WorldDelta;
	LastDragPoint = NewPoint;
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::OnClickRelease(const FInputDeviceRay& InReleasePos)
{
	if (bCtrlToggledOnPress)
	{
		// A landmark edit never hid handles or set up drag state, so the drag teardown below does not apply.
		ApplyPendingManipulatorEdit();
		return;
	}

	if (UMetaHumanSkeletalMeshEditTool* Tool = GetEditTool(); Tool && DraggingManipulator != INDEX_NONE)
	{
		// Flush any delta accumulated since the last Tick, then end the interaction (commits the dirty halves).
		ApplyPendingDrag();
		Tool->EndInteraction();

		// Snap the cursor onto the handle's final (solved) position so it stays anchored to the manipulator for
		// the next grab. Done once here on release — never per drag tick: warping mid-drag would feed a synthetic
		// mouse-move back into the drag (feedback loop), and the rig-constrained solve means the handle does not
		// sit under the cursor during the drag anyway.
		if (ManipulatorComponents.IsValidIndex(DraggingManipulator))
		{
			WarpCursorToWorldPosition(ManipulatorComponents[DraggingManipulator]->GetComponentLocation());
		}
	}
	// Restore unconditionally rather than under bHideWhileDragging. That flag is live-bound to the details panel and
	// the user can toggle it mid-drag, so it no longer reflects whether anything is currently hidden - and the
	// per-tick reconciliation in UpdateManipulatorPositions may have applied a hide this handler never asked for.
	// The call recomputes each handle's visibility from its position, so it is idempotent when nothing was hidden.
	SetManipulatorsHiddenForDrag(false);

	DraggingManipulator = INDEX_NONE;
	PendingDragDelta = FVector::ZeroVector;
	TotalDragDelta = FVector3f::ZeroVector;
	DragStartFaceState.Reset();
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::WarpCursorToWorldPosition(const FVector& InWorldPosition) const
{
	// Resolve the focused viewport (and its editor client) straight from the ITF context-queries API — the same
	// interface the mechanic already uses for GetCurrentEditingWorld(), so no editor-mode-manager plumbing is needed.
	const IToolsContextQueriesAPI* ContextQueries = GetParentTool()->GetToolManager()->GetContextQueriesAPI();
	FViewport* Viewport = ContextQueries ? ContextQueries->GetFocusedViewport() : nullptr;
	// static_cast rather than a checked cast because FViewportClient has no RTTI hook to test against. It is safe by
	// construction: the editor's context-queries implementation derives this viewport from its focused
	// FEditorViewportClient, so GetClient() hands back that same client. This is the engine's own idiom for the
	// round trip (cf. UModeManagerInteractiveToolsContext::GetFocusedViewportClient).
	FEditorViewportClient* ViewportClient = Viewport ? static_cast<FEditorViewportClient*>(Viewport->GetClient()) : nullptr;
	if (!ViewportClient)
	{
		return;
	}

	// Build a scene view to project the final handle position to viewport pixels.
	FSceneViewFamily::ConstructionValues SceneViewFamilyArgs(Viewport, ViewportClient->GetScene(), ViewportClient->EngineShowFlags);
	SceneViewFamilyArgs.SetRealtimeUpdate(ViewportClient->IsRealtime());
	FSceneViewFamilyContext ViewFamily(SceneViewFamilyArgs);

	FSceneView* SceneView = ViewportClient->CalcSceneView(&ViewFamily);
	if (!SceneView)
	{
		return;
	}

	// Reject handles behind the camera: WorldToPixel reverses W for behind-camera points, so its own return value
	// cannot be trusted to filter them — check the clip-space W explicitly first.
	const FVector4 ScreenPoint = SceneView->WorldToScreen(InWorldPosition);
	if (ScreenPoint.W <= 0.0)
	{
		return;
	}

	FVector2D PixelPosition = FVector2D::ZeroVector;
	if (!SceneView->ScreenToPixel(ScreenPoint, PixelPosition))
	{
		return;
	}

	// Don't yank the cursor off-screen if the handle projects outside the viewport rect.
	const FIntPoint ViewportSize = Viewport->GetSizeXY();
	if (PixelPosition.X < 0.0 || PixelPosition.Y < 0.0
		|| PixelPosition.X > ViewportSize.X || PixelPosition.Y > ViewportSize.Y)
	{
		return;
	}

	Viewport->SetMouse(FMath::RoundToInt(PixelPosition.X), FMath::RoundToInt(PixelPosition.Y));
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::OnTerminateDragSequence()
{
	if (bCtrlToggledOnPress)
	{
		// Drop the pending add/remove. It only applies on a real release.
		if (UMetaHumanSkeletalMeshEditTool* Tool = GetEditTool(); Tool && bManipulatorInteractionOpen)
		{
			Tool->CancelInteraction();
		}
		bCtrlToggledOnPress = false;
		bManipulatorInteractionOpen = false;
		ClearPendingManipulatorEdit();
		return;
	}

	if (UMetaHumanSkeletalMeshEditTool* Tool = GetEditTool(); Tool && DraggingManipulator != INDEX_NONE)
	{
		Tool->CancelInteraction();
	}
	// Unconditional for the same reason as OnClickRelease: bHideWhileDragging may have changed since press.
	SetManipulatorsHiddenForDrag(false);

	DraggingManipulator = INDEX_NONE;
	PendingDragDelta = FVector::ZeroVector;
	TotalDragDelta = FVector3f::ZeroVector;
	DragStartFaceState.Reset();
}

FInputRayHit UMetaHumanSkeletalMeshEditManipulatorMechanic::BeginHoverSequenceHitTest(const FInputDeviceRay& InPressPos)
{
	FHitResult Hit;
	if (FindManipulatorUnderRay(InPressPos.WorldRay, Hit) != INDEX_NONE)
	{
		return MakeHit(Hit.Distance);
	}

	// While Ctrl is down, also hover the bare face. That is the only way the mechanic gets a cursor ray out there,
	// and the add-preview line needs one every mouse move. The behavior refreshes bCtrlToggle just before this
	// call, so the state read here is current.
	if (bCtrlToggle)
	{
		FVector HitLocation = FVector::ZeroVector;
		FVector HitNormal = FVector::ZeroVector;
		if (FindAddCandidateUnderRay(InPressPos.WorldRay, HitLocation, HitNormal) != INDEX_NONE)
		{
			return MakeHit(FVector::Distance(InPressPos.WorldRay.Origin, HitLocation));
		}
	}

	return MakeMiss();
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::OnBeginHover(const FInputDeviceRay& InDevicePos)
{
	OnUpdateHover(InDevicePos);
}

bool UMetaHumanSkeletalMeshEditManipulatorMechanic::OnUpdateHover(const FInputDeviceRay& InDevicePos)
{
	FHitResult Hit;
	const int32 NewHovered = FindManipulatorUnderRay(InDevicePos.WorldRay, Hit);
	if (NewHovered != HoveredManipulator)
	{
		if (ManipulatorComponents.IsValidIndex(HoveredManipulator))
		{
			SetManipulatorHovered(ManipulatorComponents[HoveredManipulator], false);
		}
		if (ManipulatorComponents.IsValidIndex(NewHovered))
		{
			SetManipulatorHovered(ManipulatorComponents[NewHovered], true);
		}
		HoveredManipulator = NewHovered;
	}

	// Preview the add only over bare face. A handle under the cursor means Ctrl-click removes it instead.
	if (bCtrlToggle && HoveredManipulator == INDEX_NONE)
	{
		UpdateAddPreview(InDevicePos.WorldRay);
	}
	else
	{
		ClearAddPreview();
	}
	UpdateManipulatorMarkedState();

	// Keep the hover sequence alive so we keep receiving updates as the cursor moves across the viewport.
	return true;
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::OnEndHover()
{
	if (ManipulatorComponents.IsValidIndex(HoveredManipulator))
	{
		SetManipulatorHovered(ManipulatorComponents[HoveredManipulator], false);
	}
	HoveredManipulator = INDEX_NONE;
	ClearAddPreview();
	UpdateManipulatorMarkedState();
}

void UMetaHumanSkeletalMeshEditManipulatorMechanic::UpdateManipulatorMarkedState()
{
	// Marking requires both Ctrl held and a handle under the cursor: it is the same condition BeginManipulatorEdit
	// resolves to a remove, so the tint always agrees with what a click would actually do.
	const int32 NewMarked = (bCtrlToggle && CanEditManipulatorSet()) ? HoveredManipulator : INDEX_NONE;
	if (NewMarked == MarkedManipulator)
	{
		return;
	}

	if (ManipulatorComponents.IsValidIndex(MarkedManipulator))
	{
		SetManipulatorMarked(ManipulatorComponents[MarkedManipulator], false);
	}
	if (ManipulatorComponents.IsValidIndex(NewMarked))
	{
		SetManipulatorMarked(ManipulatorComponents[NewMarked], true);
	}
	MarkedManipulator = NewMarked;
}