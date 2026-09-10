// Copyright Epic Games, Inc. All Rights Reserved.

#include "VisualizerTool.h"

#include "BaseBehaviors/MouseHoverBehavior.h"
#include "BaseBehaviors/SingleClickOrDragBehavior.h"
#include "BaseBehaviors/SingleKeyCaptureBehavior.h"
#include "BaseGizmos/CombinedTransformGizmo.h"
#include "BaseGizmos/TransformGizmoUtil.h"
#include "ContextObjectStore.h"
#include "ConvexVolume.h"
#include "CoreMinimal.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "EngineUtils.h"
#include "Features/IModularFeatures.h"
#include "Framework/Application/MenuStack.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "InteractiveToolManager.h"
#include "Overlay/SDraggableBoxOverlay.h"
#include "PrimitiveDrawingUtils.h"
#include "PrimitiveDrawInterface.h"
#include "SceneView.h"
#include "ToolTargetManager.h"
#include "Tools/AssetEditorContextInterface.h"
#include "Toolkits/IToolkitHost.h"
#include "UnrealClient.h"
#include "UObject/UObjectIterator.h"
#include "ViewportPanelStyle.h"
#include "VisualizerColumns.h"
#include "VisualizerInterfaces.h"
#include "Widgets/Layout/SBorder.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VisualizerTool)

#define LOCTEXT_NAMESPACE "VisualizerTool"

DEFINE_LOG_CATEGORY_STATIC(LogVisualizerTool, Log, All);

namespace UE::InteractiveVisualizers
{
	static int32 GPivotOrientationOverride = -1;
	static FAutoConsoleVariableRef CVarPivotOrientationOverride(
		TEXT("UE.InteractiveVisualizers.PivotOrientationOverride"),
		GPivotOrientationOverride,
		TEXT("Pivot Orientation Mode Override\n")
		TEXT("0 = World\n")
		TEXT("1 = Local\n")
		TEXT("2 = Normal\n")
		TEXT("Otherwise disabled\n")
	);

	static int32 GPivotOriginOverride = -1;
	static FAutoConsoleVariableRef CVarPivotOriginOverride(
		TEXT("UE.InteractiveVisualizers.PivotOriginOverride"),
		GPivotOriginOverride,
		TEXT("Pivot Origin Mode Override\n")
		TEXT("0 = Bounding Box Center\n")
		TEXT("1 = Mean\n")
		TEXT("2 = Per Target\n")
		TEXT("3 = Last Target\n")
		TEXT("Otherwise disabled\n")
	);

	static bool GDrawPivots = false;
	static FAutoConsoleVariableRef CVarDrawPivots(
		TEXT("UE.InteractiveVisualizers.DrawPivots"),
		GDrawPivots,
		TEXT("If true, pivots will be rendered.\n")
	);

	EPivotOrientationMode GetPivotOrientationMode(EToolContextCoordinateSystem ToolContextCoordinateSystem)
	{
		switch (GPivotOrientationOverride)
		{
			case 0: return EPivotOrientationMode::World;
			case 1: return EPivotOrientationMode::Local;
			case 2: return EPivotOrientationMode::Normal;
			default: break;
		}

		switch (ToolContextCoordinateSystem)
		{
			default:
			case EToolContextCoordinateSystem::World: return EPivotOrientationMode::World;
			case EToolContextCoordinateSystem::Local: return EPivotOrientationMode::Local;
		}
	}

	EPivotOriginMode GetPivotOriginMode()
	{
		switch (GPivotOriginOverride)
		{
			case 0: return EPivotOriginMode::BoundingBoxCenter;
			case 1: return EPivotOriginMode::Mean;
			case 2: return EPivotOriginMode::PerTarget;
			case 3: return EPivotOriginMode::LastTarget;
			default: break;
		}

		return EPivotOriginMode::BoundingBoxCenter;
	}

	/** Builds a convex volume equivalent to a world-space AABB (e.g. an ortho marquee selection box). */
	static FConvexVolume BoxToConvexVolume(const FBox& InBox)
	{
		FConvexVolume Volume;
		Volume.Planes.Empty(6);
		Volume.Planes.Emplace(FVector(+1.0, 0.0, 0.0), +InBox.Max.X);
		Volume.Planes.Emplace(FVector(-1.0, 0.0, 0.0), -InBox.Min.X);
		Volume.Planes.Emplace(FVector(0.0, +1.0, 0.0), +InBox.Max.Y);
		Volume.Planes.Emplace(FVector(0.0, -1.0, 0.0), -InBox.Min.Y);
		Volume.Planes.Emplace(FVector(0.0, 0.0, +1.0), +InBox.Max.Z);
		Volume.Planes.Emplace(FVector(0.0, 0.0, -1.0), -InBox.Min.Z);
		Volume.Init();
		return Volume;
	}

}

namespace
{
	FVector RayPlaneIntersect(const FRay& Ray, const FVector& PlaneOrigin, const FVector& PlaneNormal)
	{
		const double Denom = FVector::DotProduct(PlaneNormal, Ray.Direction);
		if (FMath::IsNearlyZero(Denom))
		{
			return Ray.Origin;
		}
		const double t = FVector::DotProduct(PlaneNormal, PlaneOrigin - Ray.Origin) / Denom;
		return Ray.Origin + Ray.Direction * t;
	}

	/**
	 * How far along Direction the cursor sits, measured on the camera-facing plane through Origin.
	 */
	double AxisParameterAtRay(const FVector& Origin, const FVector& Direction, const FRay& Ray, const FVector& PlaneNormal)
	{
		return FVector::DotProduct(RayPlaneIntersect(Ray, Origin, PlaneNormal) - Origin, Direction);
	}
}

UE::InteractiveVisualizers::EPivotOrientationMode UVisualizerTool::GetPivotOrientationMode() const
{
	return UE::InteractiveVisualizers::GetPivotOrientationMode(GetToolManager()->GetContextQueriesAPI()->GetCurrentCoordinateSystem());
}

UE::InteractiveVisualizers::EPivotOriginMode UVisualizerTool::GetPivotOriginMode() const
{
	return UE::InteractiveVisualizers::GetPivotOriginMode();
}

