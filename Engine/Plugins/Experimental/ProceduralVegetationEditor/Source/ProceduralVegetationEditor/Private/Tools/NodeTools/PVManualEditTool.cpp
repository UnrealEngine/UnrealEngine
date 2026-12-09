// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVManualEditTool.h"

#include "InteractiveGizmoManager.h"
#include "PreviewMesh.h"
#include "PrimitiveDrawingUtils.h"
#include "PVEditorCommon.h"
#include "ScopedTransaction.h"
#include "UnrealClient.h"

#include "BaseBehaviors/KeyInputBehavior.h"
#include "BaseBehaviors/MouseHoverBehavior.h"
#include "BaseBehaviors/MouseWheelBehavior.h"
#include "BaseBehaviors/SingleClickBehavior.h"

#include "BaseGizmos/AxisAngleGizmo.h"
#include "BaseGizmos/TransformGizmoUtil.h"
#include "BaseGizmos/TransformProxy.h"

#include "Components/InstancedStaticMeshComponent.h"

#include "DataTypes/PVGrowthData.h"

#include "Materials/MaterialInterface.h"

#include "Misc/TransactionObjectEvent.h"

#include "Nodes/PVManualEditSettings.h"

#include "Subsystems/IPCGBaseSubsystem.h"

#include "Tools/EdModeInteractiveToolsContext.h"
#include "Tools/Helpers/PVManualEditToolHelpers.h"

#include "Visualizations/PVSkeletonVisualizerComponent.h"


UPVManualEditTool::UPVManualEditTool()
{
	SetFlags(RF_Transactional);
}

void UPVManualEditTool::Setup()
{
	Super::Setup();

	USingleClickInputBehavior* ClickBehavior = NewObject<USingleClickInputBehavior>(this);
	ClickBehavior->Initialize(this);
	AddInputBehavior(ClickBehavior);

	UMouseHoverBehavior* MouseHoverBehavior = NewObject<UMouseHoverBehavior>(this);
	MouseHoverBehavior->Initialize(this);
	AddInputBehavior(MouseHoverBehavior);

	// Captured by the tool so they take priority over the viewport's own W/E/R widget-mode bindings
	UKeyInputBehavior* TransformModeKeyBehavior = NewObject<UKeyInputBehavior>(this);
	TransformModeKeyBehavior->bRequireAllKeys = false;
	TransformModeKeyBehavior->ModifierCheckFunc = [](const FInputDeviceState& Input)
		{
			// W is also fly-camera forward, which the viewport drives while a mouse button is held
			return !Input.Mouse.Right.bDown && !Input.Mouse.Middle.bDown;
		};
	TransformModeKeyBehavior->Initialize(this, TArray<FKey>{EKeys::W, EKeys::E, EKeys::R});
	AddInputBehavior(TransformModeKeyBehavior);

	// Behind Ctrl so the bare wheel keeps zooming the viewport
	UMouseWheelInputBehavior* SelectionSizeWheelBehavior = NewObject<UMouseWheelInputBehavior>(this);
	SelectionSizeWheelBehavior->ModifierCheckFunc = [](const FInputDeviceState& Input)
		{
			return Input.bCtrlKeyDown;
		};
	SelectionSizeWheelBehavior->Initialize(this);
	AddInputBehavior(SelectionSizeWheelBehavior);

	TransformProxy = NewObject<UTransformProxy>(this);

	CombinedGizmo = UE::TransformGizmoUtil::CreateCustomTransformGizmo(GetToolManager(), ETransformGizmoSubElements::FullTranslateRotateScale, this);
	CombinedGizmo->SetActiveTarget(TransformProxy, GetToolManager());
	CombinedGizmo->SetVisibility(false);
	CombinedGizmo->bUseContextGizmoMode = false;
	CombinedGizmo->bUseContextCoordinateSystem = false;
	ApplyTransformEditMode();
	for (UActorComponent* Component : CombinedGizmo->GetGizmoActor()->GetComponents())
	{
		if (UPrimitiveComponent* PrimitiveComponent = Cast<UPrimitiveComponent>(Component))
		{
			PrimitiveComponent->HitProxyPriority = HPP_Foreground;
		}
	}

	TransformProxy->OnBeginTransformEdit.AddUObject(this, &UPVManualEditTool::OnGizmoTransformBegin);
	TransformProxy->OnTransformChanged.AddUObject(this, &UPVManualEditTool::OnGizmoTransformChanged);
	TransformProxy->OnEndTransformEdit.AddUObject(this, &UPVManualEditTool::OnGizmoTransformEnd);

	PreviewComponent = NewObject<UPVSkeletonVisualizerComponent>(PreviewActor, TEXT("PVVisualizerComponent"), RF_Transient);
	PreviewComponent->SetupAttachment(PreviewActor->GetRootComponent());
	PreviewComponent->RegisterComponent();
	PreviewComponent->GetDynamicMeshComponent()->RegisterComponentWithWorld(TargetWorld);
	PreviewComponent->GetPointMeshInstancerComponent()->RegisterComponentWithWorld(TargetWorld);
	PreviewComponent->SetUseMeshPreview(true);
	PreviewComponent->SetVisibility(false);
	PreviewComponent->OnDrawPoint.BindWeakLambda(NodeSettings, 
		[Settings = GetNodeSettings<UPVManualEditSettings>()](const int32 PointBudNumber, FVector& PointLocation, float& PointScale)
			{
				const bool bIsRemoved = Settings->ManualEditSettings.RemovedPoints[PointBudNumber];
				if (!bIsRemoved)
				{
					PointLocation += FVector(Settings->ManualEditSettings.RelativeOffsets[PointBudNumber]);
					PointScale = PV::ManualEdit::ApplyRelativeScale(PointScale, Settings->ManualEditSettings.RelativeScales[PointBudNumber]);
				}
				return !bIsRemoved;
			}
	);
	
	InitializeTool();
}

