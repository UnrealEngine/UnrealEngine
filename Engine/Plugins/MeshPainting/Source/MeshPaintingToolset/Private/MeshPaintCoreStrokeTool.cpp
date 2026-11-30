// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintCoreStrokeTool.h"

#include "BaseBehaviors/SingleKeyCaptureBehavior.h"
#include "BaseGizmos/BrushStampIndicator.h"
#include "Components/MeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/HitResult.h"
#include "EngineDefines.h"
#include "Framework/Application/SlateApplication.h"
#include "IMeshPaintComponentAdapter.h"
#include "InputCoreTypes.h"
#include "InputState.h"
#include "InteractiveToolManager.h"
#include "Internationalization/Text.h"
#include "Math/BoxSphereBounds.h"
#include "Math/UnrealMathUtility.h"
#include "MeshPaintHelpers.h"
#include "MeshPaintSession.h"
#include "ToolContextInterfaces.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPaintCoreStrokeTool)

#define LOCTEXT_NAMESPACE "MeshPaintCoreStrokeTool"

namespace UE::MeshPaintingToolset::Private
{
	/** Modifier id of the key that cancels a stroke. The base tool uses 1 and 2 for Shift and Ctrl. */
	static const int CancelStrokeModifier = 3;
}

void UMeshPaintCoreStrokeToolBase::Setup()
{
	Super::Setup();

	// Escape is captured only during a drag, where it drops the stroke and does not reach the editor, which would deselect.
	// Outside a drag it is left to the editor.
	USingleKeyCaptureBehavior* CancelStrokeBehavior = NewObject<USingleKeyCaptureBehavior>(this);
	CancelStrokeBehavior->Initialize(static_cast<IClickDragBehaviorTarget*>(this), UE::MeshPaintingToolset::Private::CancelStrokeModifier, EKeys::Escape);
	CancelStrokeBehavior->ModifierCheckFunc = [WeakTool = TWeakObjectPtr<UMeshPaintCoreStrokeToolBase>(this)](FInputDeviceState const& InInput)
	{
		UMeshPaintCoreStrokeToolBase const* Tool = WeakTool.Get();
		return Tool != nullptr && Tool->bInDrag;
	};
	AddInputBehavior(CancelStrokeBehavior);

	Session = MakePimpl<UE::MeshPaintingCore::FMeshPaintSession>();

	if (UMeshPaintingSubsystem* MeshPaintingSubsystem = GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>())
	{
		MeshPaintingSubsystem->Refresh();
	}

	GetToolManager()->DisplayMessage(GetStartMessage(), EToolMessageLevel::UserNotification);
}

void UMeshPaintCoreStrokeToolBase::Shutdown(EToolShutdownType ShutdownType)
{
	// A stroke that is still running belongs to a drag that never ended, so its paint is dropped.
	CancelStroke();

	// The session goes before what its paint geometry was built from.
	Session.Reset();
	OnSessionReleased();

	TargetComponents.Empty();

	if (UMeshPaintingSubsystem* MeshPaintingSubsystem = GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>())
	{
		MeshPaintingSubsystem->Refresh();
	}

	Super::Shutdown(ShutdownType);
}

void UMeshPaintCoreStrokeToolBase::Render(IToolsContextRenderAPI* RenderAPI)
{
	Super::Render(RenderAPI);

	if (BrushStampIndicator != nullptr)
	{
		BrushStampIndicator->bDrawIndicatorLines = bBrushOnSurface;
	}
}

void UMeshPaintCoreStrokeToolBase::OnTick(float DeltaTime)
{
	Super::OnTick(DeltaTime);

	UMeshPaintingSubsystem* MeshPaintingSubsystem = GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>();
	if (MeshPaintingSubsystem == nullptr || !Session.IsValid())
	{
		return;
	}

	// Ticked before the recache, so that what a tool rebuilds for its targets is there in the same frame.
	if (TickTargets())
	{
		MeshPaintingSubsystem->Refresh();
	}

	if (MeshPaintingSubsystem->bNeedsRecache)
	{
		RecacheTargets(*MeshPaintingSubsystem);
	}

	ApplyPendingInput();

	Session->Tick();
}

FInputRayHit UMeshPaintCoreStrokeToolBase::CanBeginClickDragSequence(const FInputDeviceRay& PressPos)
{
	// Let Ctrl+click reach the level editor so it can toggle selection, including on meshes we can paint.
	// GetCtrlToggle() is only refreshed by hover, so it is stale if Ctrl was pressed without moving the mouse.
	if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetModifierKeys().IsControlDown())
	{
		return FInputRayHit();
	}

	return Super::CanBeginClickDragSequence(PressPos);
}

