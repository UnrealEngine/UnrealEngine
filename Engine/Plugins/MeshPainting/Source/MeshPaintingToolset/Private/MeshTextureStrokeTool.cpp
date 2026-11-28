// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshTextureStrokeTool.h"

#include "BaseBehaviors/SingleKeyCaptureBehavior.h"
#include "BaseGizmos/BrushStampIndicator.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/MeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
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
#include "MeshPaintNaniteFallbackOverride.h"
#include "MeshPaintSession.h"
#include "MeshPaintTargetBackend.h"
#include "ToolContextInterfaces.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshTextureStrokeTool)

#define LOCTEXT_NAMESPACE "MeshTextureStrokeTool"

namespace UE::MeshPaintingToolset::Private
{
	/** Modifier id of the key that cancels a stroke. The base tool uses 1 and 2 for Shift and Ctrl. */
	static const int CancelStrokeModifier = 3;
}

/*
 * ToolBuilder
 */

bool UMeshTextureStrokeToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	UMeshPaintingSubsystem const* MeshPaintingSubsystem = GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>();
	if (MeshPaintingSubsystem == nullptr || !MeshPaintingSubsystem->GetSelectionSupportsTextureColorPaint())
	{
		return false;
	}

	// A stroke on the CPU backend only shows when it ends, so the tool does not start without a registered backend.
	return UE::MeshPaintingCore::IsRegisteredBackendAvailable(EMeshPaintStrokeTarget::MeshPaintTexture);
}

UInteractiveTool* UMeshTextureStrokeToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	return NewObject<UMeshTextureStrokeTool>(SceneState.ToolManager);
}

/*
 * Tool
 */

UMeshTextureStrokeTool::UMeshTextureStrokeTool()
{
	PropertyClass = UMeshTextureStrokeToolProperties::StaticClass();
}

void UMeshTextureStrokeTool::Setup()
{
	Super::Setup();

	StrokeProperties = Cast<UMeshTextureStrokeToolProperties>(BrushProperties);

	// Escape is captured only during a drag, where it drops the stroke and does not reach the editor, which would deselect.
	// Outside a drag it is left to the editor.
	USingleKeyCaptureBehavior* CancelStrokeBehavior = NewObject<USingleKeyCaptureBehavior>(this);
	CancelStrokeBehavior->Initialize(static_cast<IClickDragBehaviorTarget*>(this), UE::MeshPaintingToolset::Private::CancelStrokeModifier, EKeys::Escape);
	CancelStrokeBehavior->ModifierCheckFunc = [WeakTool = TWeakObjectPtr<UMeshTextureStrokeTool>(this)](FInputDeviceState const& InInput)
	{
		UMeshTextureStrokeTool const* Tool = WeakTool.Get();
		return Tool != nullptr && Tool->bInDrag;
	};
	AddInputBehavior(CancelStrokeBehavior);

	Session = MakePimpl<UE::MeshPaintingCore::FMeshPaintSession>();
	NaniteFallbackOverride = MakePimpl<FMeshPaintNaniteFallbackOverride>();

	if (UMeshPaintingSubsystem* MeshPaintingSubsystem = GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>())
	{
		MeshPaintingSubsystem->Refresh();
	}

	GetToolManager()->DisplayMessage(
		LOCTEXT("OnStartTextureStrokeTool", "Paint colors to the Mesh Paint Texture object stored on mesh components. Hold Shift to paint the erase color."),
		EToolMessageLevel::UserNotification);
}

void UMeshTextureStrokeTool::Shutdown(EToolShutdownType ShutdownType)
{
	// A stroke that is still running belongs to a drag that never ended, so its paint is dropped.
	CancelStroke();

	// The session goes before the Nanite duplicates its paint geometry was built from.
	Session.Reset();
	NaniteFallbackOverride.Reset();

	TargetComponents.Empty();

	if (UMeshPaintingSubsystem* MeshPaintingSubsystem = GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>())
	{
		MeshPaintingSubsystem->Refresh();
	}

	Super::Shutdown(ShutdownType);
}

void UMeshTextureStrokeTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	Super::Render(RenderAPI);

	if (BrushStampIndicator != nullptr)
	{
		BrushStampIndicator->bDrawIndicatorLines = bBrushOnSurface;
	}
}

void UMeshTextureStrokeTool::OnTick(float DeltaTime)
{
	Super::OnTick(DeltaTime);

	UMeshPaintingSubsystem* MeshPaintingSubsystem = GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>();
	if (MeshPaintingSubsystem == nullptr || !Session.IsValid())
	{
		return;
	}

	// Ticked before the recache, so that a rebuilt mesh gets a new duplicate and new paint geometry in the same frame.
	if (NaniteFallbackOverride.IsValid() && NaniteFallbackOverride->Tick())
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

void UMeshTextureStrokeTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	Super::OnPropertyModified(PropertySet, Property);

	if (Property != nullptr && Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMeshTextureStrokeToolProperties, bUseFullDetailNaniteFallback))
	{
		// The next tick recaches the targets, which builds or releases the duplicates and drops the paint geometry.
		if (UMeshPaintingSubsystem* MeshPaintingSubsystem = GEngine->GetEngineSubsystem<UMeshPaintingSubsystem>())
		{
			MeshPaintingSubsystem->Refresh();
		}
	}
}