void UPVManualEditTool::OnTick(float DeltaTime)
{
	Super::OnTick(DeltaTime);

	FViewport* FocusedViewport = GetToolManager()->GetContextQueriesAPI()->GetFocusedViewport();
	if (!FocusedViewport)
	{
		return;
	}

	if (PendingHitProxyInvalidations > 0)
	{
		--PendingHitProxyInvalidations;
		FocusedViewport->InvalidateHitProxy();
	}
}

void UPVManualEditTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	FPrimitiveDrawInterface* PDI = RenderAPI ? RenderAPI->GetPrimitiveDrawInterface() : nullptr;
	if (!PDI || !IsToolInitialized())
	{
		return;
	}

	const TObjectPtr<UPVManualEditSettings> ManualEditSettings = GetNodeSettings<UPVManualEditSettings>();
	const FPVSkeletonSelectionParams& SelectionParams = ManualEditSettings->ManualEditSettings.SkeletonSelectionParams;

	RenderSelectionHighlights(PDI, ManualEditSettings);
	RenderHoverHighlight(PDI);
	if (SelectionParams.SkeletonSelectionMode == ESkeletonSelectionMode::SelectByEuclideanDistance)
	{
		RenderInfluenceRadius(PDI, SelectionParams.SelectionDistance);
	}
}

void UPVManualEditTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (GEditor->IsTransactionActive())
	{
		GEditor->EndTransaction();
	}
	
	if (CombinedGizmo)
	{
		GetToolManager()->GetPairedGizmoManager()->DestroyGizmo(CombinedGizmo);
		CombinedGizmo = nullptr;
	}

	TransformProxy = nullptr;

	Super::Shutdown(ShutdownType);
}

FInputRayHit UPVManualEditTool::IsHitByClick(const FInputDeviceRay& ClickPos)
{
	if (!IsToolInitialized())
	{
		return FInputRayHit();
	}

	if (FViewport* FocusedViewport = GetToolManager()->GetContextQueriesAPI()->GetFocusedViewport())
	{
		if (FocusedViewport->GetHitProxy(ClickPos.ScreenPosition.X, ClickPos.ScreenPosition.Y))
		{
			return FInputRayHit(1.0f);
		}
	}

	Selection->ClearSelection();
	CombinedGizmo->SetVisibility(false);
	return FInputRayHit();
}

void UPVManualEditTool::OnClicked(const FInputDeviceRay& ClickPos)
{
	if (!IsToolInitialized())
	{
		return;
	}

	FViewport* FocusedViewport = GetToolManager()->GetContextQueriesAPI()->GetFocusedViewport();
	if (!FocusedViewport)
	{
		return;
	}

	HHitProxy* HitProxy = FocusedViewport->GetHitProxy(ClickPos.ScreenPosition.X, ClickPos.ScreenPosition.Y);
	if (!HitProxy)
	{
		return;
	}

	int32 HitBranchIndex = INDEX_NONE;
	int32 HitBranchPointIndex = INDEX_NONE;

	if (const int32 InstanceIndex = PV::Tools::GetPointIndexFromHitProxy(HitProxy); InstanceIndex != INDEX_NONE)
	{
		PreviewComponent->GetPointDataFromInstanceIndex(InstanceIndex, HitBranchIndex, HitBranchPointIndex);
	}

	if (const UPVSkeletonVisualizerComponent* SkeletonVisualizerComponent = PV::Tools::GetVisualizerComponentFromHitProxy(HitProxy))
	{
		if (!PV::Tools::FindBranchSelectionFromRay(SkeletonVisualizerComponent, ClickPos.WorldRay, HitBranchIndex, HitBranchPointIndex))
		{
			Selection->ClearSelection();
			CombinedGizmo->SetVisibility(false);
			return;
		}
	}
	
	if (HitBranchIndex == INDEX_NONE || HitBranchPointIndex == INDEX_NONE)
	{
		return;
	}

	const TObjectPtr<UPVManualEditSettings> ManualEditSettings = GetNodeSettings<UPVManualEditSettings>();
	if (ManualEditSettings->ManualEditSettings.ManualEditMode == EManualEditMode::TRS)
	{
		ApplySelectionAtClick(HitBranchIndex, HitBranchPointIndex);
	}
	else if (ManualEditSettings->ManualEditSettings.ManualEditMode == EManualEditMode::BranchRemoval)
	{
		ApplyBranchRemovalAtClick(HitBranchIndex, HitBranchPointIndex);
	}
}

FInputRayHit UPVManualEditTool::BeginHoverSequenceHitTest(const FInputDeviceRay& PressPos)
{
	static const FInputRayHit NullHit;

	FViewport* FocusedViewport = GetToolManager()->GetContextQueriesAPI()->GetFocusedViewport();
	if (!FocusedViewport)
	{
		return NullHit;
	}

	HHitProxy* HitProxy = FocusedViewport->GetHitProxy(PressPos.ScreenPosition.X, PressPos.ScreenPosition.Y);
	if (!HitProxy)
	{
		return NullHit;
	}

	return HitProxy->IsA(HInstancedStaticMeshInstance::StaticGetType()) || PV::Tools::GetVisualizerComponentFromHitProxy(HitProxy)
		? FInputRayHit(1.0f)
		: NullHit;
}

void UPVManualEditTool::OnBeginHover(const FInputDeviceRay& DevicePos)
{}

