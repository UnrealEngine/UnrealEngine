// Copyright Epic Games, Inc. All Rights Reserved.

#include "VisualizerTool.h"

#include "BaseBehaviors/MouseHoverBehavior.h"
#include "BaseBehaviors/SingleClickOrDragBehavior.h"
#include "BaseBehaviors/SingleKeyCaptureBehavior.h"
#include "BaseGizmos/GizmoElementHitTargets.h"
#include "BaseGizmos/TransformProxy.h"
#include "ContextObjectStore.h"
#include "ConvexVolume.h"
#include "CoreMinimal.h"
#include "DataStorage/Features.h"
#include "EditorGizmos/EditorTransformGizmoBuilder.h"
#include "EditorGizmos/EditorTransformGizmoUtil.h"
#include "EditorGizmos/TransformGizmo.h"
#include "EditorInteractiveGizmoManager.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/IModularFeatures.h"
#include "Framework/Application/MenuStack.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "InteractiveToolManager.h"
#include "Overlay/SAnchoredToolTipOverlay.h"
#include "PrimitiveDrawingUtils.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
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
#include "VisualizerToolGizmoSource.h"
#include "VisualizerViewportOverlayContext.h"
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

void UVisualizerTool::SetToolWorld(UWorld* InWorld)
{
	ToolWorld = InWorld;
}

UWorld* UVisualizerTool::GetToolWorld() const
{
	return ToolWorld.Get();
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

		ROPersistentVisualizerQuery = DataStorage->RegisterQuery(
			Select()
			.ReadOnly<FITFPersistentVisualizerColumn, FTypedElementWorldColumn>()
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
				[WeakThis = TWeakObjectPtr<UVisualizerTool>(this)](IQueryContext&, RowHandle, const FITFVisualizerColumn& VisualizerColumn)
				{
					if (UVisualizerTool* ResolvedThis = WeakThis.Get())
					{
						ResolvedThis->bTransformGizmoDirty = true;
						ResolvedThis->ForgetDestroyedSelector(VisualizerColumn.Visualizer.Get());
					}
				})
			.Compile());

		DestroyPersistentVisualizerObserverQuery = DataStorage->RegisterQuery(
			Select(TEXT("Clear hover on persistent visualizer destruction"),
				FObserver::OnRemove<FITFPersistentVisualizerColumn>(),
				[WeakThis = TWeakObjectPtr<UVisualizerTool>(this)](IQueryContext&, RowHandle, const FITFPersistentVisualizerColumn& VisualizerColumn)
				{
					if (UVisualizerTool* ResolvedThis = WeakThis.Get())
					{
						ResolvedThis->ForgetDestroyedSelector(VisualizerColumn.Visualizer.Get());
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
		// Also reached when a capture begins; OnClickPress re-establishes it for the drag.
		SetToolTipOwner(nullptr);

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

	CreateGizmo();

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
		DataStorage->UnregisterQuery(ROPersistentVisualizerQuery);
		DataStorage->UnregisterQuery(DestroyPersistentVisualizerObserverQuery);
		DataStorage->UnregisterQuery(CreateVisualizerObserverQuery);
		DataStorage->UnregisterQuery(DestroyVisualizerObserverQuery);
	}

	GetToolManager()->GetPairedGizmoManager()->DestroyAllGizmosByOwner(this);

	DestroyToolTipOverlay();	

	if (bGizmoBuilderRegistered)
	{
		GetToolManager()->GetPairedGizmoManager()->DeregisterGizmoType(UEditorInteractiveGizmoManager::TransformBuilderIdentifier());
		bGizmoBuilderRegistered = false;
	}

	Super::Shutdown(ShutdownType);
}

void UVisualizerTool::SetToolTipOwner(ISelector* InOwner)
{
	ToolTipOwner = InOwner;

	if (ToolTipOwner && !ToolTipOverlay.IsValid())
	{
		CreateToolTipOverlay();
	}
}

void UVisualizerTool::CreateToolTipOverlay()
{
	UVisualizerViewportOverlayContext* OverlayContext = GetViewportOverlayContext();
	if (!OverlayContext)
	{
		return;
	}

	ToolTipOverlay = SNew(UE::ToolWidgets::SAnchoredToolTipOverlay)
		.ToolTipText_Lambda([WeakThis = TWeakObjectPtr<const UVisualizerTool>(this)]()
		{
			const UVisualizerTool* Tool = WeakThis.Get();
			return Tool ? Tool->GetHoverToolTipText() : FText::GetEmpty();
		});

	// Anchored to the cursor
	OverlayContext->AddOverlayWidget(ToolTipOverlay.ToSharedRef(), INDEX_NONE, EVisualizerOverlayHostPolicy::FollowCursor);
}

void UVisualizerTool::DestroyToolTipOverlay()
{
	if (!ToolTipOverlay.IsValid())
	{
		return;
	}

	if (UVisualizerViewportOverlayContext* OverlayContext = GetViewportOverlayContext())
	{
		OverlayContext->RemoveOverlayWidget(ToolTipOverlay.ToSharedRef());
	}

	ToolTipOverlay.Reset();
}

FText UVisualizerTool::GetHoverToolTipText() const
{
	return ToolTipOwner ? ToolTipOwner->GetHoverToolTipText().Get(FText::GetEmpty()) : FText::GetEmpty();
}

UVisualizerViewportOverlayContext* UVisualizerTool::GetViewportOverlayContext() const
{
	return GetToolManager()->GetContextObjectStore()->FindContext<UVisualizerViewportOverlayContext>();
}

void UVisualizerTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(VisualizerTool::Render);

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
	TRACE_CPUPROFILER_EVENT_SCOPE(VisualizerTool::DrawHUD);

	Super::DrawHUD(Canvas, RenderAPI);

	// Pass render API to all registered visualizers
	ForEachVisualizer([Canvas, RenderAPI](const IVisualizer* Visualizer)
	{
		Visualizer->DrawHUD(Canvas, RenderAPI);
	});
}

void UVisualizerTool::OnTick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(VisualizerTool::OnTick);

	if (bTransformGizmoDirty && Transformers.Num() == 0)
	{
		UpdateGizmo(/* bSilent = */ true);
	}

	// Deferred: a drag release clears and re-takes ownership within one input event.
	if (!ToolTipOwner && ToolTipOverlay.IsValid())
	{
		DestroyToolTipOverlay();
	}
}