FInputRayHit UMeshTextureStrokeTool::CanBeginClickDragSequence(const FInputDeviceRay& PressPos)
{
	// Let Ctrl+click reach the level editor so it can toggle selection, including on meshes we can paint.
	// GetCtrlToggle() is only refreshed by hover, so it is stale if Ctrl was pressed without moving the mouse.
	if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetModifierKeys().IsControlDown())
	{
		return FInputRayHit();
	}

	return Super::CanBeginClickDragSequence(PressPos);
}

void UMeshTextureStrokeTool::OnBeginDrag(const FRay& Ray)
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
	if (StrokeProperties != nullptr)
	{
		Session->SetSeamGutterTexels(StrokeProperties->SeamGutter);
	}

	Stroke = MakePimpl<FMeshPaintStroke>(Components, EMeshPaintStrokeTarget::MeshPaintTexture, MakeBrush(), LOCTEXT("TextureStrokeTransaction", "Texture Paint"), Session.Get());
	DabPlacer.Reset();

	// The press point gets the first dab on the next tick.
	PendingRays.Reset();
	PendingRays.Add(Ray);
	bHasLastRay = false;
	bLastRayHit = false;
	LastHitDistance = 0.0;
}

void UMeshTextureStrokeTool::OnUpdateDrag(const FRay& Ray)
{
	// The base class is not called: it traces on every mouse event to move the brush indicator, and the tick does that from the traces of the stroke.
	if (Stroke.IsValid())
	{
		PendingRays.Add(Ray);
	}
}

void UMeshTextureStrokeTool::OnEndDrag(const FRay& Ray)
{
	Super::OnEndDrag(Ray);
	bInDrag = false;

	if (Stroke.IsValid())
	{
		PendingRays.Add(Ray);
	}
	EndStroke();
}

void UMeshTextureStrokeTool::OnCancelDrag()
{
	Super::OnCancelDrag();
	bInDrag = false;
	CancelStroke();
}

void UMeshTextureStrokeTool::OnUpdateModifierState(int ModifierID, bool bIsOn)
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

bool UMeshTextureStrokeTool::HitTest(const FRay& Ray, FHitResult& OutHit)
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

double UMeshTextureStrokeTool::EstimateMaximumTargetDimension()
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

bool UMeshTextureStrokeTool::IsMeshAdapterSupported(TSharedPtr<IMeshPaintComponentAdapter> MeshAdapter) const
{
	return MeshAdapter.IsValid() && MeshAdapter->SupportsTextureColorPaint();
}

void UMeshTextureStrokeTool::GetModifiedTexturesToSave(TArray<UObject*>& OutTexturesToSave) const
{
	// Every modified texture of the selection, as the first generation tool does. A list of what this tool painted would
	// be lost when the tool restarts, which happens whenever the palette tab is left and entered again.
	for (UMeshComponent const* Component : GetTargetComponents())
	{
		UTexture* Texture = Component->GetMeshPaintTexture();
		if (Texture != nullptr && Texture->GetOutermost()->IsDirty())
		{
			OutTexturesToSave.AddUnique(Texture);
		}
	}
}

void UMeshTextureStrokeTool::SwapColors()
{
	if (StrokeProperties == nullptr)
	{
		return;
	}

	StrokeProperties->Modify();
	Swap(StrokeProperties->PaintColor, StrokeProperties->EraseColor);
}

void UMeshTextureStrokeTool::FillSelection()
{
	// The stroke of a drag owns the working textures and the open transaction until the drag ends.
	if (Stroke.IsValid())
	{
		return;
	}

	const TArray<UMeshComponent*> Components = GetTargetComponents();
	if (!Session.IsValid() || Components.IsEmpty())
	{
		return;
	}

	if (StrokeProperties != nullptr)
	{
		Session->SetSeamGutterTexels(StrokeProperties->SeamGutter);
	}

	// The fill never samples the alpha, and handing it over would decode it for a spline or instanced mesh.
	FMeshPaintBrush FillBrush = MakeBrush();
	FillBrush.Alpha = nullptr;
	FMeshPaintStroke FillStroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, FillBrush, LOCTEXT("FillTextureTransaction", "Fill Texture"), Session.Get());
	FillStroke.Fill();
	FillStroke.UpdatePreview();
	FillStroke.End();

	GetToolManager()->PostInvalidation();
}