bool UPVManualEditTool::OnUpdateHover(const FInputDeviceRay& DevicePos)
{
	// Reset every frame so an off-target sample clears the highlight even if the viewport / hit-proxy checks pass.
	HoveredBranchIndex = INDEX_NONE;
	HoveredBranchPointIndex = INDEX_NONE;
	HoveredType = PV::Tools::ESkeletonHoverType::None;

	if (!IsToolInitialized())
	{
		return false;
	}

	FViewport* FocusedViewport = GetToolManager()->GetContextQueriesAPI()->GetFocusedViewport();
	if (!FocusedViewport)
	{
		return false;
	}

	HHitProxy* HitProxy = FocusedViewport->GetHitProxy(DevicePos.ScreenPosition.X, DevicePos.ScreenPosition.Y);
	if (!HitProxy)
	{
		return false;
	}

	if (const int32 InstanceIndex = PV::Tools::GetPointIndexFromHitProxy(HitProxy); InstanceIndex != INDEX_NONE)
	{
		if (PreviewComponent->GetPointDataFromInstanceIndex(InstanceIndex, HoveredBranchIndex, HoveredBranchPointIndex))
		{
			HoveredType = PV::Tools::ESkeletonHoverType::Point;
			return true;
		}
	}

	if (HoveredBranchIndex == INDEX_NONE || HoveredBranchPointIndex == INDEX_NONE)
	{
		if (const UPVSkeletonVisualizerComponent* SkeletonVisualizerComponent = PV::Tools::GetVisualizerComponentFromHitProxy(HitProxy))
		{
			if (PV::Tools::FindBranchSelectionFromRay(SkeletonVisualizerComponent, DevicePos.WorldRay, HoveredBranchIndex, HoveredBranchPointIndex))
			{
				HoveredType = PV::Tools::ESkeletonHoverType::Edge;
				return true;
			}
		}
	}

	return false;
}

void UPVManualEditTool::OnEndHover()
{
	HoveredBranchIndex = INDEX_NONE;
	HoveredBranchPointIndex = INDEX_NONE;
	HoveredType = PV::Tools::ESkeletonHoverType::None;
}

bool UPVManualEditTool::MatchesContext(const FTransactionContext& InContext,
                                         const TArray<TPair<UObject*, FTransactionObjectEvent>>& TransactionObjectContexts) const
{
	if (!NodeToolContext)
	{
		return false;
	}

	for (const auto& [Object, Context] : TransactionObjectContexts)
	{
		if (Object == NodeSettings)
		{
			return true;
		}
	}

	return false;
}

void UPVManualEditTool::PostUndo(bool bSuccess)
{
	if (!bSuccess)
	{
		return;
	}

	GetNodeSettings()->PostEditChange();
	PreviewComponent->RebuildSkeleton();
}

void UPVManualEditTool::OnNodeSettingsChanged(UPCGSettings* InNodeSettings, EPCGChangeType InChangeType)
{
	if (!IsToolInitialized())
	{
		return;
	}

	if (InChangeType == EPCGChangeType::Settings)
	{
		ApplyTransformEditMode();

		if (Selection->HasSelection())
		{
			const TObjectPtr<UPVManualEditSettings> ManualEditSettings = GetNodeSettings<UPVManualEditSettings>();
			TArray<FVector3f>& Offsets = ManualEditSettings->ManualEditSettings.RelativeOffsets;

			Selection->ExtendSelection(GetEffectiveSelectionParams(), Offsets);

			const int32 SelectedPointIndex = Attributes.BranchPoints[Selection->GetSelectedBranchIndex()][Selection->GetSelectedBranchPointIndex()];
			const int32 SelectedPointBudBumber = Attributes.PointBudNumber[SelectedPointIndex];
			const FVector Position = FVector(Attributes.PointPosition[SelectedPointIndex] + Offsets[SelectedPointBudBumber]);
			CombinedGizmo->SetVisibility(true);
			CombinedGizmo->ReinitializeGizmoTransform(FTransform(Position));
		}
		else
		{
			CombinedGizmo->SetVisibility(false);
		}
	}
	else if (InChangeType == EPCGChangeType::ExternalModification)
	{
		PreviewComponent->RebuildSkeleton();
	}
}

void UPVManualEditTool::OnNodeExecuted()
{
	InitializeTool();
}

void UPVManualEditTool::InitializeTool()
{
	if (!PreviewComponent)
	{
		return;
	}

	const TSharedPtr<FManagedArrayCollection>& CurrentCollection = GetCollection();
	if (CurrentCollection == nullptr || !Attributes.InitializeFromCollection(*CurrentCollection))
	{
		Selection.Reset();
		PreviewComponent->SetVisibility(false);
		return;
	}
	
	ensureMsgf(
		GetInputData()->IsA<UPVGrowthData>(),
		TEXT("UPVManualEditTool requires UPVGrowthData, got %s"),
		*GetInputData()->GetClass()->GetName()
	);

	Selection = MakeUnique<FSkeletonPointsSelection>(CurrentCollection);
	BranchNumberToIndex.Init(Attributes.BranchNumber);
	if (CombinedGizmo)
	{
		CombinedGizmo->SetVisibility(false);
	}

	const TObjectPtr<UPVManualEditSettings> ManualEditSettings = GetNodeSettings<UPVManualEditSettings>();

	TArray<FVector3f>& Offsets = ManualEditSettings->ManualEditSettings.RelativeOffsets;
	TArray<float>& RelativeScales = ManualEditSettings->ManualEditSettings.RelativeScales;
	TArray<bool>& RemovedPoints = ManualEditSettings->ManualEditSettings.RemovedPoints;

	if (const int32* MaxBudNumber = Algo::MaxElement(Attributes.PointBudNumber))
	{
		if (Offsets.Num() < (*MaxBudNumber + 1))
		{
			Offsets.SetNumZeroed(*MaxBudNumber + 1);
		}
		if (RelativeScales.Num() < (*MaxBudNumber + 1))
		{
			// New entries default to 1, not 0, so that untouched points keep their authored pscale
			const int32 FirstNewBudNumber = RelativeScales.Num();
			RelativeScales.SetNum(*MaxBudNumber + 1);
			for (int32 BudNumber = FirstNewBudNumber; BudNumber < RelativeScales.Num(); ++BudNumber)
			{
				RelativeScales[BudNumber] = 1.0f;
			}
		}
		if (RemovedPoints.Num() < (*MaxBudNumber + 1))
		{
			RemovedPoints.SetNumZeroed(*MaxBudNumber + 1);
		}
	}

	PreviewComponent->SetVisibility(true);
	PreviewComponent->SetCollection(CurrentCollection);
	PreviewComponent->SetBuildOctree(true);
	PreviewComponent->SetUseMeshPreview(true);
}