void UMeshPaintCoreStrokeToolBase::OnBeginDrag(const FRay& Ray)
{
	Super::OnBeginDrag(Ray);
	bInDrag = true;

	// A drag that began before the last one ended cleanly must not leave its stroke open.
	CancelStroke();

	const TArray<UMeshComponent*> Components = GetTargetComponents();
	if (!Session.IsValid() || Components.IsEmpty())
	{
		return;
	}

	// The whole stroke paints or erases, whatever happens to Shift during the drag.
	bStrokeErases = GetShiftToggle();

	// Read when a stroke starts, like the brush, so a change during a drag applies from the next stroke.
	OnStrokeStarting();

	Stroke = MakeStroke(Components, MakeBrush(), GetStrokeDescription());
	DabPlacer.Reset();

	// The press point gets the first dab on the next tick.
	PendingRays.Reset();
	PendingRays.Add(Ray);
	bHasLastRay = false;
	bLastRayHit = false;
	LastHitDistance = 0.0;
}

void UMeshPaintCoreStrokeToolBase::OnUpdateDrag(const FRay& Ray)
{
	// The base class is not called: it traces on every mouse event to move the brush indicator, and the tick does that from the traces of the stroke.
	if (Stroke.IsValid())
	{
		PendingRays.Add(Ray);
	}
}

void UMeshPaintCoreStrokeToolBase::OnEndDrag(const FRay& Ray)
{
	Super::OnEndDrag(Ray);
	bInDrag = false;

	if (Stroke.IsValid())
	{
		PendingRays.Add(Ray);
	}
	EndStroke();
}

void UMeshPaintCoreStrokeToolBase::OnCancelDrag()
{
	Super::OnCancelDrag();
	bInDrag = false;
	CancelStroke();
}

void UMeshPaintCoreStrokeToolBase::OnUpdateModifierState(int ModifierID, bool bIsOn)
{
	if (ModifierID == UE::MeshPaintingToolset::Private::CancelStrokeModifier)
	{
		if (bIsOn)
		{
			CancelStroke();
		}
		return;
	}

	Super::OnUpdateModifierState(ModifierID, bIsOn);
}

bool UMeshPaintCoreStrokeToolBase::HitTest(const FRay& Ray, FHitResult& OutHit)
{
	const TArray<FMeshPaintTraceHit> Hits = TraceRays(MakeArrayView(&Ray, 1));
	bBrushOnSurface = Hits.Num() == 1 && Hits[0].bHit;
	if (!bBrushOnSurface)
	{
		return false;
	}

	FMeshPaintTraceHit const& Hit = Hits[0];
	OutHit = FHitResult();
	OutHit.bBlockingHit = true;
	OutHit.Component = Hit.Component;
	OutHit.Location = Hit.Location;
	OutHit.ImpactPoint = Hit.Location;
	OutHit.Normal = Hit.Normal;
	OutHit.ImpactNormal = Hit.Normal;
	OutHit.Distance = Hit.Distance;
	return true;
}

double UMeshPaintCoreStrokeToolBase::EstimateMaximumTargetDimension()
{
	if (UMeshPaintingSubsystem const* MeshPaintingSubsystem = GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>())
	{
		FBoxSphereBounds::Builder ExtentsBuilder;
		for (UMeshComponent const* SelectedComponent : MeshPaintingSubsystem->GetSelectedMeshComponents())
		{
			ExtentsBuilder += SelectedComponent->Bounds;
		}

		if (ExtentsBuilder.IsValid())
		{
			return FBoxSphereBounds(ExtentsBuilder).BoxExtent.GetAbsMax();
		}
	}

	return Super::EstimateMaximumTargetDimension();
}

void UMeshPaintCoreStrokeToolBase::SwapColors()
{
}

void UMeshPaintCoreStrokeToolBase::FillSelection()
{
	// The stroke of a drag owns the working state and the open transaction until the drag ends.
	if (Stroke.IsValid())
	{
		return;
	}

	const TArray<UMeshComponent*> Components = GetTargetComponents();
	if (!Session.IsValid() || Components.IsEmpty())
	{
		return;
	}

	OnStrokeStarting();

	// The fill never samples the alpha, and handing it over would decode it for a spline or instanced mesh.
	FMeshPaintBrush FillBrush = MakeBrush();
	FillBrush.Alpha = nullptr;
	TPimplPtr<FMeshPaintStroke> FillStroke = MakeStroke(Components, FillBrush, GetFillDescription());
	if (!FillStroke.IsValid())
	{
		return;
	}

	FillStroke->Fill();
	FillStroke->UpdatePreview();
	FillStroke->End();
	StrokeCommittedDelegate.Broadcast();

	GetToolManager()->PostInvalidation();
}