void UVisualizerTool::Setup()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	auto OnEditorDataStorageFeaturesReady = [this]()
	{
		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

		ROVisualizerQuery = DataStorage->RegisterQuery(
			Select()
			.ReadOnly<FITFVisualizerColumn, FTypedElementWorldColumn>()
			.Compile()
		);

		RWVisualizerQuery = DataStorage->RegisterQuery(
			Select()
			.ReadWrite<FITFVisualizerColumn>()
			.ReadOnly<FTypedElementWorldColumn>()
			.Compile()
		);

		CreateVisualizerObserverQuery = DataStorage->RegisterQuery(
			Select(TEXT("Update gizmo on selector creation"),
				FObserver::OnAdd<FITFVisualizerColumn>(),
				[WeakThis = TWeakObjectPtr<UVisualizerTool>(this)](IQueryContext&, RowHandle)
				{
					if (UVisualizerTool* ResolvedThis = WeakThis.Get())
					{
						ResolvedThis->bTransformGizmoDirty = true;
					}
				})
			.Compile());

		DestroyVisualizerObserverQuery = DataStorage->RegisterQuery(
			Select(TEXT("Update gizmo on selector destruction"),
				FObserver::OnRemove<FITFVisualizerColumn>(),
				[WeakThis = TWeakObjectPtr<UVisualizerTool>(this)](IQueryContext&, RowHandle)
				{
					if (UVisualizerTool* ResolvedThis = WeakThis.Get())
					{
						ResolvedThis->bTransformGizmoDirty = true;
					}
				})
			.Compile());

		if (OnEditorDataStorageFeaturesEnabledHandle.IsValid())
		{
			OnEditorDataStorageFeaturesEnabled().Remove(OnEditorDataStorageFeaturesEnabledHandle);
			OnEditorDataStorageFeaturesEnabledHandle.Reset();
		}
	};

	if (AreEditorDataStorageFeaturesEnabled())
	{
		OnEditorDataStorageFeaturesReady();
	}
	else
	{
		OnEditorDataStorageFeaturesEnabledHandle = OnEditorDataStorageFeaturesEnabled().AddWeakLambda(this, OnEditorDataStorageFeaturesReady);
	}

	// One behavior owns the whole left-button gesture, so click and drag resolve against one capture.
	ClickOrDragBehavior = NewObject<USingleClickOrDragInputBehavior>(this);
	ClickOrDragBehavior->Initialize(this, this);
	ClickOrDragBehavior->SetUseLeftMouseButton();
	// Anything but a handle has to fall through to normal editor selection.
	ClickOrDragBehavior->bBeginDragIfClickTargetNotHit = false;
	FInputCapturePriority DefaultClickPriority = ClickOrDragBehavior->UInputBehavior::GetPriority();	// non-virtual call to guarantee we're just accessing the member
	ClickOrDragBehavior->SetDefaultPriority(DefaultClickPriority.MakeHigher());
	AddInputBehavior(ClickOrDragBehavior, this);

	// Routed through one click target because the modifier interface is reachable by two paths.
	IModifierToggleBehaviorTarget* ModifierTarget = static_cast<IClickDragBehaviorTarget*>(this);

	USingleKeyCaptureBehavior* MoveKeyBehavior = NewObject<USingleKeyCaptureBehavior>(this);
	MoveKeyBehavior->Initialize(ModifierTarget, MoveModifierID, EKeys::G);
	AddInputBehavior(MoveKeyBehavior, this);

	USingleKeyCaptureBehavior* CancelKeyBehavior = NewObject<USingleKeyCaptureBehavior>(this);
	CancelKeyBehavior->Initialize(ModifierTarget, CancelModifierID, EKeys::Escape);
	AddInputBehavior(CancelKeyBehavior, this);

	ULocalMouseHoverBehavior* HoverBehavior = NewObject<ULocalMouseHoverBehavior>(this);
	HoverBehavior->BeginHitTestFunc = [](const FInputDeviceRay&) { return FInputRayHit(0.0f); };
	HoverBehavior->OnUpdateHoverFunc = [this](const FInputDeviceRay& DevicePos) -> bool
	{
		if (!MouseTransformState.IsSet())
		{
			// Dispatch hover to selectors while no drag transform is in progress.
			UpdateSelectorHover(DevicePos);
			return true;
		}

		FViewCameraState CamState;
		GetToolManager()->GetContextQueriesAPI()->GetCurrentViewState(CamState);

		const FVector PlanePoint = MouseTransformState->InitialTransform.GetTranslation();
		const FVector CurrentHitPos = RayPlaneIntersect(DevicePos.WorldRay, PlanePoint, CamState.Forward());

		if (!MouseTransformState->PlaneOrigin.IsSet())
		{
			MouseTransformState->PlaneOrigin = CurrentHitPos;
			return true;
		}

		const FVector TotalOffset = CurrentHitPos - MouseTransformState->PlaneOrigin.GetValue();

		FTransform NewTransform = MouseTransformState->InitialTransform;
		NewTransform.AddToTranslation(TotalOffset);
		TransformProxy->SetTransform(NewTransform);

		return true;
	};
	HoverBehavior->OnEndHoverFunc = [this]()
	{
		if (HoverOwner)
		{
			UE_LOGF(LogVisualizerTool, Verbose, "Hover end: clearing owner=%p", HoverOwner);
			HoverOwner->OnHoverExit();
			HoverOwner = nullptr;
		}
	};
	HoverBehavior->Initialize();
	AddInputBehavior(HoverBehavior, this);

	TransformProxy = NewObject<UTransformProxy>(this);
	TransformProxy->OnBeginTransformEdit.AddUObject(this, &UVisualizerTool::BeginTransform);
	TransformProxy->OnTransformChanged.AddUObject(this, &UVisualizerTool::UpdateTransform);
	TransformProxy->OnEndTransformEdit.AddUObject(this, &UVisualizerTool::EndTransform);

	RebuildGizmo(CurrentGizmoSubElements);

	UpdateGizmo(true);

	Super::Setup();
}

