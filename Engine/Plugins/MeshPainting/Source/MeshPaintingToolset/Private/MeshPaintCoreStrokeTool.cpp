// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "MeshPaintSelection.h"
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
	// Before Super::Setup, which sizes the first brush from the selection's bounds.
	Selection = UE::MeshPaintingToolset::FindSelection(GetToolManager());
	if (Selection == nullptr)
	{
		OwnSelection = MakePimpl<UE::MeshPaintingToolset::FMeshPaintSelection>();
		Selection = OwnSelection.Get();
	}
	Session = &Selection->GetSession();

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

	Selection->Refresh();

	GetToolManager()->DisplayMessage(GetStartMessage(), EToolMessageLevel::UserNotification);
}

void UMeshPaintCoreStrokeToolBase::Shutdown(EToolShutdownType ShutdownType)
{
	// A stroke that is still running belongs to a drag that never ended, so its paint is dropped.
	CancelStroke();

	// The session is emptied before what its paint geometry was built from goes.
	if (Session != nullptr)
	{
		Session->Reset();
	}
	OnSessionReleased();

	TargetComponents.Empty();

	if (Selection != nullptr)
	{
		Selection->Refresh();
	}
	Session = nullptr;
	Selection = nullptr;
	OwnSelection.Reset();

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

	if (Selection == nullptr || Session == nullptr)
	{
		return;
	}

	// Ticked before the recache, so that what a tool rebuilds for its targets is there in the same frame.
	if (TickTargets())
	{
		Selection->Refresh();
	}

	if (Selection->NeedsRecache())
	{
		RecacheTargets(*Selection);
	}

	ApplyPendingInput(false, (double)DeltaTime);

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
	if (Session == nullptr || Components.IsEmpty())
	{
		return;
	}

	// The whole stroke paints or erases, whatever happens to Shift during the drag.
	bStrokeErases = GetShiftToggle();

	// Read when a stroke starts, like the brush, so a change during a drag applies from the next stroke.
	OnStrokeStarting();

	Stroke = MakeStroke(Components, MakeBrush(), GetStrokeDescription());
	DabPlacer.Reset();
	Tracer.Reset();
	Airbrush.Reset();
	CursorHit.Reset();
	LastDabTangent.Reset();

	// The press point gets the first dab on the next tick.
	PendingRays.Reset();
	PendingRays.Add(Ray);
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
	if (Selection != nullptr)
	{
		FBoxSphereBounds::Builder ExtentsBuilder;
		for (UMeshComponent const* SelectedComponent : Selection->GetSelectedComponents())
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
	if (Session == nullptr || Components.IsEmpty())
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
	FillStroke->End(MakeCommitAction());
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

void UMeshPaintCoreStrokeToolBase::OnTargetsRecaching(UE::MeshPaintingToolset::FMeshPaintSelection& InOutSelection)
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

void UMeshPaintCoreStrokeToolBase::RecacheTargets(UE::MeshPaintingToolset::FMeshPaintSelection& InOutSelection)
{
	// Must run before any paint geometry is built.
	OnTargetsRecaching(InOutSelection);

	// The mode's actions and the paint visualization read the selection's paintable components and adapters. Caching
	// drops the old paint geometry of the session and builds the adapters the strokes then reuse.
	InOutSelection.ClearPaintableComponents();
	InOutSelection.CacheSelectionData(GetPaintLODIndex());

	TargetComponents.Reset();
	for (UMeshComponent* MeshComponent : InOutSelection.GetPaintableComponents())
	{
		if (IsTargetComponent(MeshComponent, InOutSelection.GetAdapterForComponent(MeshComponent)))
		{
			TargetComponents.Add(MeshComponent);
		}
	}

	// Without a target the suggestion stays the one of the last targets.
	if (!TargetComponents.IsEmpty())
	{
		UpdateSuggestedRadius();
	}

	if (Session != nullptr)
	{
		Session->SetComponents(GetTargetComponents());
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
	if (Session == nullptr || Components.IsEmpty())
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

UE::MeshPaintingToolset::FMeshPaintDabOrientation UMeshPaintCoreStrokeToolBase::GetDabOrientation() const
{
	UE::MeshPaintingToolset::FMeshPaintDabOrientation Orientation;
	Orientation.bFollowPath = ShouldFollowPath();

	FViewCameraState CameraState;
	GetToolManager()->GetContextQueriesAPI()->GetCurrentViewState(CameraState);
	Orientation.ViewUp = CameraState.Up();
	return Orientation;
}

bool UMeshPaintCoreStrokeToolBase::IsAirbrushEnabled() const
{
	return false;
}

FMeshPaintCommitAction UMeshPaintCoreStrokeToolBase::MakeCommitAction() const
{
	return nullptr;
}

TOptional<FMeshPaintDab> UMeshPaintCoreStrokeToolBase::MakeCursorDab(UE::MeshPaintingToolset::FMeshPaintDabOrientation const& InOrientation) const
{
	if (!CursorHit.IsSet())
	{
		return TOptional<FMeshPaintDab>();
	}
	FMeshPaintDab Dab;
	Dab.Location = CursorHit->Location;
	Dab.Normal = CursorHit->Normal;
	Dab.Tangent = (InOrientation.bFollowPath && LastDabTangent.IsSet()) ? LastDabTangent.GetValue() : InOrientation.ViewUp;
	Dab.bErase = bStrokeErases;
	return Dab;
}

void UMeshPaintCoreStrokeToolBase::ApplyPendingInput(const bool bInEndOfStroke, const double InDeltaSeconds)
{
	const bool bAirbrushing = IsAirbrushEnabled() && !bInEndOfStroke;
	if (!Stroke.IsValid() || (PendingRays.IsEmpty() && !bInEndOfStroke && !bAirbrushing))
	{
		return;
	}

	const double Spacing = GetDabSpacing();
	TArray<FMeshPaintTraceHit> Hits;
	for (FRay const& Ray : PendingRays)
	{
		const FMeshPaintTraceHit NewHit = Tracer.AddRay(Ray, Spacing, (double)BrushProperties->Radius, [this](TConstArrayView<FRay> InRays)
		{
			return TraceRays(InRays);
		}, Hits);
		bBrushOnSurface = NewHit.bHit;
		CursorHit.Reset();
		if (NewHit.bHit)
		{
			CursorHit = NewHit;
			UpdateBrushStamp(NewHit.Location, NewHit.Normal, NewHit.Distance);
		}
	}
	PendingRays.Reset();

	const UE::MeshPaintingToolset::FMeshPaintDabOrientation Orientation = GetDabOrientation();
	TArray<FMeshPaintDab> Dabs;
	DabPlacer.AddHits(Hits, Spacing, bStrokeErases, Orientation, Dabs);
	if (bInEndOfStroke)
	{
		DabPlacer.Flush(Orientation, Dabs);
	}
	if (!Dabs.IsEmpty())
	{
		Airbrush.NotifyDabPlaced();
	}
	else if (bAirbrushing)
	{
		Airbrush.AddTime(InDeltaSeconds, UE::MeshPaintingToolset::FMeshPaintAirbrush::GetDabsPerSecond(GetDabSpacingFraction()), MakeCursorDab(Orientation), Dabs);
	}
	if (Dabs.IsEmpty())
	{
		return;
	}
	LastDabTangent = Dabs.Last().Tangent;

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

	Stroke->End(MakeCommitAction());
	Stroke.Reset();
	PendingRays.Reset();
	Tracer.Reset();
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
	Tracer.Reset();

	GetToolManager()->PostInvalidation();
}

#undef LOCTEXT_NAMESPACE