bool UPVManualEditTool::IsToolInitialized() const
{
	return HasCollection() && Attributes.IsValid() && Selection.IsValid();
}

void UPVManualEditTool::OnGizmoTransformBegin(UTransformProxy* InTransformProxy)
{
	if (!IsToolInitialized())
	{
		return;
	}

	// The gizmo captures this scale before we get here and derives its own delta as StartScale * (1 + Delta), so a
	// non-positive value leaves it unable to report any change. Repair the proxy for the next drag and sit this one out.
	GizmoScaleAtDragStart = InTransformProxy->GetTransform().GetScale3D();
	if (GizmoScaleAtDragStart.GetMin() <= 0.0)
	{
		GizmoScaleAtDragStart = FVector::ZeroVector;
		if (CombinedGizmo)
		{
			CombinedGizmo->SetNewChildScale(FVector::OneVector);
		}
	}

	const FPVManualEditParams& ManualEditParams = GetNodeSettings<UPVManualEditSettings>()->ManualEditSettings;

	const TArray<float>& RelativeScales = ManualEditParams.RelativeScales;
	RelativeScalesAtDragStart.Reset();
	for (const FSkeletonPointsSelection::FSelectedPoint& SelectedPoint : Selection->GetSelectedPoints())
	{
		const int32 BudNumber = GetEditableBudNumber(SelectedPoint);
		if (RelativeScales.IsValidIndex(BudNumber))
		{
			RelativeScalesAtDragStart.Add(BudNumber, RelativeScales[BudNumber]);
		}
	}

	OffsetsAtDragStart = ManualEditParams.RelativeOffsets;
	RotationAtDragStart = FQuat4f(InTransformProxy->GetTransform().GetRotation());
	PivotAtDragStart = FVector3f::ZeroVector;

	if (Selection->HasSelection())
	{
		const TArray<int32>& AnchorBranchPoints = Attributes.BranchPoints[Selection->GetSelectedBranchIndex()];
		if (AnchorBranchPoints.IsValidIndex(Selection->GetSelectedBranchPointIndex()))
		{
			const int32 AnchorPointIndex = AnchorBranchPoints[Selection->GetSelectedBranchPointIndex()];
			const int32 AnchorBudNumber = Attributes.PointBudNumber[AnchorPointIndex];
			PivotAtDragStart = Attributes.PointPosition[AnchorPointIndex]
				+ (OffsetsAtDragStart.IsValidIndex(AnchorBudNumber) ? OffsetsAtDragStart[AnchorBudNumber] : FVector3f::ZeroVector);
		}
	}

	BuildSoftRotationPoints();

	GEditor->BeginTransaction(NSLOCTEXT("PVManualEditTool", "MoveTransform", "Move Transform"));
	bIsTransforming = true;
	NodeSettings->Modify();
}

void UPVManualEditTool::OnGizmoTransformChanged(UTransformProxy* InTransformProxy, FTransform InTransform)
{
	if (!IsToolInitialized())
	{
		return;
	}

	if (Selection->HasSelection())
	{
		const TObjectPtr<UPVManualEditSettings> ManualEditSettings = GetNodeSettings<UPVManualEditSettings>();
		TArray<FVector3f>& Offsets = ManualEditSettings->ManualEditSettings.RelativeOffsets;

		const int32 PrimarySelectedBranch = Selection->GetSelectedBranchIndex();
		const int32 PrimarySelectedBranchPointIndex = Selection->GetSelectedBranchPointIndex();

		const TArray<int32>& PrimaryBranchPoints = Attributes.BranchPoints[PrimarySelectedBranch];
		const int32 PrimarySelectedPointIndex = PrimaryBranchPoints[PrimarySelectedBranchPointIndex];
		const int32 PrimaryPointBudNumber = Attributes.PointBudNumber[PrimarySelectedPointIndex];

		const FVector3f OriginalPosition = Attributes.PointPosition[PrimarySelectedPointIndex] + Offsets[PrimaryPointBudNumber];
		const FVector3f NewPosition = FVector3f(InTransform.GetLocation());
		const FVector3f Offset = NewPosition - OriginalPosition;
		if (!Offset.IsZero() && ManualEditSettings->ManualEditSettings.TransformEditMode == ETransformEditMode::Translate)
		{
			for (const FSkeletonPointsSelection::FSelectedPoint& SelectedPoint : Selection->GetSelectedPoints())
			{
				const int32 SelectedPointBudNumber = GetEditableBudNumber(SelectedPoint);
				if (Offsets.IsValidIndex(SelectedPointBudNumber))
				{
					Offsets[SelectedPointBudNumber] += Offset * SelectedPoint.Weight;
				}
			}
		}

		// Restricted to a rotate drag because it writes offsets absolutely from the drag-start snapshot, which would
		// undo the translation above. Runs even at identity, so rotating back to where the drag began restores exactly.
		if (ManualEditSettings->ManualEditSettings.TransformEditMode == ETransformEditMode::Rotate)
		{
			ApplySoftRotation(FQuat4f(InTransform.GetRotation()) * RotationAtDragStart.Inverse(), Offsets);
		}

		if (GizmoScaleAtDragStart.GetMin() <= 0.0)
		{
			return;
		}

		if (ManualEditSettings->ManualEditSettings.TransformEditMode == ETransformEditMode::Scale)
		{
			// Points carry a single scale, so take the axis the drag actually moved: an axis handle changes one component,
			// a plane handle two by the same factor and the uniform handle all three, leaving the untouched axes at a ratio
			// of exactly 1. Floored because the handles keep going as the cursor passes the pivot, through zero and negative.
			const FVector CurrentScale = InTransform.GetScale3D();
			float DragScaleRatio = 1.0f;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const float AxisRatio =
					FMath::Max(static_cast<float>(CurrentScale[Axis]), PV::EditorCommon::MinRelativeScale)
					/ static_cast<float>(GizmoScaleAtDragStart[Axis]);

				if (FMath::Abs(AxisRatio - 1.0f) > FMath::Abs(DragScaleRatio - 1.0f))
				{
					DragScaleRatio = AxisRatio;
				}
			}

			TArray<float>& RelativeScales = ManualEditSettings->ManualEditSettings.RelativeScales;
			for (const FSkeletonPointsSelection::FSelectedPoint& SelectedPoint : Selection->GetSelectedPoints())
			{
				const int32 BudNumber = GetEditableBudNumber(SelectedPoint);
				const float* ScaleAtDragStart = RelativeScalesAtDragStart.Find(BudNumber);
				if (ScaleAtDragStart && RelativeScales.IsValidIndex(BudNumber))
				{
					// Weighting the exponent rather than the ratio keeps the multiplier positive at every falloff weight
					RelativeScales[BudNumber] = FMath::Clamp(
						*ScaleAtDragStart * FMath::Pow(DragScaleRatio, SelectedPoint.Weight),
						PV::EditorCommon::MinRelativeScale,
						PV::EditorCommon::MaxRelativeScale
					);
				}
			}
		}
	}
}