void UVisualizerTool::Shutdown(EToolShutdownType ShutdownType)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// The transaction outlives this tool. Ensure transformer and transaction are correctly closed
	Transformers.Empty();
	CloseTransaction(/* bCancel = */ ShutdownType == EToolShutdownType::Cancel);

	if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		DataStorage->UnregisterQuery(ROVisualizerQuery);
		DataStorage->UnregisterQuery(RWVisualizerQuery);
		DataStorage->UnregisterQuery(CreateVisualizerObserverQuery);
		DataStorage->UnregisterQuery(DestroyVisualizerObserverQuery);
	}

	GetToolManager()->GetPairedGizmoManager()->DestroyAllGizmosByOwner(this);

	Super::Shutdown(ShutdownType);
}

void UVisualizerTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	Super::Render(RenderAPI);

	// Pass render API to all registered visualizers
	// todo: investigate moving to processor
	ForEachVisualizer([RenderAPI](const IVisualizer* Visualizer)
	{
		Visualizer->Render(RenderAPI);
	});

	if (UE::InteractiveVisualizers::GDrawPivots)
	{
		using namespace UE::Geometry;

		auto RenderFrame = [RenderAPI](const FFrame3d& Frame, const FLinearColor& FrameColor)
		{
			FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();

			FVector X = Frame.Rotation.AxisX();
			FVector Y = Frame.Rotation.AxisY();
			FVector Z = Frame.Rotation.AxisZ();

			PDI->DrawLine(Frame.Origin, Frame.Origin + X * 200.f, FrameColor, SDPG_World, 10.f);
			PDI->DrawLine(Frame.Origin, Frame.Origin - Y * 200.f, FrameColor, SDPG_World, 10.f);
			PDI->DrawLine(Frame.Origin, Frame.Origin + Z * 200.f, FrameColor, SDPG_World, 10.f);
		};

		ForEachSelectorWithVisualizer([RenderFrame](ISelector* Selector, const IVisualizer* Visualizer)
		{
			const FTransform LocalToWorld = Visualizer->GetTargetLocalToWorld();

			FFrame3d TargetFrame(LocalToWorld);
			RenderFrame(TargetFrame, FLinearColor::Red);

			FFrame3d SelectionFrame(Selector->GetSelectionFrame());
			SelectionFrame.Transform(LocalToWorld);
			RenderFrame(SelectionFrame, FLinearColor::Blue);

			Selector->EnumerateTransformTargets([RenderFrame, &LocalToWorld](const FTransformTarget& TransformTarget)
			{
				FFrame3d TransformTargetFrame(TransformTarget.TargetFrame);
				TransformTargetFrame.Transform(LocalToWorld);
				RenderFrame(TransformTargetFrame, FLinearColor::Green);
			});
		});
	}
}

void UVisualizerTool::DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI)
{
	Super::DrawHUD(Canvas, RenderAPI);

	// Pass render API to all registered visualizers
	ForEachVisualizer([Canvas, RenderAPI](const IVisualizer* Visualizer)
	{
		Visualizer->DrawHUD(Canvas, RenderAPI);
	});
}

void UVisualizerTool::OnTick(float DeltaTime)
{
	if (Transformers.Num() == 0)
	{
		if (PendingGizmoSubElements.IsSet())
		{
			RebuildGizmo(PendingGizmoSubElements.GetValue());
			PendingGizmoSubElements.Reset();
			bTransformGizmoDirty = true;
		}

		if (bTransformGizmoDirty)
		{
			UpdateGizmo(/* bSilent = */ true);
		}
	}
}

void UVisualizerTool::RebuildGizmo(ETransformGizmoSubElements SubElements)
{
	check(Transformers.Num() == 0);

	if (TransformGizmo)
	{
		GetToolManager()->GetPairedGizmoManager()->DestroyGizmo(TransformGizmo);
		TransformGizmo = nullptr;
	}

	// URepositionableTransformGizmo::SetActiveTarget null-derefs for a gizmo built with no sub-elements, so
	// build the minimal valid one and leave it hidden.
	const ETransformGizmoSubElements ElementsToBuild = (SubElements == ETransformGizmoSubElements::None)
		? ETransformGizmoSubElements::TranslateAxisX
		: SubElements;

	TransformGizmo = UE::TransformGizmoUtil::CreateCustomRepositionableTransformGizmo(
		GetToolManager()->GetPairedGizmoManager(), ElementsToBuild, this);
	TransformGizmo->SetIsNonUniformScaleAllowedFunction([]() { return true; });
	TransformGizmo->SetActiveTarget(TransformProxy, nullptr);
	// The gizmo is in the Local coordinate system mode. We have various paths to align its coordinate system with world, targets, or selections in UpdateGizmo.
	// We do this because we want gizmo deltas in the frame of the gizmo, and
	TransformGizmo->bUseContextCoordinateSystem = false;

	CurrentGizmoSubElements = SubElements;
}

ETransformGizmoSubElements UVisualizerTool::GetDesiredGizmoSubElements() const
{
	using namespace UE::InteractiveVisualizers;

	TOptional<ETransformGizmoSubElements> Requested;
	bool bConflict = false;

	ForEachSelector([&Requested, &bConflict](ISelector* Selector)
	{
		if (!Selector->HasSelection())
		{
			return;
		}

		Selector->EnumerateTransformTargets([&Requested, &bConflict](const FTransformTarget& TransformTarget)
		{
			const ETransformGizmoSubElements TargetElements = TransformTarget.GizmoSubElements.Get(
				ETransformGizmoSubElements::FullTranslateRotateScale);

			if (Requested.IsSet() && Requested.GetValue() != TargetElements)
			{
				bConflict = true;
			}
			Requested = TargetElements;
		});
	});

	// Targets that disagree can only be served by the unrestricted gizmo.
	return (Requested.IsSet() && !bConflict) ? Requested.GetValue() : ETransformGizmoSubElements::FullTranslateRotateScale;
}