float UMeshPaintCoreStrokeToolBase::GetDabSpacingFraction() const
{
	return 0.25f;
}

bool UMeshPaintCoreStrokeToolBase::ShouldFollowPath() const
{
	return false;
}

int32 UMeshPaintCoreStrokeToolBase::GetPaintLODIndex() const
{
	return 0;
}

bool UMeshPaintCoreStrokeToolBase::IsTargetComponent(UMeshComponent* InComponent, TSharedPtr<IMeshPaintComponentAdapter> const& InAdapter) const
{
	return IsMeshAdapterSupported(InAdapter);
}

bool UMeshPaintCoreStrokeToolBase::TickTargets()
{
	return false;
}

void UMeshPaintCoreStrokeToolBase::OnTargetsRecaching(UMeshPaintingSubsystem& InOutSubsystem)
{
}

void UMeshPaintCoreStrokeToolBase::OnTargetsRecached()
{
}

void UMeshPaintCoreStrokeToolBase::OnStrokeStarting()
{
}

void UMeshPaintCoreStrokeToolBase::OnDabsApplied(TConstArrayView<FMeshPaintTraceHit> InHits)
{
}

void UMeshPaintCoreStrokeToolBase::OnSessionReleased()
{
}

FText UMeshPaintCoreStrokeToolBase::GetStartMessage() const
{
	return FText::GetEmpty();
}

FText UMeshPaintCoreStrokeToolBase::GetStrokeDescription() const
{
	return LOCTEXT("StrokeTransaction", "Paint");
}

FText UMeshPaintCoreStrokeToolBase::GetFillDescription() const
{
	return LOCTEXT("FillTransaction", "Fill");
}

void UMeshPaintCoreStrokeToolBase::RecacheTargets(UMeshPaintingSubsystem& InOutSubsystem)
{
	// Must run before any paint geometry is built.
	OnTargetsRecaching(InOutSubsystem);

	// The mode's actions and the paint visualization read the subsystem's paintable components and adapters, as with the other paint tools.
	InOutSubsystem.ClearPaintableMeshComponents();
	InOutSubsystem.CacheSelectionData(GetPaintLODIndex(), 0);

	TargetComponents.Reset();
	for (UMeshComponent* MeshComponent : InOutSubsystem.GetPaintableMeshComponents())
	{
		if (IsTargetComponent(MeshComponent, InOutSubsystem.GetAdapterForComponent(MeshComponent)))
		{
			TargetComponents.Add(MeshComponent);
		}
	}

	// Without a target the suggestion stays the one of the last targets.
	if (!TargetComponents.IsEmpty())
	{
		UpdateSuggestedRadius();
	}

	if (Session.IsValid())
	{
		Session->SetComponents(GetTargetComponents());
		Session->InvalidateGeometry();
	}

	OnTargetsRecached();
}

TArray<UMeshComponent*> UMeshPaintCoreStrokeToolBase::GetTargetComponents() const
{
	TArray<UMeshComponent*> Components;
	Components.Reserve(TargetComponents.Num());
	for (TWeakObjectPtr<UMeshComponent> const& TargetComponent : TargetComponents)
	{
		if (UMeshComponent* Component = TargetComponent.Get())
		{
			Components.Add(Component);
		}
	}
	return Components;
}

double UMeshPaintCoreStrokeToolBase::GetDabSpacing() const
{
	return (double)BrushProperties->Radius * (double)FMath::Clamp(GetDabSpacingFraction(), 0.05f, 2.0f);
}

TArray<FMeshPaintTraceHit> UMeshPaintCoreStrokeToolBase::TraceRays(TConstArrayView<FRay> InRays)
{
	TArray<FMeshPaintTraceHit> Hits;

	const TArray<UMeshComponent*> Components = GetTargetComponents();
	if (!Session.IsValid() || Components.IsEmpty())
	{
		Hits.SetNum(InRays.Num());
		return Hits;
	}

	TArray<FVector> RayStarts;
	TArray<FVector> RayEnds;
	RayStarts.Reserve(InRays.Num());
	RayEnds.Reserve(InRays.Num());
	for (FRay const& Ray : InRays)
	{
		RayStarts.Add(Ray.Origin);
		RayEnds.Add(Ray.Origin + Ray.Direction * HALF_WORLD_MAX);
	}

	// Against the geometry that is painted, which is also what the viewport shows when a tool paints another LOD than 0.
	Hits = UE::MeshPaintingCore::TraceComponents(*Session, Components, RayStarts, RayEnds, GetPaintLODIndex());
	// One hit per ray is what the callers index by.
	Hits.SetNum(InRays.Num());
	return Hits;
}