void UMeshTextureStrokeTool::RecacheTargets(UMeshPaintingSubsystem& InOutSubsystem)
{
	// Must run before any paint geometry is built, so that it is built from the duplicates.
	if (NaniteFallbackOverride.IsValid())
	{
		TArray<UStaticMesh*> StaticMeshes;
		if (StrokeProperties != nullptr && StrokeProperties->bUseFullDetailNaniteFallback)
		{
			for (UMeshComponent* MeshComponent : InOutSubsystem.GetSelectedMeshComponents())
			{
				UStaticMeshComponent const* StaticMeshComponent = Cast<UStaticMeshComponent>(MeshComponent);
				if (StaticMeshComponent != nullptr && !StaticMeshComponent->HasAnyFlags(RF_Transient) && StaticMeshComponent->GetStaticMesh() != nullptr)
				{
					StaticMeshes.AddUnique(StaticMeshComponent->GetStaticMesh());
				}
			}
		}
		NaniteFallbackOverride->SetOverriddenMeshes(StaticMeshes);
	}

	// The mode's actions and the paint visualization read the subsystem's paintable components and adapters, as with the other paint tools.
	InOutSubsystem.ClearPaintableMeshComponents();
	InOutSubsystem.CacheSelectionData(0, 0);

	TargetComponents.Reset();
	for (UMeshComponent* MeshComponent : InOutSubsystem.GetPaintableMeshComponents())
	{
		if (IsMeshAdapterSupported(InOutSubsystem.GetAdapterForComponent(MeshComponent)))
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
}

TArray<UMeshComponent*> UMeshTextureStrokeTool::GetTargetComponents() const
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

FMeshPaintBrush UMeshTextureStrokeTool::MakeBrush() const
{
	FMeshPaintBrush Brush;
	Brush.Radius = BrushProperties->Radius;
	// The strength is the opacity of the stroke. It is not squared as the other paint tools do, because dabs don't add up.
	Brush.Strength = BrushProperties->Strength;
	Brush.Falloff = 1.0f - BrushProperties->Hardness;
	if (StrokeProperties != nullptr)
	{
		Brush.PaintColor = StrokeProperties->PaintColor;
		Brush.EraseColor = StrokeProperties->EraseColor;
		Brush.bWriteRed = StrokeProperties->bWriteRed;
		Brush.bWriteGreen = StrokeProperties->bWriteGreen;
		Brush.bWriteBlue = StrokeProperties->bWriteBlue;
		Brush.bWriteAlpha = StrokeProperties->bWriteAlpha;
		Brush.bOnlyFrontFacing = StrokeProperties->bOnlyFrontFacing;
		Brush.BackfaceAngle = StrokeProperties->BackfaceAngle;
		Brush.Flow = StrokeProperties->Flow;
		Brush.Alpha = StrokeProperties->Alpha;
		Brush.AlphaAngle = StrokeProperties->AlphaAngle;
	}
	return Brush;
}

double UMeshTextureStrokeTool::GetDabSpacing() const
{
	const float SpacingFraction = (StrokeProperties != nullptr) ? FMath::Clamp(StrokeProperties->DabSpacing, 0.05f, 2.0f) : 0.25f;
	return (double)BrushProperties->Radius * SpacingFraction;
}

TArray<FMeshPaintTraceHit> UMeshTextureStrokeTool::TraceRays(TConstArrayView<FRay> InRays)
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

	Hits = UE::MeshPaintingCore::TraceComponents(*Session, Components, RayStarts, RayEnds);
	// One hit per ray is what the callers index by.
	Hits.SetNum(InRays.Num());
	return Hits;
}

void UMeshTextureStrokeTool::TraceTowardRay(FRay const& InNewRay, const double InSpacing, TArray<FMeshPaintTraceHit>& InOutHits)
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

UE::MeshPaintingToolset::FMeshPaintDabOrientation UMeshTextureStrokeTool::GetDabOrientation() const
{
	UE::MeshPaintingToolset::FMeshPaintDabOrientation Orientation;
	if (StrokeProperties != nullptr)
	{
		Orientation.bFollowPath = StrokeProperties->bFollowPath;
	}

	FViewCameraState CameraState;
	GetToolManager()->GetContextQueriesAPI()->GetCurrentViewState(CameraState);
	Orientation.ViewUp = CameraState.Up();
	return Orientation;
}

void UMeshTextureStrokeTool::ApplyPendingInput(const bool bInEndOfStroke)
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

	NotifyIfPaintedWithoutPreview(Hits);
	GetToolManager()->PostInvalidation();
}

void UMeshTextureStrokeTool::EndStroke()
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

	GetToolManager()->PostInvalidation();
}

void UMeshTextureStrokeTool::CancelStroke()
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

void UMeshTextureStrokeTool::NotifyIfPaintedWithoutPreview(TConstArrayView<FMeshPaintTraceHit> InHits)
{
	if (bNotifiedPaintWithoutPreview)
	{
		return;
	}

	// Decided from what the cursor hit. Asking the stroke what it painted would read the texture back from the GPU.
	for (FMeshPaintTraceHit const& Hit : InHits)
	{
		UMeshComponent const* HitComponent = Hit.bHit ? Hit.Component.Get() : nullptr;
		// These are painted on the CPU, which has no preview.
		if (HitComponent != nullptr && (HitComponent->IsA<USplineMeshComponent>() || HitComponent->IsA<UInstancedStaticMeshComponent>()))
		{
			bNotifiedPaintWithoutPreview = true;
			GetToolManager()->DisplayMessage(
				LOCTEXT("PaintWithoutPreview", "Paint on spline meshes and instanced meshes appears when the stroke ends."),
				EToolMessageLevel::UserNotification);
			return;
		}
	}
}

#undef LOCTEXT_NAMESPACE