FInputRayHit UVisualizerTool::IsHitByClick(const FInputDeviceRay& InClickPos)
{
	// Always capture clicks during mouse transform mode (LMB = confirm)
	if (MouseTransformState.IsSet())
	{
		return FInputRayHit(0.0);
	}

	const IToolsContextQueriesAPI* QueriesAPI = GetToolManager()->GetContextQueriesAPI();
	ISelector* HittingSelector = nullptr;

	// ask all selectors if they are hit by click
	ForEachSelector([&HittingSelector, InClickPos, QueriesAPI](ISelector* Selector)
	{
		if (!HittingSelector && Selector->HitTest(InClickPos, QueriesAPI))
		{
			HittingSelector = Selector;
		}
	});

	UE_LOGF(LogVisualizerTool, Verbose, "IsHitByClick: hitter=%p", HittingSelector);

	// A press that hits nothing is never captured: nobody can drop the selection. Clear it.
	if (HittingSelector == nullptr && !TransformGizmo->IsVisible())
	{
		ClearSelectionExcept(nullptr);
		
		bTransformGizmoDirty = true;
		GetToolManager()->PostInvalidation();
	}

	return HittingSelector ? FInputRayHit(0.0) : FInputRayHit();
}

void UVisualizerTool::OnClicked(const FInputDeviceRay& InClickPos)
{
	// Confirm mouse transform mode on LMB
	if (MouseTransformState.IsSet())
	{
		MouseTransformState.Reset();
		TransformProxy->EndTransformEditSequence();
		TransformGizmo->SetActiveTarget(TransformProxy, nullptr);
		// EndTransform's own UpdateGizmo early-returned on the cleared target, so visibility is applied here.
		UpdateGizmo(/* bSilent = */ true);
		return;
	}

	const IToolsContextQueriesAPI* QueriesAPI = GetToolManager()->GetContextQueriesAPI();
	ISelector* HandlingSelector = nullptr;

	// No transaction: selection is not UObject state, so one would record nothing. An action handle
	// that edits something opens its own.
	// Pass click to selectors sequentially until one handles it
	// Todo: consider selector priorities & equal priority resolution (probably by hit depth)
	ForEachSelector([&HandlingSelector, InClickPos, QueriesAPI](ISelector* Selector)
	{
		if (!HandlingSelector && Selector->HandleClick(InClickPos, QueriesAPI))
		{
			HandlingSelector = Selector;
		}
	});

	UE_LOGF(LogVisualizerTool, Verbose, "OnClickUp: handler=%p", HandlingSelector);

	// Ensure previously selected handles are deselected
	ClearSelectionExcept(HandlingSelector);

	UpdateGizmo(/* bSilent = */ true);
	GetToolManager()->PostInvalidation();
}

void UVisualizerTool::UpdateSelectorHover(const FInputDeviceRay& DevicePos)
{
	const IToolsContextQueriesAPI* QueriesAPI = GetToolManager()->GetContextQueriesAPI();

	ISelector* BestSelector = nullptr;
	double BestDepth = TNumericLimits<double>::Max();

	ForEachSelector([&BestSelector, &BestDepth, &DevicePos, QueriesAPI](ISelector* Selector)
	{
		const FInputRayHit Hit = Selector->HoverHitTest(DevicePos, QueriesAPI);
		if (Hit.bHit && Hit.HitDepth < BestDepth)
		{
			BestDepth = Hit.HitDepth;
			BestSelector = Selector;
		}
	});

	if (HoverOwner != BestSelector)
	{
		UE_LOGF(LogVisualizerTool, Verbose, "Hover transition: %p -> %p", HoverOwner, BestSelector);
		if (HoverOwner)
		{
			HoverOwner->OnHoverExit();
		}
		HoverOwner = BestSelector;
	}

	if (HoverOwner)
	{
		HoverOwner->OnHoverUpdate(DevicePos, QueriesAPI);
	}
}

UE::InteractiveVisualizers::ISelector* UVisualizerTool::FindSelectorDragHit(const FInputDeviceRay& Ray, FInputRayHit& OutHit) const
{
	const IToolsContextQueriesAPI* QueriesAPI = GetToolManager()->GetContextQueriesAPI();

	ISelector* BestSelector = nullptr;
	FInputRayHit BestHit;
	ForEachSelector([&BestSelector, &BestHit, &Ray, QueriesAPI](ISelector* Selector)
	{
		const FInputRayHit Hit = Selector->DragHitTest(Ray, QueriesAPI);
		if (Hit.bHit && Hit.HitDepth < BestHit.HitDepth)
		{
			BestHit = Hit;
			BestSelector = Selector;
		}
	});

	OutHit = BestHit;
	return BestSelector;
}

void UVisualizerTool::ClearSelectionExcept(ISelector* KeepSelector)
{
	ForEachSelector([KeepSelector](ISelector* Selector)
	{
		if (Selector != KeepSelector)
		{
			Selector->Clear();
		}
	});
}

TOptional<FVector> UVisualizerTool::GetSelectionConstraintAxis() const
{
	TOptional<FVector> Axis;
	bool bConflict = false;

	ForEachSelectorWithVisualizer([&Axis, &bConflict](ISelector* Selector, const IVisualizer* Visualizer)
	{
		if (!Selector->HasSelection())
		{
			return;
		}

		const FTransform TargetLocalToWorld = Visualizer->GetTargetLocalToWorld();
		Selector->EnumerateTransformTargets([&Axis, &bConflict, &TargetLocalToWorld](const FTransformTarget& TransformTarget)
		{
			if (!TransformTarget.DragConstraintAxis.IsSet())
			{
				return;
			}

			bConflict |= Axis.IsSet();
			Axis = TargetLocalToWorld.GetRotation().RotateVector(TransformTarget.DragConstraintAxis.GetValue()).GetSafeNormal();
		});
	});

	return bConflict ? TOptional<FVector>() : Axis;
}

FInputRayHit UVisualizerTool::CanBeginClickDragSequence(const FInputDeviceRay& InClickPos)
{
	// Screen-plane move mode owns the mouse while it is active.
	if (MouseTransformState.IsSet())
	{
		return FInputRayHit();
	}

	FInputRayHit Hit;
	FindSelectorDragHit(InClickPos, Hit);
	return Hit;
}