void UPVManualEditTool::OnGizmoTransformEnd(UTransformProxy* InTransformProxy)
{
	// Runs before the initialization check: the scale handles derive their delta by multiplying the proxy's existing
	// scale, so a zero or negative left on the proxy here would make them permanently dead
	bIsTransforming = false;
	RelativeScalesAtDragStart.Reset();
	SoftRotationPoints.Reset();
	OffsetsAtDragStart.Reset();
	RotationAtDragStart = FQuat4f::Identity;
	PivotAtDragStart = FVector3f::ZeroVector;
	GizmoScaleAtDragStart = FVector::OneVector;
	if (CombinedGizmo)
	{
		CombinedGizmo->SetNewChildScale(FVector::OneVector);
	}

	// Closed before the initialization check too: if the graph re-cooked mid-drag the transaction would otherwise stay
	// open and swallow every later editor edit into this one undo step
	if (GEditor->IsTransactionActive())
	{
		GEditor->EndTransaction();
	}

	if (!IsToolInitialized())
	{
		return;
	}

	GetNodeSettings()->PostEditChange();
	PreviewComponent->RebuildSkeleton();
}

void UPVManualEditTool::BuildSoftRotationPoints()
{
	SoftRotationPoints.Reset();

	if (!Selection->HasSelection())
	{
		return;
	}

	// The band is keyed by bud number so it survives the branch root points that two branches share
	TMap<int32, float> BandStrengthByBudNumber;
	for (const FSkeletonPointsSelection::FSelectedPoint& SelectedPoint : Selection->GetSelectedPoints())
	{
		const TArray<int32>& BranchPoints = Attributes.BranchPoints[SelectedPoint.BranchIndex];
		if (BranchPoints.IsValidIndex(SelectedPoint.BranchPointIndex))
		{
			float& Strength = BandStrengthByBudNumber.FindOrAdd(Attributes.PointBudNumber[BranchPoints[SelectedPoint.BranchPointIndex]], 0.0f);
			Strength = FMath::Max(Strength, SelectedPoint.RotationStrength);
		}
	}

	struct FWalkEntry
	{
		int32 BranchIndex = INDEX_NONE;
		int32 BranchPointIndex = INDEX_NONE;
		float InheritedStrength = 0.0f;
	};

	TArray<FWalkEntry> Stack;
	Stack.Push({Selection->GetSelectedBranchIndex(), Selection->GetSelectedBranchPointIndex(), 0.0f});

	float FurthestStrength = 0.0f;
	while (!Stack.IsEmpty())
	{
		const FWalkEntry Entry = Stack.Pop();

		const TArray<int32>& BranchPoints = Attributes.BranchPoints[Entry.BranchIndex];
		if (!BranchPoints.IsValidIndex(Entry.BranchPointIndex))
		{
			continue;
		}
		const int32 PointIndex = BranchPoints[Entry.BranchPointIndex];

		// Clamped against the inherited value so strength never falls off going outwards. Euclidean selection is not
		// monotone along a branch, and a dip would kink the branch where its own parent had already rotated further.
		const float* BandStrength = BandStrengthByBudNumber.Find(Attributes.PointBudNumber[PointIndex]);
		const float Strength = FMath::Max(BandStrength ? *BandStrength : 0.0f, Entry.InheritedStrength);

		const int32 BudNumber = GetEditableBudNumber({Entry.BranchIndex, Entry.BranchPointIndex});
		if (OffsetsAtDragStart.IsValidIndex(BudNumber))
		{
			SoftRotationPoints.Add({BudNumber, Attributes.PointPosition[PointIndex] + OffsetsAtDragStart[BudNumber], Strength});
			FurthestStrength = FMath::Max(FurthestStrength, Strength);
		}

		if (BranchPoints.IsValidIndex(Entry.BranchPointIndex + 1))
		{
			Stack.Push({Entry.BranchIndex, Entry.BranchPointIndex + 1, Strength});
		}

		// Entered at their shared root point rather than past it, so branches co-rooted with this one are found too
		for (const int32 ChildBranchIndex : PV::PlantTraversalHelper::GetBranchPointChildBranchIndices(
			Attributes.BranchChildren, Attributes.BranchParents, BranchNumberToIndex, Attributes.BranchPoints,
			Entry.BranchIndex, Entry.BranchPointIndex))
		{
			Stack.Push({ChildBranchIndex, 0, Strength});
		}
	}

	// Normalized over what actually rotates rather than over the selection: a Euclidean band reaches its full strength
	// on points outside the subtree, which would leave the subtree permanently lagging the gizmo. No strength at all
	// means the band never covered the subtree, and the whole thing rotates rigidly.
	if (FurthestStrength <= 0.0f)
	{
		for (FSoftRotationPoint& RotationPoint : SoftRotationPoints)
		{
			RotationPoint.Strength = 1.0f;
		}
	}
	else if (!FMath::IsNearlyEqual(FurthestStrength, 1.0f))
	{
		for (FSoftRotationPoint& RotationPoint : SoftRotationPoints)
		{
			RotationPoint.Strength /= FurthestStrength;
		}
	}
}