namespace UE::InteractiveVisualizers::GizmoSourceLocals
{
	/**
	 * Axes of InGizmoMode present in InSubElements, or None when the mode has no elements at all. Only the
	 * per-axis elements are mapped: the editor gizmo derives its planar, screen space and uniform handles from
	 * the axes it is given.
	 */
	static EAxisList::Type GetModeAxes(ETransformGizmoSubElements InSubElements, EGizmoTransformMode InGizmoMode)
	{
		ETransformGizmoSubElements AxisXElement = ETransformGizmoSubElements::None;
		ETransformGizmoSubElements AxisYElement = ETransformGizmoSubElements::None;
		ETransformGizmoSubElements AxisZElement = ETransformGizmoSubElements::None;

		switch (InGizmoMode)
		{
			case EGizmoTransformMode::Translate:
				AxisXElement = ETransformGizmoSubElements::TranslateAxisX;
				AxisYElement = ETransformGizmoSubElements::TranslateAxisY;
				AxisZElement = ETransformGizmoSubElements::TranslateAxisZ;
				break;

			case EGizmoTransformMode::Rotate:
				AxisXElement = ETransformGizmoSubElements::RotateAxisX;
				AxisYElement = ETransformGizmoSubElements::RotateAxisY;
				AxisZElement = ETransformGizmoSubElements::RotateAxisZ;
				break;

			case EGizmoTransformMode::Scale:
				AxisXElement = ETransformGizmoSubElements::ScaleAxisX;
				AxisYElement = ETransformGizmoSubElements::ScaleAxisY;
				AxisZElement = ETransformGizmoSubElements::ScaleAxisZ;
				break;

			default:
				return EAxisList::None;
		}

		int32 Axes = EAxisList::None;
		if (EnumHasAnyFlags(InSubElements, AxisXElement))
		{
			Axes |= EAxisList::X;
		}
		if (EnumHasAnyFlags(InSubElements, AxisYElement))
		{
			Axes |= EAxisList::Y;
		}
		if (EnumHasAnyFlags(InSubElements, AxisZElement))
		{
			Axes |= EAxisList::Z;
		}

		return static_cast<EAxisList::Type>(Axes);
	}
}