void UVisualizerTool::OnClickPress(const FInputDeviceRay& InDragStartPos)
{
	const IToolsContextQueriesAPI* QueriesAPI = GetToolManager()->GetContextQueriesAPI();

	// The gesture became a drag, so the click that would have selected this handle never resolved. Dispatched
	// to the selector the drag hit test picked, or selection could land behind the handle actually grabbed.
	FInputRayHit DragHit;
	ISelector* HandlingSelector = FindSelectorDragHit(InDragStartPos, DragHit);

	if (!HandlingSelector || !HandlingSelector->HandleClick(InDragStartPos, QueriesAPI))
	{
		return;
	}

	// Only the current handle should be selected
	ClearSelectionExcept(HandlingSelector);

	UpdateGizmo(/* bSilent = */ true);

	// Safe here, unlike from UpdateGizmo's usual callers, so the drag runs against the gizmo this
	// selection asked for rather than the previous one's.
	if (PendingGizmoSubElements.IsSet())
	{
		RebuildGizmo(PendingGizmoSubElements.GetValue());
		PendingGizmoSubElements.Reset();
		UpdateGizmo(/* bSilent = */ true);
	}

	FHandleDragState NewDragState;
	NewDragState.InitialTransform = TransformProxy->GetTransform();
	NewDragState.ConstraintAxis = GetSelectionConstraintAxis();

	if (NewDragState.ConstraintAxis.IsSet())
	{
		FViewCameraState CameraState;
		GetToolManager()->GetContextQueriesAPI()->GetCurrentViewState(CameraState);

		NewDragState.InitialAxisParameter = AxisParameterAtRay(NewDragState.InitialTransform.GetTranslation(), NewDragState.ConstraintAxis.GetValue(), InDragStartPos.WorldRay, CameraState.Forward());
	}

	HandleDragState = NewDragState;
	TransformProxy->BeginTransformEditSequence();

	// The gizmo only moves when it drives the proxy, so it would sit at the handle's old position for the
	// length of a direct drag. UpdateGizmo restores it, repositioned, when the drag ends.
	TransformGizmo->SetVisibility(false);

	GetToolManager()->PostInvalidation();
}

void UVisualizerTool::OnClickDrag(const FInputDeviceRay& InDragPos)
{
	if (!HandleDragState.IsSet())
	{
		return;
	}

	FViewCameraState CameraState;
	GetToolManager()->GetContextQueriesAPI()->GetCurrentViewState(CameraState);

	const FVector PivotWorld = HandleDragState->InitialTransform.GetTranslation();
	const FVector CurrentHitPos = RayPlaneIntersect(InDragPos.WorldRay, PivotWorld, CameraState.Forward());

	FTransform NewTransform = HandleDragState->InitialTransform;

	if (HandleDragState->ConstraintAxis.IsSet())
	{
		const FVector& Axis = HandleDragState->ConstraintAxis.GetValue();
		const double Parameter = FVector::DotProduct(CurrentHitPos - PivotWorld, Axis);

		// Relative to where the grab landed, so the handle tracks the cursor instead of snapping to it.
		NewTransform.AddToTranslation(Axis * (Parameter - HandleDragState->InitialAxisParameter));
	}
	else
	{
		if (!HandleDragState->PlaneOrigin.IsSet())
		{
			HandleDragState->PlaneOrigin = CurrentHitPos;
		}
		NewTransform.AddToTranslation(CurrentHitPos - HandleDragState->PlaneOrigin.GetValue());
	}

	TransformProxy->SetTransform(NewTransform);
}

void UVisualizerTool::OnClickRelease(const FInputDeviceRay& InReleasePos)
{
	EndHandleDrag(/* bCancel = */ false);

	// Hover is not dispatched during a capture, so the recorded hover is stale by now.
	UpdateSelectorHover(InReleasePos);
}

void UVisualizerTool::OnTerminateDragSequence()
{
	EndHandleDrag(/* bCancel = */ true);
}

void UVisualizerTool::EndHandleDrag(bool bCancel)
{
	if (!HandleDragState.IsSet())
	{
		return;
	}

	HandleDragState.Reset();

	if (bCancel)
	{
		ForEachTransformer([](ITransformer* Transformer, const UE::Geometry::FFrame3d&)
		{
			Transformer->Cancel();
		});
		CloseTransaction(/* bCancel = */ true);
		Transformers.Empty();
	}

	// Fires EndTransform, which ends the transformers and refreshes the gizmo.
	TransformProxy->EndTransformEditSequence();

	GetToolManager()->PostInvalidation();
}

bool UVisualizerTool::WantsFrustumSelectPreview() const
{
	bool bAnyWantsPreview = false;
	ForEachSelector([&bAnyWantsPreview](const ISelector* Selector)
	{
		bAnyWantsPreview |= Selector->WantsFrustumSelectionPreview();
	});
	return bAnyWantsPreview;
}

bool UVisualizerTool::HandleFrustumSelect(const FConvexVolume& InFrustum, bool bAdd)
{
	bool bAnyHandled = false;
	ForEachSelector([&InFrustum, bAdd, &bAnyHandled](ISelector* Selector)
	{
		if (Selector->HandleFrustumSelection(InFrustum, bAdd))
		{
			bAnyHandled = true;
		}
	});

	if (bAnyHandled)
	{
		UpdateGizmo(/* bSilent = */ true);
		GetToolManager()->PostInvalidation();
	}

	return bAnyHandled;
}

bool UVisualizerTool::HandleBoxSelect(const FBox& InBox, bool bAdd)
{
	return HandleFrustumSelect(UE::InteractiveVisualizers::BoxToConvexVolume(InBox), bAdd);
}

void UVisualizerTool::PreviewFrustumSelect(const FConvexVolume& InFrustum)
{
	ForEachSelector([&InFrustum](ISelector* Selector)
	{
		Selector->PreviewFrustumSelection(InFrustum);
	});
}

void UVisualizerTool::PreviewBoxSelect(const FBox& InBox)
{
	PreviewFrustumSelect(UE::InteractiveVisualizers::BoxToConvexVolume(InBox));
}