void UPVManualEditTool::ApplySoftRotation(const FQuat4f& TotalRotation, TArray<FVector3f>& Offsets) const
{
	for (const FSoftRotationPoint& RotationPoint : SoftRotationPoints)
	{
		if (!Offsets.IsValidIndex(RotationPoint.BudNumber))
		{
			continue;
		}

		const FQuat4f PointRotation = FQuat4f::Slerp(FQuat4f::Identity, TotalRotation, RotationPoint.Strength);
		const FVector3f RotatedPosition = PivotAtDragStart + PointRotation.RotateVector(RotationPoint.StartPosition - PivotAtDragStart);
		Offsets[RotationPoint.BudNumber] = OffsetsAtDragStart[RotationPoint.BudNumber] + (RotatedPosition - RotationPoint.StartPosition);
	}
}

void UPVManualEditTool::OnKeyPressed(const FKey& KeyID)
{
	if (KeyID == EKeys::W)
	{
		SetTransformEditMode(ETransformEditMode::Translate);
	}
	else if (KeyID == EKeys::E)
	{
		SetTransformEditMode(ETransformEditMode::Rotate);
	}
	else if (KeyID == EKeys::R)
	{
		SetTransformEditMode(ETransformEditMode::Scale);
	}
}

bool UPVManualEditTool::HasPendingTransform() const
{
	return bIsTransforming || GEditor->IsTransactionActive();
}

FInputRayHit UPVManualEditTool::ShouldRespondToMouseWheel(const FInputDeviceRay& CurrentPos)
{
	if (
		!IsToolInitialized() ||
		HasPendingTransform() ||
		GetNodeSettings<UPVManualEditSettings>()->ManualEditSettings.ManualEditMode != EManualEditMode::TRS
	)
	{
		return FInputRayHit();
	}

	return FInputRayHit(0.0f);
}

void UPVManualEditTool::OnMouseWheelScrollUp(const FInputDeviceRay& CurrentPos)
{
	StepSelectionSize(true);
}

void UPVManualEditTool::OnMouseWheelScrollDown(const FInputDeviceRay& CurrentPos)
{
	StepSelectionSize(false);
}

void UPVManualEditTool::StepSelectionSize(const bool bGrow)
{
	if (HasPendingTransform() || !IsToolInitialized())
	{
		return;
	}

	FPVManualEditParams& ManualEditParams = GetNodeSettings<UPVManualEditSettings>()->ManualEditSettings;
	FPVSkeletonSelectionParams& SelectionParams = ManualEditParams.SkeletonSelectionParams;

	if (SelectionParams.SkeletonSelectionMode == ESkeletonSelectionMode::SelectByNeighbours)
	{
		SelectionParams.NumPointsSelection = FMath::Max(SelectionParams.NumPointsSelection + (bGrow ? 1 : -1), 0);
	}
	else
	{
		// Proportional so a notch stays useful whether the plant is authored in tens or hundreds of units, floored so
		// it can still climb back out of zero
		const float Step = FMath::Max(SelectionParams.SelectionDistance * 0.1f, 1.0f);
		SelectionParams.SelectionDistance = FMath::Max(SelectionParams.SelectionDistance + (bGrow ? Step : -Step), 0.0f);
	}

	if (Selection->HasSelection())
	{
		Selection->ExtendSelection(GetEffectiveSelectionParams(), ManualEditParams.RelativeOffsets);
	}
}

void UPVManualEditTool::SetTransformEditMode(const ETransformEditMode InTransformEditMode)
{
	if (HasPendingTransform() || !IsToolInitialized())
	{
		return;
	}

	FPVManualEditParams& ManualEditParams = GetNodeSettings<UPVManualEditSettings>()->ManualEditSettings;
	if (ManualEditParams.ManualEditMode != EManualEditMode::TRS || ManualEditParams.TransformEditMode == InTransformEditMode)
	{
		return;
	}

	ManualEditParams.TransformEditMode = InTransformEditMode;
	ApplyTransformEditMode();

	if (Selection->HasSelection())
	{
		Selection->ExtendSelection(GetEffectiveSelectionParams(), ManualEditParams.RelativeOffsets);
	}
}

void UPVManualEditTool::ApplyTransformEditMode()
{
	if (!CombinedGizmo)
	{
		return;
	}

	const EToolContextTransformGizmoMode PreviousGizmoMode = CombinedGizmo->ActiveGizmoMode;

	switch (GetNodeSettings<UPVManualEditSettings>()->ManualEditSettings.TransformEditMode)
	{
	case ETransformEditMode::Translate:
		CombinedGizmo->ActiveGizmoMode = EToolContextTransformGizmoMode::Translation;
		break;

	case ETransformEditMode::Rotate:
		CombinedGizmo->ActiveGizmoMode = EToolContextTransformGizmoMode::Rotation;
		break;

	case ETransformEditMode::Scale:
		CombinedGizmo->ActiveGizmoMode = EToolContextTransformGizmoMode::Scale;
		break;
	}

	// Only when the mode really moved, otherwise every unrelated property edit costs a forced hit proxy re-render
	if (CombinedGizmo->ActiveGizmoMode != PreviousGizmoMode)
	{
		PendingHitProxyInvalidations = 2;
	}
}

FPVSkeletonSelectionParams UPVManualEditTool::GetEffectiveSelectionParams() const
{
	const FPVManualEditParams& ManualEditParams = GetNodeSettings<UPVManualEditSettings>()->ManualEditSettings;

	FPVSkeletonSelectionParams SelectionParams = ManualEditParams.SkeletonSelectionParams;
	if (ManualEditParams.TransformEditMode == ETransformEditMode::Rotate)
	{
		SelectionParams.SkeletonSelectionGrowMode = ESkeletonSelectionGrowMode::Descendants;
	}

	return SelectionParams;
}