EGizmoTransformMode UVisualizerToolGizmoSource::GetGizmoMode() const
{
	using namespace UE::InteractiveVisualizers::GizmoSourceLocals;

	// Fallback to viewport mode, if not defined
	const EGizmoTransformMode ViewportMode = Super::GetGizmoMode();
	if (GetModeAxes(SubElements, ViewportMode) != EAxisList::None)
	{
		return ViewportMode;
	}

	// The selection has nothing to offer in that mode, so fall back to one it does support
	for (uint8 ModeIndex = static_cast<uint8>(EGizmoTransformMode::Translate); ModeIndex < static_cast<uint8>(EGizmoTransformMode::Max); ++ModeIndex)
	{
		const EGizmoTransformMode CandidateMode = static_cast<EGizmoTransformMode>(ModeIndex);
		if (GetModeAxes(SubElements, CandidateMode) != EAxisList::None)
		{
			return CandidateMode;
		}
	}

	return EGizmoTransformMode::None;
}

EAxisList::Type UVisualizerToolGizmoSource::GetGizmoAxisToDraw(EGizmoTransformMode InGizmoMode) const
{
	return UE::InteractiveVisualizers::GizmoSourceLocals::GetModeAxes(SubElements, InGizmoMode);
}

EToolContextCoordinateSystem UVisualizerToolGizmoSource::GetGizmoCoordSystemSpace() const
{
	// Local, so deltas arrive in the frame UpdateGizmo aligned the gizmo to.
	return EToolContextCoordinateSystem::Local;
}

bool UVisualizerToolGizmoSource::GetVisible(const EViewportContext InViewportContext) const
{
	return bVisible;
}

bool UVisualizerToolGizmoSource::CanInteract(const EViewportContext InViewportContext) const
{
	// A hidden gizmo must not capture input either.
	return bVisible;
}