void UVisualizerTool::ClearFrustumSelectPreview()
{
	ForEachSelector([](ISelector* Selector)
	{
		Selector->ClearFrustumSelectionPreview();
	});
}

void UVisualizerTool::OnUpdateModifierState(int ModifierID, bool bIsOn)
{
	// Escape cancels a direct handle drag, restoring the property the way it does for the mouse transform.
	// The behavior keeps its mouse capture, so the release that follows finds the drag already ended.
	if (ModifierID == CancelModifierID && bIsOn && HandleDragState.IsSet())
	{
		EndHandleDrag(/* bCancel = */ true);
		return;
	}

	// Escape cancels mouse transform
	if (ModifierID == CancelModifierID && bIsOn && MouseTransformState.IsSet())
	{
		ForEachTransformer([](ITransformer* Transformer, const UE::Geometry::FFrame3d&)
		{
			Transformer->Cancel();
		});
		CloseTransaction(/* bCancel = */ true);
		Transformers.Empty();
		TransformProxy->EndTransformEditSequence();  // balance the BeginTransformEditSequence that started this mode
		TransformGizmo->SetActiveTarget(TransformProxy, nullptr);
		UpdateGizmo(/* bSilent = */ true);
		MouseTransformState.Reset();
		return;
	}

	if (ModifierID != MoveModifierID)
	{
		return;
	}

	// Ensure only one transaction at a time
	if (bIsOn && !MouseTransformState.IsSet() && !HandleDragState.IsSet() && Transformers.Num() == 0)
	{
		// Begin screen-plane drag if there's an active selection
		bool bHasSelection = false;
		ForEachSelector([&bHasSelection](ISelector* Selector)
		{
			if (!bHasSelection && Selector->HasSelection())
			{
				bHasSelection = true;
			}
		});

		if (!bHasSelection)
		{
			return;
		}

		TransformGizmo->ClearActiveTarget();
		TransformGizmo->SetVisibility(false);

		TransformProxy->BeginTransformEditSequence();

		check(LastProxyTransform.IsSet());
		MouseTransformState = FMouseTransformState{ LastProxyTransform.GetValue() };
	}
}

void UVisualizerTool::UpdateGizmo(bool bSilent)
{
	using namespace UE::InteractiveVisualizers;

	if (!TransformGizmo->ActiveTarget ||
		!ensureAlwaysMsgf(Transformers.Num() == 0, TEXT("Cannot call UpdateGizmo while a transform is in progress!")))
	{
		return;
	}

	// Deferred to OnTick: this runs inside the transform proxy's end-edit broadcast, where destroying the
	// gizmo is unsafe.
	if (const ETransformGizmoSubElements DesiredSubElements = GetDesiredGizmoSubElements();
		DesiredSubElements != CurrentGizmoSubElements)
	{
		PendingGizmoSubElements = DesiredSubElements;
	}

	EPivotOrientationMode PivotOrientationMode = GetPivotOrientationMode();
	FTransform NewTransform = FTransform::Identity;
	int32 NumActiveSelections = 0;

	ForEachSelectorWithVisualizer([PivotOrientationMode, &NewTransform, &NumActiveSelections](ISelector* Selector, const IVisualizer* Visualizer)
	{
		if (Selector->HasSelection())
		{
			const FTransform TargetLocalToWorld = Visualizer->GetTargetLocalToWorld();

			switch (PivotOrientationMode)
			{
				default:
				case EPivotOrientationMode::World:
					// Already set to world (identity) transform
					break;

				case EPivotOrientationMode::Local:
					// arbitrary, we align gizmo with last selector.
					// instead, we need a robust mechanism for tracking most recently created selector which will define the gizmo frame in local mode.
					NewTransform.SetRotation(TargetLocalToWorld.GetRotation());
					break;

				case EPivotOrientationMode::Normal:
					Selector->EnumerateTransformTargets([&NewTransform, &TargetLocalToWorld](const FTransformTarget& TransformTarget)
					{
						NewTransform.SetRotation(TargetLocalToWorld.GetRotation() * static_cast<FQuat>(TransformTarget.TargetFrame.Rotation));
					});
					break;
			}

			// A restricted target only makes sense in the frame that defined the restriction, so it overrides
			// the pivot orientation mode.
			Selector->EnumerateTransformTargets([&NewTransform, &TargetLocalToWorld](const FTransformTarget& TransformTarget)
			{
				if (TransformTarget.GizmoSubElements.IsSet() || TransformTarget.DragConstraintAxis.IsSet())
				{
					NewTransform.SetRotation(TargetLocalToWorld.GetRotation() * static_cast<FQuat>(TransformTarget.TargetFrame.Rotation));
				}
			});

			// todo: respect PivotOriginMode
			NewTransform.SetTranslation(NewTransform.GetLocation() + TargetLocalToWorld.TransformPosition(Selector->GetSelectionFrame().Origin));
			NumActiveSelections++;
		}
	});

	// We only need to scale the origin if at least 2 selectors have any selection.
	if (NumActiveSelections > 1)
	{
		const float TranslationFactor = 1.f / static_cast<float>(NumActiveSelections);
		NewTransform.SetTranslation(TranslationFactor * NewTransform.GetTranslation());
	}

	if (bSilent)
	{
		TransformGizmo->ReinitializeGizmoTransform(NewTransform);
	}
	else
	{
		TransformGizmo->SetNewGizmoTransform(NewTransform);
	}

	bHasActiveSelection = NumActiveSelections > 0;

	// A selection that asked for no gizmo keeps it hidden: its handle is the manipulator.
	TransformGizmo->SetVisibility(bHasActiveSelection && CurrentGizmoSubElements != ETransformGizmoSubElements::None);

	bTransformGizmoDirty = false;
}

bool UVisualizerTool::GetAllowStandardEditorGizmos()
{
	// Keyed on selection rather than gizmo visibility, so a selection that draws no gizmo of its own still
	// keeps the standard ones out.
	return !bHasActiveSelection && !MouseTransformState.IsSet() && !HandleDragState.IsSet();
}