int32 UPVManualEditTool::GetEditableBudNumber(const FSkeletonPointsSelection::FSelectedPoint& SelectedPoint) const
{
	// The root point of a non-trunk branch is shared with the parent branch's point and is edited via the parent
	const bool bIsTrunk = Attributes.BranchParents[SelectedPoint.BranchIndex] == 0;
	if (!bIsTrunk && SelectedPoint.BranchPointIndex == 0)
	{
		return INDEX_NONE;
	}

	const TArray<int32>& BranchPoints = Attributes.BranchPoints[SelectedPoint.BranchIndex];
	return Attributes.PointBudNumber[BranchPoints[SelectedPoint.BranchPointIndex]];
}

void UPVManualEditTool::RenderSelectionHighlights(FPrimitiveDrawInterface* PDI, const UPVManualEditSettings* ManualEditSettings)
{
	if (!IsToolInitialized())
	{
		return;
	}

	const TSet<FSkeletonPointsSelection::FSelectedPoint> SelectedSet(Selection->GetSelectedPoints());
	const TArray<bool>& RemovedPoints = ManualEditSettings->ManualEditSettings.RemovedPoints;

	const int32 NumBranches = Attributes.BranchPoints.Num();
	for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
	{
		const TArray<int32>& BranchPoints = Attributes.BranchPoints[BranchIndex];

		FVector PrevPos = FVector::ZeroVector;
		float PrevScale = 0.0f;
		bool bHasPrev = false;
		bool bPrevSelected = false;

		for (int32 BranchPointIndex = 0; BranchPointIndex < BranchPoints.Num(); ++BranchPointIndex)
		{
			const int32 PointIndex = BranchPoints[BranchPointIndex];
			if (
				PV::Tools::IsPointRemoved(Attributes.PointBudNumber, RemovedPoints, PointIndex) ||
				(
					BranchPointIndex == 0 &&
					BranchPoints.IsValidIndex(1) &&
					PV::Tools::IsPointRemoved(Attributes.PointBudNumber, RemovedPoints, BranchPoints[1])
				)
			)
			{
				break;
			}

			FVector CurPos;
			float CurScale = 0.0f;
			if (!GetPointWorldPositionAndScale(BranchIndex, BranchPointIndex, CurPos, CurScale))
			{
				bHasPrev = false;
				continue;
			}

			CurScale = FMath::Max(CurScale, PV::EditorCommon::PointMinScale);

			const bool bPointSelected = SelectedSet.Contains({BranchIndex, BranchPointIndex});
			if (bPointSelected)
			{
				PV::Tools::DrawPointHighlight(PDI, CurPos, CurScale, PV::EditorCommon::SelectedHighlightColor);
			}
			if (bHasPrev && (bPointSelected || bPrevSelected))
			{
				PV::Tools::DrawEdgeHighlight(PDI, PrevPos, CurPos, PrevScale, CurScale, PV::EditorCommon::SelectedHighlightColor);
			}

			PrevPos = CurPos;
			PrevScale = CurScale;
			bPrevSelected = bPointSelected;
			bHasPrev = true;
		}
	}
}

void UPVManualEditTool::RenderHoverHighlight(FPrimitiveDrawInterface* PDI)
{
	using namespace PV::EditorCommon;

	// Hover highlight pass last so the cursor cue stays on top of any selection highlight.
	switch (HoveredType)
	{
	case PV::Tools::ESkeletonHoverType::Point:
		{
			FVector Pos;
			float Scale = 0.0f;
			if (GetPointWorldPositionAndScale(HoveredBranchIndex, HoveredBranchPointIndex, Pos, Scale))
			{
				PV::Tools::DrawPointHighlight(PDI, Pos, FMath::Max(Scale, PV::EditorCommon::PointMinScale), HoverHighlightColor);
			}
		}
		break;

	case PV::Tools::ESkeletonHoverType::Edge:
		{
			FVector PosA, PosB;
			float ScaleA, ScaleB;
			if (
				GetPointWorldPositionAndScale(HoveredBranchIndex, HoveredBranchPointIndex, PosA, ScaleA) &&
				GetPointWorldPositionAndScale(HoveredBranchIndex, HoveredBranchPointIndex + 1, PosB, ScaleB)
			)
			{
				PV::Tools::DrawEdgeHighlight(
					PDI,
					PosA, PosB,
					FMath::Max(ScaleA, PV::EditorCommon::PointMinScale), FMath::Max(ScaleB, PV::EditorCommon::PointMinScale),
					HoverHighlightColor
				);
			}
		}
		break;

	case PV::Tools::ESkeletonHoverType::None:
	default:
		break;
	}
}

void UPVManualEditTool::RenderInfluenceRadius(FPrimitiveDrawInterface* PDI, const float Radius)
{
	using namespace PV::EditorCommon;

	if (!CombinedGizmo || !CombinedGizmo->IsVisible())
	{
		return;
	}
	
	const FTransform GizmoTransform = TransformProxy->GetTransform();

	FTransform Transform = FTransform(FRotator(), GizmoTransform.GetLocation());
	DrawCircle(PDI, Transform.GetLocation(), Transform.GetScaledAxis(EAxis::X), Transform.GetScaledAxis(EAxis::Y), InfluenceRadiusColor, Radius,
		InfluenceRadiusNumSides, 0, HighlightLineThickness, 0.001f, false);
	DrawCircle(PDI, Transform.GetLocation(), Transform.GetScaledAxis(EAxis::X), Transform.GetScaledAxis(EAxis::Z), InfluenceRadiusColor, Radius,
		InfluenceRadiusNumSides, 0, HighlightLineThickness, 0.001f, false);
	DrawCircle(PDI, Transform.GetLocation(), Transform.GetScaledAxis(EAxis::Y), Transform.GetScaledAxis(EAxis::Z), InfluenceRadiusColor, Radius,
		InfluenceRadiusNumSides, 0, HighlightLineThickness, 0.001f, false);

	Transform = FTransform(FRotator(0, 45, 0), GizmoTransform.GetLocation());
	DrawCircle(PDI, Transform.GetLocation(), Transform.GetScaledAxis(EAxis::X), Transform.GetScaledAxis(EAxis::Z), InfluenceRadiusColor, Radius,
		InfluenceRadiusNumSides, 0, HighlightLineThickness, 0.001f, false);
	DrawCircle(PDI, Transform.GetLocation(), Transform.GetScaledAxis(EAxis::Y), Transform.GetScaledAxis(EAxis::Z), InfluenceRadiusColor, Radius,
		InfluenceRadiusNumSides, 0, HighlightLineThickness, 0.001f, false);
}