void UVisualizerTool::CreateGizmo()
{
	// Gizmo builders are registered per gizmo manager and are not inherited from the parent tools context.
	// So it requires specific builder registration to ensure CreateTransformGizmo returns a gizmo.
	if (!bGizmoBuilderRegistered)
	{
		GetToolManager()->GetPairedGizmoManager()->RegisterGizmoType(
			UEditorInteractiveGizmoManager::TransformBuilderIdentifier(),
			NewObject<UEditorTransformGizmoBuilder>(this));
		bGizmoBuilderRegistered = true;
	}

	// Gizmo survives a selection asking for different elements and only ever has to be created once
	// Visibility is handled in UpdateGizmo
	GizmoSource = NewObject<UVisualizerToolGizmoSource>(this);
	GizmoSource->SetContext(GetToolManager()->GetContextObjectStore()->FindContext<UEditorTransformGizmoContextObject>());

	// Empty instance identifier to keep it private to the tool.
	TransformGizmo = UE::EditorTransformGizmoUtil::CreateTransformGizmo(GetToolManager(), FString(), this);
	if (ensure(TransformGizmo))
	{
		TransformGizmo->TransformGizmoSource = GizmoSource.Get();
		SetGizmoActiveTarget();
	}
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

void UVisualizerTool::SetGizmoActiveTarget()
{
	if (!TransformGizmo)
	{
		return;
	}

	TransformGizmo->SetActiveTarget(TransformProxy, nullptr);

	// Hit testing runs against the proxy, and silently misses everything while it is unset.
	if (UGizmoElementHitMultiTarget* HitMultiTarget = Cast<UGizmoElementHitMultiTarget>(TransformGizmo->HitTarget))
	{
		HitMultiTarget->GizmoTransformProxy = TransformProxy;
	}
}

void UVisualizerTool::ClearGizmoActiveTarget()
{
	if (TransformGizmo)
	{
		TransformGizmo->ClearActiveTarget();
	}
}

bool UVisualizerTool::HasGizmoActiveTarget() const
{
	return TransformGizmo && TransformGizmo->ActiveTarget != nullptr;
}

void UVisualizerTool::SetGizmoVisibility(bool bVisible)
{
	if (!TransformGizmo || !GizmoSource)
	{
		return;
	}

	// Both flags: the gizmo tests its own against the source's, and the source's is what gates interaction.
	TransformGizmo->SetVisibility(bVisible);
	GizmoSource->SetVisible(bVisible);
}

bool UVisualizerTool::IsGizmoVisible() const
{
	return GizmoSource && GizmoSource->GetVisible(EViewportContext::Focused);
}

void UVisualizerTool::SetGizmoTransform(const FTransform& NewTransform, bool bSilent)
{
	// The gizmo has no transform of its own, it reads the proxy's every frame, so moving the proxy is the whole
	// operation. Pivot mode is what keeps a silent move from reaching the tool's transform handlers.
	TGuardValue<bool> PivotModeGuard(TransformProxy->bSetPivotMode, bSilent);
	TransformProxy->SetTransform(NewTransform);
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
	if (HittingSelector == nullptr && !IsGizmoVisible())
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
		SetGizmoActiveTarget();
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

void UVisualizerTool::ForgetDestroyedSelector(IVisualizer* DestroyedVisualizer)
{
	const ISelector* DestroyedSelector = DestroyedVisualizer ? DestroyedVisualizer->GetSelector() : nullptr;
	if (DestroyedSelector == nullptr)
	{
		return;
	}

	if (HoverOwner == DestroyedSelector)
	{
		HoverOwner = nullptr;
	}

	if (ToolTipOwner == DestroyedSelector)
	{
		SetToolTipOwner(nullptr);
	}
}

void UVisualizerTool::UpdateSelectorHover(const FInputDeviceRay& DevicePos)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(VisualizerTool::UpdateSelectorHover);

	const IToolsContextQueriesAPI* QueriesAPI = GetToolManager()->GetContextQueriesAPI();

	ISelector* BestSelector = nullptr;
	double BestDepth = TNumericLimits<double>::Max();

	const auto TestHover = [&BestSelector, &BestDepth, &DevicePos, QueriesAPI](ISelector* Selector)
	{
		const FInputRayHit Hit = Selector->HoverHitTest(DevicePos, QueriesAPI);
		if (Hit.bHit && Hit.HitDepth < BestDepth)
		{
			BestDepth = Hit.HitDepth;
			BestSelector = Selector;
		}
	};

	ForEachSelector(TestHover);

	// Handles of selected targets take precedence over persistent visualizers in front of them.
	if (BestSelector == nullptr)
	{
		ForEachPersistentSelector(TestHover);
	}

	if (HoverOwner != BestSelector)
	{
		UE_LOGF(LogVisualizerTool, Verbose, "Hover transition: %p -> %p", HoverOwner, BestSelector);
		if (HoverOwner)
		{
			HoverOwner->OnHoverExit();
		}
		HoverOwner = BestSelector;
	}

	// Every update, not just a transition: a manipulator raised by hover can stop being manipulable while
	// hover ownership stays put, and a gizmo left on screen then reads as dead rather than hidden. Deferred to
	// OnTick, where rebuilding it is safe.
	bTransformGizmoDirty = true;

	if (HoverOwner)
	{
		HoverOwner->OnHoverUpdate(DevicePos, QueriesAPI);
	}

	SetToolTipOwner(HoverOwner);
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

	// Also becomes the tooltip owner
	SetToolTipOwner(HandlingSelector);

	UpdateGizmo(/* bSilent = */ true);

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
	SetGizmoVisibility(false);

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
	SetToolTipOwner(nullptr);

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
		SetGizmoActiveTarget();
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

		ClearGizmoActiveTarget();
		SetGizmoVisibility(false);

		TransformProxy->BeginTransformEditSequence();

		check(LastProxyTransform.IsSet());
		MouseTransformState = FMouseTransformState{ LastProxyTransform.GetValue() };
	}
}