void UVisualizerTool::BeginTransform(UTransformProxy* InTransformProxy)
{
	using namespace UE::InteractiveVisualizers;
	using namespace UE::Geometry;

	// Should not be called if transaction already opened
	ensure(!bTransactionOpen && Transformers.Num() == 0);

	LastProxyTransform = InTransformProxy->GetTransform();

	ForEachSelector([](ISelector* Selector)
	{
		if (Selector->HasSelection())
		{
			Selector->OnTransformBegin();
		}
	});

	// We build this information up as we iterate over selectors/visualizers in the tool world.
	FAxisAlignedBox3d WorldBoundingBox;
	FVector WorldMeanPoint = FVector::ZeroVector;

	struct FTransformerWithInfo
	{
		TSharedPtr<ITransformer> Transformer;
		FTransform LocalToWorld;
		FFrame3d TargetFrame;
	};

	TArray<FTransformerWithInfo> NewTransformers;

	ForEachSelectorWithVisualizer([&NewTransformers, &WorldMeanPoint, &WorldBoundingBox](ISelector* Selector, const IVisualizer* Visualizer)
	{
		const FTransform TargetLocalToWorld = Visualizer->GetTargetLocalToWorld();

		Selector->EnumerateTransformTargets([TargetLocalToWorld, &NewTransformers, &WorldMeanPoint, &WorldBoundingBox](const FTransformTarget& TransformTarget)
		{
			if (!TransformTarget.MakeTransformer)
			{
				return;
			}

			TSharedPtr<ITransformer> TargetTransformer = TransformTarget.MakeTransformer();
			if (!TargetTransformer)
			{
				return;
			}

			const FAxisAlignedBox3d WorldTransformTargetBounds(TransformTarget.TargetBounds, TargetLocalToWorld);
			const FVector WorldTransformTargetOrigin = TargetLocalToWorld.TransformPosition(TransformTarget.TargetFrame.Origin);

			WorldBoundingBox.Contain(WorldTransformTargetBounds);
			WorldMeanPoint += WorldTransformTargetOrigin;

			NewTransformers.Add({ TargetTransformer, TargetLocalToWorld, TransformTarget.TargetFrame });
		});
	});

	if (NewTransformers.Num() > 0)
	{
		WorldMeanPoint /= static_cast<float>(NewTransformers.Num());
	}

	// This produces a target-space pivot used to initialize the transformer
	auto GetLocalPivotForTransformer = [this, InTransformProxy, WorldBoundingBox, WorldMeanPoint](const FTransformerWithInfo& TransformerWithInfo) -> FFrame3d
	{
		const TSharedPtr<ITransformer>& Transformer = TransformerWithInfo.Transformer;
		const FTransform& LocalToWorld = TransformerWithInfo.LocalToWorld;
		const FTransform WorldToLocal = LocalToWorld.Inverse();
		const FFrame3d TargetFrame = TransformerWithInfo.TargetFrame;

		FVector Origin = FVector::ZeroVector;
		switch (GetPivotOriginMode())
		{
			case EPivotOriginMode::BoundingBoxCenter:
				Origin = WorldToLocal.TransformPosition(WorldBoundingBox.Center());
				break;

			default:
			case EPivotOriginMode::Mean:
				Origin = WorldToLocal.TransformPosition(WorldMeanPoint);
				break;

			case EPivotOriginMode::PerTarget:
				Origin = TargetFrame.Origin;	// already local, but not local frame origin
				break;

			// todo: .Last() is arbitrary here, we need a way of selecting the most recently created selector and getting its target transform
			case EPivotOriginMode::LastTarget:
				ensureAlwaysMsgf(false, TEXT("Unimplemented origin mode!"));
				break;
		}

		FQuat GizmoToWorld = InTransformProxy->GetTransform().GetRotation();
		FQuat GizmoToLocal = WorldToLocal.GetRotation() * GizmoToWorld;
		FQuat ElementLocalToLocal = static_cast<FQuat>(TargetFrame.Rotation);

		FQuat Orientation = FQuat::Identity;
		switch (GetPivotOrientationMode())
		{
			default:
			case EPivotOrientationMode::World:
			case EPivotOrientationMode::Local:
				Orientation = GizmoToLocal;
				break;

			case EPivotOrientationMode::Normal:
				Orientation = ElementLocalToLocal;
				break;
		}

		return FFrame3d(Origin, Orientation);
	};

	// Store transformers and their pivots
	Transformers.Empty(NewTransformers.Num());
	for (const FTransformerWithInfo& TransformerWithInfo : NewTransformers)
	{
		Transformers.Add({ TransformerWithInfo.Transformer, GetLocalPivotForTransformer(TransformerWithInfo) });
	}

	bool bAltPressed = false;
	if (FViewport* FocusedViewport = GetToolManager()->GetContextQueriesAPI()->GetFocusedViewport())
	{
		bAltPressed = IsAltDown(FocusedViewport);
	}

	FText TransactionLabel;
	ForEachTransformer([&TransactionLabel](ITransformer* Transformer, const UE::Geometry::FFrame3d&)
	{
		if (TransactionLabel.IsEmpty())
		{
			TransactionLabel = Transformer->GetTransactionLabel();
		}
	});

	IToolsContextTransactionsAPI* TransactionsAPI = GetToolManager()->GetContextTransactionsAPI();

	// A context is allowed to offer no transactions API at all, in which case the drag is untransacted.
	if (TransactionsAPI != nullptr && Transformers.Num() > 0)
	{
		ensure(!TransactionLabel.IsEmpty());
		TransactionsAPI->BeginUndoTransaction(TransactionLabel);
		bTransactionOpen = true;
	}

	// Begin the transform
	ForEachTransformer([bAltPressed](ITransformer* Transformer, const UE::Geometry::FFrame3d& Frame)
	{
		Transformer->Begin({ Frame, bAltPressed });
	});
}

void UVisualizerTool::CloseTransaction(bool bCancel)
{
	if (!bTransactionOpen)
	{
		return;
	}
	bTransactionOpen = false;

	IToolsContextTransactionsAPI* TransactionsAPI = GetToolManager()->GetContextTransactionsAPI();
	if (TransactionsAPI == nullptr)
	{
		return;
	}

	if (bCancel)
	{
		TransactionsAPI->CancelUndoTransaction();
	}
	else
	{
		TransactionsAPI->EndUndoTransaction();
	}
}