void UMeshPaintCoreStrokeToolBase::TraceTowardRay(FRay const& InNewRay, const double InSpacing, TArray<FMeshPaintTraceHit>& InOutHits)
{
	// The new ray is traced first: how far its hit is from the last one tells how many rays are needed in between.
	TArray<FMeshPaintTraceHit> NewHits = TraceRays(MakeArrayView(&InNewRay, 1));
	if (bHasLastRay)
	{
		// Off the mesh there is no hit to measure from, so the cursor move at the depth of the last hit stands in.
		const double MoveDistance = (bLastRayHit && NewHits[0].bHit)
			? FVector::Distance(LastHitLocation, NewHits[0].Location)
			: FVector::Distance(LastRay.PointAt(LastHitDistance), InNewRay.PointAt(LastHitDistance));

		const int32 NumSteps = UE::MeshPaintingToolset::ComputeNumTraceSteps(MoveDistance, InSpacing, (double)BrushProperties->Radius);
		if (NumSteps > 1)
		{
			TArray<FRay> InBetweenRays;
			InBetweenRays.Reserve(NumSteps - 1);
			for (int32 StepIndex = 1; StepIndex < NumSteps; ++StepIndex)
			{
				const double Alpha = (double)StepIndex / (double)NumSteps;
				InBetweenRays.Emplace(FMath::Lerp(LastRay.Origin, InNewRay.Origin, Alpha), FMath::Lerp(LastRay.Direction, InNewRay.Direction, Alpha));
			}
			InOutHits.Append(TraceRays(InBetweenRays));
		}
	}

	FMeshPaintTraceHit const& NewHit = NewHits[0];
	LastRay = InNewRay;
	bHasLastRay = true;
	bLastRayHit = NewHit.bHit;
	bBrushOnSurface = NewHit.bHit;
	if (NewHit.bHit)
	{
		LastHitLocation = NewHit.Location;
		LastHitDistance = NewHit.Distance;

		UpdateBrushStamp(NewHit.Location, NewHit.Normal, NewHit.Distance);
	}
	InOutHits.Append(MoveTemp(NewHits));
}

UE::MeshPaintingToolset::FMeshPaintDabOrientation UMeshPaintCoreStrokeToolBase::GetDabOrientation() const
{
	UE::MeshPaintingToolset::FMeshPaintDabOrientation Orientation;
	Orientation.bFollowPath = ShouldFollowPath();

	FViewCameraState CameraState;
	GetToolManager()->GetContextQueriesAPI()->GetCurrentViewState(CameraState);
	Orientation.ViewUp = CameraState.Up();
	return Orientation;
}

void UMeshPaintCoreStrokeToolBase::ApplyPendingInput(const bool bInEndOfStroke)
{
	if (!Stroke.IsValid() || (PendingRays.IsEmpty() && !bInEndOfStroke))
	{
		return;
	}

	const double Spacing = GetDabSpacing();
	TArray<FMeshPaintTraceHit> Hits;
	for (FRay const& Ray : PendingRays)
	{
		TraceTowardRay(Ray, Spacing, Hits);
	}
	PendingRays.Reset();

	const UE::MeshPaintingToolset::FMeshPaintDabOrientation Orientation = GetDabOrientation();
	TArray<FMeshPaintDab> Dabs;
	DabPlacer.AddHits(Hits, Spacing, bStrokeErases, Orientation, Dabs);
	if (bInEndOfStroke)
	{
		DabPlacer.Flush(Orientation, Dabs);
	}
	if (Dabs.IsEmpty())
	{
		return;
	}

	// The brush hotkeys work during a drag, the change applies from these dabs on.
	Stroke->SetBrush(MakeBrush());
	Stroke->ApplyDabs(Dabs);
	Stroke->UpdatePreview();

	OnDabsApplied(Hits);
	GetToolManager()->PostInvalidation();
}

void UMeshPaintCoreStrokeToolBase::EndStroke()
{
	if (!Stroke.IsValid())
	{
		return;
	}

	// The last cursor move of the drag has not had its tick yet.
	ApplyPendingInput(true);

	Stroke->End();
	Stroke.Reset();
	PendingRays.Reset();
	bHasLastRay = false;
	StrokeCommittedDelegate.Broadcast();

	GetToolManager()->PostInvalidation();
}

void UMeshPaintCoreStrokeToolBase::CancelStroke()
{
	if (!Stroke.IsValid())
	{
		return;
	}

	Stroke->Cancel();
	Stroke.Reset();
	DabPlacer.Reset();
	PendingRays.Reset();
	bHasLastRay = false;

	GetToolManager()->PostInvalidation();
}

#undef LOCTEXT_NAMESPACE