void UPVManualEditTool::ApplySelectionAtClick(const int32 HitBranchIndex, const int32 HitBranchPointIndex)
{
	const TObjectPtr<UPVManualEditSettings> ManualEditSettings = GetNodeSettings<UPVManualEditSettings>();

	Selection->SelectPoint(HitBranchIndex, HitBranchPointIndex);

	TArray<FVector3f>& Offsets = ManualEditSettings->ManualEditSettings.RelativeOffsets;

	Selection->ExtendSelection(GetEffectiveSelectionParams(), Offsets);

	const int32 SelectedPointIndex = Attributes.BranchPoints[HitBranchIndex][HitBranchPointIndex];
	const int32 SelectedPointBudNumber = Attributes.PointBudNumber[SelectedPointIndex];
	const FVector Position = FVector(Attributes.PointPosition[SelectedPointIndex] + Offsets[SelectedPointBudNumber]);
	CombinedGizmo->SetVisibility(true);
	CombinedGizmo->ReinitializeGizmoTransform(FTransform(Position));
}

void UPVManualEditTool::ApplyBranchRemovalAtClick(int32 HitBranchIndex, int32 HitBranchPointIndex)
{
	const TObjectPtr<UPVManualEditSettings> ManualEditSettings = GetNodeSettings<UPVManualEditSettings>();

	Selection->ClearSelection();
	CombinedGizmo->SetVisibility(false);

	FScopedTransaction RemovalTransaction(NSLOCTEXT("PVManualEditTool", "RemovalTransaction", "Branch Removal"));
	NodeSettings->Modify();

	TArray<bool>& RemovedPoints = ManualEditSettings->ManualEditSettings.RemovedPoints;

	const TArray<int32>& BranchPoints = Attributes.BranchPoints[HitBranchIndex];

	int32 StartIndex =
		ManualEditSettings->ManualEditSettings.BranchRemovalParams.BranchRemovalMode == EBranchRemovalMode::TrimBranch
		? HitBranchPointIndex
		: 0;

	bool bNextPointRemoved = false;
	if (BranchPoints.IsValidIndex(StartIndex + 1))
	{
		const int32 NextPointBudNumber = Attributes.PointBudNumber[BranchPoints[StartIndex + 1]];
		bNextPointRemoved = RemovedPoints[NextPointBudNumber];
	}
	if (StartIndex > 0 && StartIndex < BranchPoints.Num() - 1 && !bNextPointRemoved)
	{
		// Remove from the next point onwards from currently selected point
		// unless it's the first or the last point, we want to remove the first or last point if selected
		StartIndex += 1;
	}
	if (StartIndex <= 1)
	{
		StartIndex = 1;
	}

	for (int32 BranchPointIndex = StartIndex; BranchPointIndex < BranchPoints.Num(); BranchPointIndex++)
	{
		const int32 PointIndex = BranchPoints[BranchPointIndex];
		const int32 PointBudNumber = Attributes.PointBudNumber[PointIndex];
		RemovedPoints[PointBudNumber] = true;
	}

	const int32 RemovedPointIndex = BranchPoints[StartIndex];
	const float PointLFR = Attributes.PointLengthFromRoot[RemovedPointIndex];
	for (int32 BranchChildNumber : PV::Tools::GetBranchImmediateChildren(Attributes, HitBranchIndex))
	{
		if (const int32 BranchIndex = Attributes.BranchNumber.Find(BranchChildNumber); BranchIndex != INDEX_NONE)
		{
			const TArray<int32>& ChildBranchPoints = Attributes.BranchPoints[BranchIndex];
			if (Attributes.PointLengthFromRoot[ChildBranchPoints[0]] >= PointLFR)
			{
				for (const int32 ChildBranchPointIndex : ChildBranchPoints)
				{
					const int32 ChildPointBudNumber = Attributes.PointBudNumber[ChildBranchPointIndex];
					RemovedPoints[ChildPointBudNumber] = true;
				}

				for (int32 SubBranchChildNumber : Attributes.BranchChildren[BranchIndex])
				{
					if (const int32 SubBranchIndex = Attributes.BranchNumber.Find(SubBranchChildNumber); SubBranchIndex != INDEX_NONE)
					{
						for (const int32 ChildSubBranchPointIndex : Attributes.BranchPoints[SubBranchIndex])
						{
							const int32 SubBranchChildPointBudNumber = Attributes.PointBudNumber[ChildSubBranchPointIndex];
							RemovedPoints[SubBranchChildPointBudNumber] = true;
						}
					}
				}
			}
		}
	}

	GetNodeSettings()->PostEditChange();
	PreviewComponent->RebuildSkeleton();
}

bool UPVManualEditTool::GetPointWorldPositionAndScale(
	const int32 BranchIndex,
	const int32 BranchPointIndex,
	FVector& OutPosition,
	float& OutScale
)
{
	if (!HasCollection())
	{
		return false;
	}
	const TObjectPtr<UPVManualEditSettings> ManualEditSettings = GetNodeSettings<UPVManualEditSettings>();
	const TArray<FVector3f>& Offsets = ManualEditSettings->ManualEditSettings.RelativeOffsets;
	const TArray<float>& RelativeScales = ManualEditSettings->ManualEditSettings.RelativeScales;
	return PV::Tools::GetPointWorldPositionAndScale(
		Attributes,
		Offsets,
		RelativeScales,
		BranchIndex,
		BranchPointIndex,
		OutPosition,
		OutScale
	);
}