void UVisualizerTool::UpdateTransform(UTransformProxy* InProxy, FTransform Transform)
{
	if (Transformers.Num() == 0)
	{
		return;
	}

	check(LastProxyTransform.IsSet());
	const FTransform GizmoDelta = Transform * LastProxyTransform.GetValue().Inverse();

	if (GizmoDelta.GetTranslation().IsNearlyZero() &&
		GizmoDelta.GetRotation().IsIdentity() &&
		GizmoDelta.GetScale3D().Equals(FVector::OneVector))
	{
		return;
	}

	LastProxyTransform = Transform;

	const FVector DeltaTranslateGizmoFrame = GizmoDelta.GetTranslation();
	const FQuat DeltaRotateGizmoFrame = GizmoDelta.GetRotation();
	const FVector DeltaScaleGizmoFrame = GizmoDelta.GetScale3D();

	// Pass deltas to all transformers
	ForEachTransformer([&DeltaTranslateGizmoFrame, &DeltaRotateGizmoFrame, &DeltaScaleGizmoFrame](ITransformer* Transformer, const UE::Geometry::FFrame3d& Frame)
	{
		// todo: pre-transform deltas into the target local space frame before applying.
		if (!DeltaScaleGizmoFrame.Equals(FVector::OneVector))
		{
			Transformer->ApplyScale(DeltaScaleGizmoFrame);
		}

		if (!DeltaRotateGizmoFrame.IsIdentity())
		{
			Transformer->ApplyRotation(DeltaRotateGizmoFrame);
		}

		if (!DeltaTranslateGizmoFrame.IsNearlyZero())
		{
			Transformer->ApplyTranslation(DeltaTranslateGizmoFrame);
		}

		Transformer->PostUpdate();
	});
}

void UVisualizerTool::EndTransform(UTransformProxy*)
{
	// Notify all transformers of transform end
	ForEachTransformer([](ITransformer* Transformer, const UE::Geometry::FFrame3d& Frame)
	{
		Transformer->End();
	});

	CloseTransaction(/* bCancel = */ false);

	Transformers.Empty();
	LastProxyTransform.Reset();

	// Unconditional, unlike the begin side: a selector that lost its selection mid-gesture still has to be
	// told, or it is left showing manipulation feedback forever.
	ForEachSelector([](ISelector* Selector)
	{
		Selector->OnTransformEnd();
	});

	// We want to get the new frame according to all of the selectors after their frames have potentially (probably) change.
	UpdateGizmo(/* bSilent = */ true);
}

void UVisualizerTool::ForEachVisualizer(TFunction<void(const IVisualizer* Visualizer)> Callback) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage || !Callback)
	{
		return;
	}

	DataStorage->RunQuery(ROVisualizerQuery, CreateDirectQueryCallbackBinding([&Callback, World = ToolWorld.Get()](
		const IDirectQueryContext& QueryContext,
		const FITFVisualizerColumn* VisualizerColumns,
		const FTypedElementWorldColumn* WorldColumns
	)
	{
		for (uint32 RowIdx = 0; RowIdx < QueryContext.GetRowCount(); ++RowIdx)
		{
			if (WorldColumns[RowIdx].World.Get() == World &&
				VisualizerColumns[RowIdx].Visualizer)
			{
				Callback(VisualizerColumns[RowIdx].Visualizer.Get());
			}
		}
	}));
}

void UVisualizerTool::ForEachSelector(TFunction<void(ISelector* Selector)> Callback) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage || !Callback)
	{
		return;
	}

	DataStorage->RunQuery(RWVisualizerQuery, CreateDirectQueryCallbackBinding([&Callback, World = ToolWorld.Get()](
		const IDirectQueryContext& QueryContext,
		const FITFVisualizerColumn* VisualizerColumns,
		const FTypedElementWorldColumn* WorldColumns
	)
	{
		for (uint32 RowIdx = 0; RowIdx < QueryContext.GetRowCount(); ++RowIdx)
		{
			if (WorldColumns[RowIdx].World.Get() == World &&
				VisualizerColumns[RowIdx].Visualizer)
			{
				if (ISelector* Selector = VisualizerColumns[RowIdx].Visualizer->GetSelector())
				{
					Callback(Selector);
				}
			}
		}
	}));
}

void UVisualizerTool::ForEachSelectorWithVisualizer(TFunction<void(ISelector* Selector, const IVisualizer* Visualizer)> Callback) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage || !Callback)
	{
		return;
	}

	DataStorage->RunQuery(RWVisualizerQuery, CreateDirectQueryCallbackBinding([&Callback, World = ToolWorld.Get()](
		const IDirectQueryContext& QueryContext,
		const FITFVisualizerColumn* VisualizerColumns,
		const FTypedElementWorldColumn* WorldColumns
	)
	{
		for (uint32 RowIdx = 0; RowIdx < QueryContext.GetRowCount(); ++RowIdx)
		{
			if (WorldColumns[RowIdx].World.Get() == World &&
				VisualizerColumns[RowIdx].Visualizer)
			{
				if (ISelector* Selector = VisualizerColumns[RowIdx].Visualizer->GetSelector())
				{
					Callback(Selector, VisualizerColumns[RowIdx].Visualizer.Get());
				}
			}
		}
	}));
}

void UVisualizerTool::ForEachTransformer(TFunction<void(ITransformer* Transformer, const UE::Geometry::FFrame3d& Frame)> Callback) const
{
	for (const TPair<TSharedPtr<ITransformer>, UE::Geometry::FFrame3d>& TransformerPivot : Transformers)
	{
		Callback(TransformerPivot.Key.Get(), TransformerPivot.Value);
	}
}

UInteractiveTool* UVisualizerToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	TObjectPtr<UVisualizerTool> NewTool = NewObject<UVisualizerTool>(SceneState.ToolManager);
	NewTool->SetToolWorld(SceneState.World);
	return NewTool;
}

#undef LOCTEXT_NAMESPACE