void UVisualizerTool::UpdateGizmo(bool bSilent)
{
	using namespace UE::InteractiveVisualizers;

	if (!HasGizmoActiveTarget() ||
		!ensureAlwaysMsgf(Transformers.Num() == 0, TEXT("Cannot call UpdateGizmo while a transform is in progress!")))
	{
		return;
	}

	GizmoSource->SetGizmoSubElements(GetDesiredGizmoSubElements());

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

			// A drag restricted to an axis only makes sense in the frame that defined it, so it overrides the pivot orientation mode. 
			Selector->EnumerateTransformTargets([&NewTransform, &TargetLocalToWorld](const FTransformTarget& TransformTarget)
			{
				if (TransformTarget.DragConstraintAxis.IsSet())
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

	SetGizmoTransform(NewTransform, bSilent);

	bHasActiveSelection = NumActiveSelections > 0;

	// A selection that asked for no gizmo keeps it hidden: its handle is the manipulator.
	SetGizmoVisibility(bHasActiveSelection && GizmoSource->GetGizmoSubElements() != ETransformGizmoSubElements::None);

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

namespace UE::InteractiveVisualizers::VisualizerToolLocals
{
	template <typename VisualizerColumnType>
	void ForEachVisualizerInColumn(
		UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::QueryHandle Query,
		const UWorld* World,
		const TFunction<void(const IVisualizer* Visualizer)>& Callback)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Queries;

		DataStorage.RunQuery(Query, CreateDirectQueryCallbackBinding([&Callback, World](
			const IDirectQueryContext& QueryContext,
			const VisualizerColumnType* VisualizerColumns,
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
}

void UVisualizerTool::ForEachVisualizer(TFunction<void(const IVisualizer* Visualizer)> Callback) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::InteractiveVisualizers::VisualizerToolLocals;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	const UWorld* World = ToolWorld.Get();
	if (!DataStorage || !Callback || !World)
	{
		return;
	}

	ForEachVisualizerInColumn<FITFPersistentVisualizerColumn>(*DataStorage, ROPersistentVisualizerQuery, World, Callback);
	ForEachVisualizerInColumn<FITFVisualizerColumn>(*DataStorage, ROVisualizerQuery, World, Callback);
}

void UVisualizerTool::ForEachSelector(TFunction<void(ISelector* Selector)> Callback) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	const UWorld* World = ToolWorld.Get();
	if (!DataStorage || !Callback || !World)
	{
		return;
	}

	DataStorage->RunQuery(RWVisualizerQuery, CreateDirectQueryCallbackBinding([&Callback, World](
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

void UVisualizerTool::ForEachPersistentSelector(TFunction<void(ISelector* Selector)> Callback) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	const UWorld* World = ToolWorld.Get();
	if (!DataStorage || !Callback || !World)
	{
		return;
	}

	DataStorage->RunQuery(ROPersistentVisualizerQuery, CreateDirectQueryCallbackBinding([&Callback, World](
		const IDirectQueryContext& QueryContext,
		const FITFPersistentVisualizerColumn* VisualizerColumns,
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
	const UWorld* World = ToolWorld.Get();
	if (!DataStorage || !Callback || !World)
	{
		return;
	}

	DataStorage->RunQuery(RWVisualizerQuery, CreateDirectQueryCallbackBinding([&Callback, World](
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
