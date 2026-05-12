// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVSkeletonEditTool.h"

#include "EditorCategoryUtils.h"

#include "BaseBehaviors/SingleClickBehavior.h"

#include "BaseGizmos/TransformGizmoUtil.h"
#include "BaseGizmos/TransformProxy.h"

#include "Components/Viewport.h"

#include "Facades/PVBranchFacade.h"
#include "Facades/PVPointFacade.h"

#include "Nodes/PVSkeletonEditSettings.h"

IMPLEMENT_HIT_PROXY(HPVSkeletonPointProxy, HHitProxy)

FSkeletonPointsSelection::FSkeletonPointsSelection(const FManagedArrayCollection* const InCollection)
	: Collection(InCollection)
{
	check(Collection);
}

void FSkeletonPointsSelection::SelectPoint(const int32 InBranchIndex, const int32 InBranchPointIndex)
{
	PrimarySelectedPoint.BranchIndex = InBranchIndex;
	PrimarySelectedPoint.BranchPointIndex = InBranchPointIndex;
	PrimarySelectedPoint.Weight = 1.0f;
	PrimarySelectedPoint.NeighbourIndex = 0;

	SelectedPoints.Empty();
}

void FSkeletonPointsSelection::ExtendSelection(
	const ESkeletonSelectionMode SelectionMode,
	const float ExtensionLimit,
	const TArray<FVector3f>& Offsets,
	const EPointSelectionSmoothnessMethod SmoothnessMethod
)
{
	check(Collection);

	const PV::Facades::FPointFacade PointFacade(*Collection);
	const PV::Facades::FBranchFacade BranchFacade(*Collection);
	if (!PointFacade.IsValid() || !BranchFacade.IsValid())
	{
		return;
	}

	const auto GetParentPoint = [&](const int32 BranchIndex) -> TPair<int32, int32>
		{
			const int32 RootPointIndex = BranchFacade.GetRootPoint(BranchIndex);
			if (RootPointIndex != INDEX_NONE)
			{
				const float PointLFR = PointFacade.GetLengthFromRoot(RootPointIndex);
				const int32 ParentBranchIndex = BranchFacade.GetParentBranchIndex(BranchIndex);
				if (ParentBranchIndex != INDEX_NONE)
				{
					const TArray<int32>& ParentBranchPoints = BranchFacade.GetPoints(ParentBranchIndex);
					for (int32 BranchPointIndex = 0; BranchPointIndex < ParentBranchPoints.Num(); BranchPointIndex++)
					{
						if (PointFacade.GetLengthFromRoot(ParentBranchPoints[BranchPointIndex]) >= PointLFR)
						{
							return {ParentBranchIndex, BranchPointIndex};
						}
					}
				}
			}
			return {INDEX_NONE, INDEX_NONE};
		};

	const auto GetChildPoints = [&](
		const int32 BranchIndex,
		const int32 BranchPointIndex,
		const TArray<int32>& ImmediateChildBranches
	) -> TArray<TPair<int32, int32>>
		{
			const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);

			const float PointLFR = PointFacade.GetLengthFromRoot(BranchPoints[BranchPointIndex]);
			const float NextPointLFR = BranchPoints.IsValidIndex(BranchPointIndex + 1)
				? PointFacade.GetLengthFromRoot(BranchPoints[BranchPointIndex + 1])
				: UE_MAX_FLT;

			TArray<TPair<int32, int32>> ChildPoints;
			for (int32 ChildBranch : ImmediateChildBranches)
			{
				const int32 ChildBranchIndex = BranchFacade.GetBranchNumbers().Find(ChildBranch);
				if (ChildBranchIndex != INDEX_NONE)
				{
					const int32 ChildBranchRootPointIndex = BranchFacade.GetRootPoint(ChildBranchIndex);
					if (ChildBranchRootPointIndex != INDEX_NONE)
					{
						const float ChildLFR = PointFacade.GetLengthFromRoot(ChildBranchRootPointIndex);
						if (ChildLFR >= PointLFR && ChildLFR < NextPointLFR)
						{
							ChildPoints.Emplace(ChildBranchIndex, 0);
						}
					}
				}
			}

			return ChildPoints;
		};

	SelectedPoints.Empty();
	PrimarySelectedPoint.Weight = 0.0f;
	SelectedPoints.Add(PrimarySelectedPoint);

	switch (SelectionMode)
	{
	case ESkeletonSelectionMode::SelectByNeighbours:
		{
			int32 CurrentNeighbour = 0;
			const int32 MaxNeighbours = static_cast<int32>(ExtensionLimit);
			while (CurrentNeighbour <= MaxNeighbours)
			{
				for (int32 SelectedPointIndex = 0; SelectedPointIndex < SelectedPoints.Num(); SelectedPointIndex++)
				{
					const FSelectedPoint& SelectedPoint = SelectedPoints[SelectedPointIndex];
					if (SelectedPoint.NeighbourIndex != CurrentNeighbour)
					{
						continue;
					}

					if (SelectedPoint.BranchPointIndex == 0)
					{
						const auto [ParentBranchIndex, ParentBranchPointIndex] = GetParentPoint(SelectedPoint.BranchIndex);
						if (ParentBranchIndex != INDEX_NONE && ParentBranchPointIndex != INDEX_NONE)
						{
							SelectedPoints.AddUnique({ParentBranchIndex, ParentBranchPointIndex, 0.0f, CurrentNeighbour});
						}
					}
					const TArray<TPair<int32, int32>> ChildPoints = GetChildPoints(
						SelectedPoint.BranchIndex,
						SelectedPoint.BranchPointIndex,
						BranchFacade.GetImmediateChildren(SelectedPoint.BranchIndex)
					);
					for (const auto [ChildBranchIndex, ChildBranchPointIndex] : ChildPoints)
					{
						SelectedPoints.AddUnique({ChildBranchIndex, ChildBranchPointIndex, 0.0f, CurrentNeighbour});
					}

					if (CurrentNeighbour < static_cast<int32>(ExtensionLimit))
					{
						const TArray<int32>& BranchPoints = BranchFacade.GetPoints(SelectedPoint.BranchIndex);
						if (BranchPoints.IsValidIndex(SelectedPoint.BranchPointIndex - 1))
						{
							SelectedPoints.AddUnique({SelectedPoint.BranchIndex, SelectedPoint.BranchPointIndex - 1, 0.0f, CurrentNeighbour + 1});
						}
						if (BranchPoints.IsValidIndex(SelectedPoint.BranchPointIndex + 1))
						{
							SelectedPoints.AddUnique({SelectedPoint.BranchIndex, SelectedPoint.BranchPointIndex + 1, 0.0f, CurrentNeighbour + 1});
						}
					}
				}

				++CurrentNeighbour;
			}
		}
		break;

	case ESkeletonSelectionMode::SelectByTreeDistance:
		{
			int32 CurrentNeighbour = 0;
			bool bPointAdded = true;
			while (bPointAdded)
			{
				bPointAdded = false;
				for (int32 SelectedPointIndex = 0; SelectedPointIndex < SelectedPoints.Num(); SelectedPointIndex++)
				{
					const FSelectedPoint& SelectedPoint = SelectedPoints[SelectedPointIndex];
					if (SelectedPoint.NeighbourIndex != CurrentNeighbour)
					{
						continue;
					}

					if (SelectedPoint.BranchPointIndex == 0)
					{
						const auto [ParentBranchIndex, ParentBranchPointIndex] = GetParentPoint(SelectedPoint.BranchIndex);
						if (ParentBranchIndex != INDEX_NONE && ParentBranchPointIndex != INDEX_NONE)
						{
							SelectedPoints.AddUnique({ParentBranchIndex, ParentBranchPointIndex, SelectedPoint.Weight, CurrentNeighbour});
						}
					}
					const TArray<TPair<int32, int32>> ChildPoints = GetChildPoints(
						SelectedPoint.BranchIndex,
						SelectedPoint.BranchPointIndex,
						BranchFacade.GetImmediateChildren(SelectedPoint.BranchIndex)
					);
					for (const auto [ChildBranchIndex, ChildBranchPointIndex] : ChildPoints)
					{
						SelectedPoints.AddUnique({ChildBranchIndex, ChildBranchPointIndex, SelectedPoint.Weight, CurrentNeighbour});
					}

					const TArray<int32>& BranchPoints = BranchFacade.GetPoints(SelectedPoint.BranchIndex);
					const int32 SelectedIndex = BranchPoints[SelectedPoint.BranchPointIndex];
					const int32 SelectedBudNumber = PointFacade.GetBudNumber(SelectedIndex);
					const FVector3f SelectedPointPosition = PointFacade.GetPosition(SelectedIndex) + Offsets[SelectedBudNumber];

					if (BranchPoints.IsValidIndex(SelectedPoint.BranchPointIndex - 1))
					{
						const int32 PointIndex = BranchPoints[SelectedPoint.BranchPointIndex - 1];
						const int32 PointBudNumber = PointFacade.GetBudNumber(PointIndex);
						const FVector3f PointPosition = PointFacade.GetPosition(PointIndex) + Offsets[PointBudNumber];
						const float PointDistance = SelectedPoint.Weight + FVector3f::Distance(SelectedPointPosition, PointPosition);
						if (PointDistance < ExtensionLimit)
						{
							SelectedPoints.AddUnique({
								SelectedPoint.BranchIndex, SelectedPoint.BranchPointIndex - 1, PointDistance, CurrentNeighbour + 1
							});
							bPointAdded = true;
						}
					}
					if (BranchPoints.IsValidIndex(SelectedPoint.BranchPointIndex + 1))
					{
						const int32 PointIndex = BranchPoints[SelectedPoint.BranchPointIndex + 1];
						const int32 PointBudNumber = PointFacade.GetBudNumber(PointIndex);
						const FVector3f PointPosition = PointFacade.GetPosition(PointIndex) + Offsets[PointBudNumber];
						const float PointDistance = SelectedPoint.Weight + FVector3f::Distance(SelectedPointPosition, PointPosition);
						if (PointDistance < ExtensionLimit)
						{
							SelectedPoints.AddUnique({
								SelectedPoint.BranchIndex, SelectedPoint.BranchPointIndex + 1, PointDistance, CurrentNeighbour + 1
							});
							bPointAdded = true;
						}
					}
				}

				++CurrentNeighbour;
			}
		}
		break;

	case ESkeletonSelectionMode::SelectByEuclideanDistance:
		{
			// Get the primary selected point's position
			const TArray<int32>& PrimaryBranchPoints = BranchFacade.GetPoints(PrimarySelectedPoint.BranchIndex);
			const int32 PrimaryPointIndex = PrimaryBranchPoints[PrimarySelectedPoint.BranchPointIndex];
			const int32 PrimaryBudNumber = PointFacade.GetBudNumber(PrimaryPointIndex);
			const FVector3f PrimaryPointPosition = PointFacade.GetPosition(PrimaryPointIndex) + Offsets[PrimaryBudNumber];

			// Loop through all branches and their points
			for (int32 BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); BranchIndex++)
			{
				const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
				for (int32 BranchPointIndex = 0; BranchPointIndex < BranchPoints.Num(); BranchPointIndex++)
				{
					// Skip the primary selected point as it's already added
					if (BranchIndex == PrimarySelectedPoint.BranchIndex && BranchPointIndex == PrimarySelectedPoint.BranchPointIndex)
					{
						continue;
					}

					const int32 PointIndex = BranchPoints[BranchPointIndex];
					const int32 PointBudNumber = PointFacade.GetBudNumber(PointIndex);
					const FVector3f PointPosition = PointFacade.GetPosition(PointIndex) + Offsets[PointBudNumber];

					// Calculate Euclidean distance from primary selected point
					const float PointDistance = FVector3f::Distance(PrimaryPointPosition, PointPosition);

					if (PointDistance <= ExtensionLimit)
					{
						SelectedPoints.Add({BranchIndex, BranchPointIndex, PointDistance, 0});
					}
				}
			}
		}
		break;

	default:
		break;
	}

	ApplySelectionWeights(SelectionMode, ExtensionLimit, SmoothnessMethod);
}

void FSkeletonPointsSelection::ApplySelectionWeights(
	const ESkeletonSelectionMode SelectionMode,
	const float ExtensionLimit,
	const EPointSelectionSmoothnessMethod SmoothnessMethod
)
{
	switch (SelectionMode)
	{
	case ESkeletonSelectionMode::SelectByNeighbours:
		{
			const float MaxNeighbours = static_cast<int32>(ExtensionLimit) + 1;
			for (FSelectedPoint& SelectedPoint : SelectedPoints)
			{
				SelectedPoint.Weight = GetWeightBySelectedSmoothness(
					(MaxNeighbours - SelectedPoint.NeighbourIndex) / MaxNeighbours,
					SmoothnessMethod
				);
			}
		}
		break;

	case ESkeletonSelectionMode::SelectByTreeDistance:
	case ESkeletonSelectionMode::SelectByEuclideanDistance:
		{
			for (FSelectedPoint& SelectedPoint : SelectedPoints)
			{
				SelectedPoint.Weight = GetWeightBySelectedSmoothness(
					1.0f - (ExtensionLimit != 0.0f ? SelectedPoint.Weight / ExtensionLimit : 0.0f),
					SmoothnessMethod
				);
			}
		}
		break;

	default:
		break;
	}
}

void FSkeletonPointsSelection::ClearSelection()
{
	SelectedPoints.Empty();
	PrimarySelectedPoint = FSelectedPoint();
}

bool FSkeletonPointsSelection::HasSelection()
{
	return PrimarySelectedPoint.BranchIndex != INDEX_NONE && PrimarySelectedPoint.BranchPointIndex != INDEX_NONE;
}

float FSkeletonPointsSelection::GetWeightBySelectedSmoothness(const float Weight, const EPointSelectionSmoothnessMethod SmoothnessMethod)
{
	switch (SmoothnessMethod)
	{
	case EPointSelectionSmoothnessMethod::Linear:
		return Weight;

	case EPointSelectionSmoothnessMethod::Smooth:
		return Weight * Weight * (3.0f - 2.0f * Weight);

	case EPointSelectionSmoothnessMethod::Sphere:
		return FMath::Sqrt(1 - FMath::Square(Weight - 1));

	case EPointSelectionSmoothnessMethod::Root:
		return FMath::Sqrt(Weight);

	case EPointSelectionSmoothnessMethod::Sharp:
		return FMath::Square(Weight);

	case EPointSelectionSmoothnessMethod::Sine:
		return FMath::Sin(Weight * UE_HALF_PI);

	case EPointSelectionSmoothnessMethod::Constant:
		return 1.0f;

	default:
		return Weight;
	}
};


UPVSkeletonEditTool::UPVSkeletonEditTool()
{
	SetFlags(RF_Transactional);
}

void UPVSkeletonEditTool::Setup()
{
	Super::Setup();
	
	if (!HasCollection())
	{
		GetToolManager()->PostActiveToolShutdownRequest(this, EToolShutdownType::Cancel);
		return;
	}

	Selection = MakeUnique<FSkeletonPointsSelection>(&GetCollection());

	const PV::Facades::FPointFacade PointFacade(GetCollection());

	const TObjectPtr<UPVSkeletonEditSettings> SkeletonEditSettings = GetNodeSettings<UPVSkeletonEditSettings>();
	TArray<FVector3f>& Offsets = SkeletonEditSettings->SkeletonEditSettings.RelativeOffsets;

	const int32* MaxBudNumber = PointFacade.IsValid() 
		? Algo::MaxElement(PointFacade.GetBudNumbersAttribute()) 
		: nullptr;
	if (MaxBudNumber)
	{
		if (Offsets.Num() < (*MaxBudNumber + 1))
		{
			Offsets.SetNumZeroed(*MaxBudNumber + 1);
		}

		TArray<bool>& RemovedPoints = SkeletonEditSettings->SkeletonEditSettings.RemovedPoints;
		if (RemovedPoints.Num() < (*MaxBudNumber + 1))
		{
			RemovedPoints.SetNumZeroed(*MaxBudNumber + 1);
		}
	}

	USingleClickInputBehavior* Behavior = NewObject<USingleClickInputBehavior>(this);
	Behavior->Initialize(this);
	AddInputBehavior(Behavior);

	TransformProxy = NewObject<UTransformProxy>(this);

	CombinedGizmo = UE::TransformGizmoUtil::CreateCustomTransformGizmo(GetToolManager(), ETransformGizmoSubElements::StandardTranslateRotate, this);
	CombinedGizmo->SetActiveTarget(TransformProxy, GetToolManager());
	CombinedGizmo->SetVisibility(false);
	CombinedGizmo->ActiveGizmoMode = EToolContextTransformGizmoMode::Combined;
	CombinedGizmo->bUseContextGizmoMode = false;
	CombinedGizmo->bUseContextCoordinateSystem = false;

	TransformProxy->OnBeginTransformEdit.AddUObject(this, &UPVSkeletonEditTool::OnGizmoTransformBegin);
	TransformProxy->OnTransformChanged.AddUObject(this, &UPVSkeletonEditTool::OnGizmoTransformChanged);
	TransformProxy->OnEndTransformEdit.AddUObject(this, &UPVSkeletonEditTool::OnGizmoTransformEnd);
}

void UPVSkeletonEditTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (CombinedGizmo)
	{
		CombinedGizmo->ClearActiveTarget();
		CombinedGizmo->Shutdown();
		CombinedGizmo = nullptr;
	}

	TransformProxy = nullptr;

	Super::Shutdown(ShutdownType);
}

void UPVSkeletonEditTool::OnNodeSettingsUpdated()
{
	if (Selection->HasSelection())
	{
		const TObjectPtr<UPVSkeletonEditSettings> SkeletonEditSettings = GetNodeSettings<UPVSkeletonEditSettings>();
		const FPVSkeletonSelectionParams& SelectionParams = SkeletonEditSettings->SkeletonEditSettings.SkeletonSelectionParams;

		Selection->ExtendSelection(
			SelectionParams.SkeletonSelectionMode,
			SelectionParams.SkeletonSelectionMode == ESkeletonSelectionMode::SelectByNeighbours
			? static_cast<float>(SelectionParams.NumPointsSelection)
			: SelectionParams.SelectionDistance,
			SkeletonEditSettings->SkeletonEditSettings.RelativeOffsets,
			SelectionParams.SelectionFalloff
		);

		const PV::Facades::FPointFacade PointFacade(GetCollection());
		const PV::Facades::FBranchFacade BranchFacade(GetCollection());

		TArray<FVector3f>& Offsets = SkeletonEditSettings->SkeletonEditSettings.RelativeOffsets;

		const int32 SelectedPointIndex = BranchFacade.GetPoints(Selection->GetSelectedBranchIndex())[Selection->GetSelectedBranchPointIndex()];

		const int32 SelectedPointBudBumber = PointFacade.GetBudNumber(SelectedPointIndex);
		const FVector Position = static_cast<FVector>(PointFacade.GetPosition(SelectedPointIndex) + Offsets[SelectedPointBudBumber]);
		CombinedGizmo->SetVisibility(true);
		CombinedGizmo->ReinitializeGizmoTransform(FTransform(Position));
	}
	else
	{
		CombinedGizmo->SetVisibility(false);
	}
}

FInputRayHit UPVSkeletonEditTool::IsHitByClick(const FInputDeviceRay& ClickPos)
{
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

void UPVSkeletonEditTool::OnClicked(const FInputDeviceRay& ClickPos)
{
	FViewport* FocusedViewport = GetToolManager()->GetContextQueriesAPI()->GetFocusedViewport();
	if (!FocusedViewport)
	{
		return;
	}
	const HHitProxy* HitProxy = FocusedViewport->GetHitProxy(ClickPos.ScreenPosition.X, ClickPos.ScreenPosition.Y);
	if (!HitProxy)
	{
		return;
	}

	if (HitProxy->IsA(HPVSkeletonPointProxy::StaticGetType()))
	{
		const PV::Facades::FPointFacade PointFacade(GetCollection());
		const PV::Facades::FBranchFacade BranchFacade(GetCollection());

		const HPVSkeletonPointProxy* SkeletonPointProxy = static_cast<const HPVSkeletonPointProxy*>(HitProxy);

		const TObjectPtr<UPVSkeletonEditSettings> SkeletonEditSettings = GetNodeSettings<UPVSkeletonEditSettings>();

		if (SkeletonEditSettings->SkeletonEditSettings.SkeletonEditMode == ESkeletonEditMode::TRS)
		{
			const FPVSkeletonSelectionParams& SelectionParams = SkeletonEditSettings->SkeletonEditSettings.SkeletonSelectionParams;

			Selection->SelectPoint(SkeletonPointProxy->BranchIndex, SkeletonPointProxy->BranchPointIndex);

			Selection->ExtendSelection(
				SelectionParams.SkeletonSelectionMode,
				SelectionParams.SkeletonSelectionMode == ESkeletonSelectionMode::SelectByNeighbours
				? static_cast<float>(SelectionParams.NumPointsSelection)
				: SelectionParams.SelectionDistance,
				SkeletonEditSettings->SkeletonEditSettings.RelativeOffsets,
				SelectionParams.SelectionFalloff
			);

			TArray<FVector3f>& Offsets = SkeletonEditSettings->SkeletonEditSettings.RelativeOffsets;

			const int32 SelectedPointIndex = BranchFacade.GetPoints(SkeletonPointProxy->BranchIndex)[SkeletonPointProxy->BranchPointIndex];
			const int32 SelectedPointBudNumber = PointFacade.GetBudNumber(SelectedPointIndex);
			const FVector Position = static_cast<FVector>(PointFacade.GetPosition(SelectedPointIndex) + Offsets[SelectedPointBudNumber]);
			PreviousRotation = FQuat4f::Identity;
			CombinedGizmo->SetVisibility(true);
			CombinedGizmo->ReinitializeGizmoTransform(FTransform(Position));
		}
		else if (SkeletonEditSettings->SkeletonEditSettings.SkeletonEditMode == ESkeletonEditMode::BranchRemoval)
		{
			PreviousRotation = FQuat4f::Identity;
			Selection->ClearSelection();
			CombinedGizmo->SetVisibility(false);

			TArray<bool>& RemovedPoints = SkeletonEditSettings->SkeletonEditSettings.RemovedPoints;

			const TArray<int32>& BranchPoints = BranchFacade.GetPoints(SkeletonPointProxy->BranchIndex);

			int32 StartIndex =
				SkeletonEditSettings->SkeletonEditSettings.BranchRemovalParams.BranchRemovalMode == EBranchRemovalMode::TrimBranch
				? SkeletonPointProxy->BranchPointIndex
				: 0;

			bool bNextPointRemoved = false;
			if (BranchPoints.IsValidIndex(StartIndex + 1))
			{
				const int32 NextPointBudNumber = PointFacade.GetBudNumber(BranchPoints[StartIndex + 1]);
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
				const int32 PointBudNumber = PointFacade.GetBudNumber(PointIndex);
				RemovedPoints[PointBudNumber] = true;
			}

			const int32 RemovedPointIndex = BranchPoints[StartIndex];
			const float PointLFR = PointFacade.GetLengthFromRoot(RemovedPointIndex);
			const TManagedArray<int32>& BranchNumbers = BranchFacade.GetBranchNumbers();
			for (int32 BranchChildNumber : BranchFacade.GetImmediateChildren(SkeletonPointProxy->BranchIndex))
			{
				if (const int32 BranchIndex = BranchNumbers.Find(BranchChildNumber); BranchIndex != INDEX_NONE)
				{
					const TArray<int32>& ChildBranchPoints = BranchFacade.GetPoints(BranchIndex);
					if (PointFacade.GetLengthFromRoot(ChildBranchPoints[0]) >= PointLFR)
					{
						for (const int32 ChildBranchPointIndex : ChildBranchPoints)
						{
							const int32 ChildPointBudNumber = PointFacade.GetBudNumber(ChildBranchPointIndex);
							RemovedPoints[ChildPointBudNumber] = true;
						}

						for (int32 SubBranchChildNumber : BranchFacade.GetChildren(BranchIndex))
						{
							if (const int32 SubBranchIndex = BranchNumbers.Find(SubBranchChildNumber); SubBranchIndex != INDEX_NONE)
							{
								for (const int32 ChildSubBranchPointIndex : BranchFacade.GetPoints(SubBranchIndex))
								{
									const int32 SubBranchChildPointBudNumber = PointFacade.GetBudNumber(ChildSubBranchPointIndex);
									RemovedPoints[SubBranchChildPointBudNumber] = true;
								}
							}
						}
					}
				}
			}

			GetNodeSettings()->PostEditChange();
		}
	}
	else
	{
		PreviousRotation = FQuat4f::Identity;
		Selection->ClearSelection();
		CombinedGizmo->SetVisibility(false);
	}
}

void UPVSkeletonEditTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	const PV::Facades::FPointFacade PointFacade(GetCollection());
	const PV::Facades::FBranchFacade BranchFacade(GetCollection());
	if (!PointFacade.IsValid() || !BranchFacade.IsValid())
	{
		return;
	}

	FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();
	const TManagedArray<FVector3f>& Positions = PointFacade.GetPositions();

	const TObjectPtr<UPVSkeletonEditSettings> SkeletonEditSettings = GetNodeSettings<UPVSkeletonEditSettings>();
	TArray<FVector3f>& Offsets = SkeletonEditSettings->SkeletonEditSettings.RelativeOffsets;
	TArray<bool>& RemovedPoints = SkeletonEditSettings->SkeletonEditSettings.RemovedPoints;

	int32 PreviousSelectedPointIndex = INDEX_NONE;
	for (int32 BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); BranchIndex++)
	{
		const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
		for (int32 BranchPointIndex = 0; BranchPointIndex < BranchPoints.Num(); BranchPointIndex++)
		{
			const int32 PointIndex = BranchPoints[BranchPointIndex];
			const int32 PointBudNumber = PointFacade.GetBudNumber(PointIndex);
			if (RemovedPoints[PointBudNumber])
			{
				break;
			}
			if (BranchPointIndex == 0 && BranchPoints.IsValidIndex(1))
			{
				if (RemovedPoints[PointFacade.GetBudNumber(BranchPoints[1])])
				{
					break;
				}
			}
			const int32 BudNumber = PointFacade.GetBudNumber(PointIndex);
			const FVector CurrentPosition = static_cast<FVector>(Positions[PointIndex] + Offsets[BudNumber]);
			FLinearColor DrawColor = FLinearColor::White;

			const int32 SelectedPointIndex = Selection->SelectedPoints.Find({BranchIndex, BranchPointIndex});
			if (SelectedPointIndex != INDEX_NONE)
			{
				DrawColor = PV::Utilities::GetRandomHueColor(1.0f - Selection->SelectedPoints[SelectedPointIndex].Weight);
			}

			PDI->SetHitProxy(new HPVSkeletonPointProxy(BranchIndex, BranchPointIndex));
			PDI->DrawPoint(CurrentPosition, DrawColor, 5.0f, SDPG_Foreground);
			PDI->SetHitProxy(nullptr);

			if (BranchPointIndex != 0)
			{
				const int32 PreviousPointIndex = BranchPoints[BranchPointIndex - 1];
				const int32 PreviousBudNumber = PointFacade.GetBudNumber(PreviousPointIndex);
				const FVector PreviousPosition = static_cast<FVector>(Positions[PreviousPointIndex] + Offsets[PreviousBudNumber]);

				if (PreviousSelectedPointIndex != INDEX_NONE && SelectedPointIndex != INDEX_NONE)
				{
					if (Selection->SelectedPoints[SelectedPointIndex].Weight < Selection->SelectedPoints[PreviousSelectedPointIndex].Weight)
					{
						DrawColor = PV::Utilities::GetRandomHueColor(1.0f - Selection->SelectedPoints[PreviousSelectedPointIndex].Weight);
					}
				}
				else if (PreviousSelectedPointIndex == INDEX_NONE)
				{
					DrawColor = FLinearColor::White;
				}

				DrawDashedLine(
					PDI,
					PreviousPosition,
					CurrentPosition,
					DrawColor,
					1.0f,
					SDPG_Foreground,
					0.0f
				);
			}

			PreviousSelectedPointIndex = SelectedPointIndex;
		}
	}
	
	if (SkeletonEditSettings->SkeletonEditSettings.SkeletonSelectionParams.SkeletonSelectionMode == ESkeletonSelectionMode::SelectByEuclideanDistance)
	{
		const int32 Radius = SkeletonEditSettings->SkeletonEditSettings.SkeletonSelectionParams.SelectionDistance;
		if (Selection->HasSelection())
		{
			// Get the primary selected point position
			const int32 SelectedBranchIndex = Selection->GetSelectedBranchIndex();
			const int32 SelectedBranchPointIndex = Selection->GetSelectedBranchPointIndex();

			if (SelectedBranchIndex != INDEX_NONE && SelectedBranchPointIndex != INDEX_NONE)
			{
				const TArray<int32>& BranchPoints = BranchFacade.GetPoints(SelectedBranchIndex);
				if (BranchPoints.IsValidIndex(SelectedBranchPointIndex))
				{
					const int32 PointIndex = BranchPoints[SelectedBranchPointIndex];
					const int32 BudNumber = PointFacade.GetBudNumber(PointIndex);
					const FVector SelectedPosition = static_cast<FVector>(Positions[PointIndex] + Offsets[BudNumber]);

					constexpr int32 NumSides = 32;
					constexpr float Thickness = 0.0f;
					const FLinearColor DrawColor = FLinearColor::Yellow;

					FTransform Transform = FTransform(FRotator(), SelectedPosition);
					DrawCircle(PDI, Transform.GetLocation(), Transform.GetScaledAxis(EAxis::X), Transform.GetScaledAxis(EAxis::Y), DrawColor, Radius, NumSides, 0, Thickness, 0.001f, false);
					DrawCircle(PDI, Transform.GetLocation(), Transform.GetScaledAxis(EAxis::X), Transform.GetScaledAxis(EAxis::Z), DrawColor, Radius, NumSides, 0, Thickness, 0.001f, false);
					DrawCircle(PDI, Transform.GetLocation(), Transform.GetScaledAxis(EAxis::Y), Transform.GetScaledAxis(EAxis::Z), DrawColor, Radius, NumSides, 0, Thickness, 0.001f, false);
					Transform = FTransform(FRotator(0, 45, 0), SelectedPosition);
					DrawCircle(PDI, Transform.GetLocation(), Transform.GetScaledAxis(EAxis::X), Transform.GetScaledAxis(EAxis::Z), DrawColor, Radius, NumSides, 0, Thickness, 0.001f, false);
					DrawCircle(PDI, Transform.GetLocation(), Transform.GetScaledAxis(EAxis::Y), Transform.GetScaledAxis(EAxis::Z), DrawColor, Radius, NumSides, 0, Thickness, 0.001f, false);
				}
			}
		}
	}
}

void UPVSkeletonEditTool::OnGizmoTransformBegin(UTransformProxy* InTransformProxy)
{
	GetToolManager()->BeginUndoTransaction(NSLOCTEXT("PVSkeletonEditTool", "MoveTransform", "Move Transform"));
}

void UPVSkeletonEditTool::OnGizmoTransformChanged(UTransformProxy* InTransformProxy, FTransform InTransform)
{
	if (Selection->HasSelection())
	{
		const PV::Facades::FPointFacade PointFacade(GetCollection());
		const PV::Facades::FBranchFacade BranchFacade(GetCollection());

		const TObjectPtr<UPVSkeletonEditSettings> SkeletonEditSettings = GetNodeSettings<UPVSkeletonEditSettings>();
		TArray<FVector3f>& Offsets = SkeletonEditSettings->SkeletonEditSettings.RelativeOffsets;

		const int32 PrimarySelectedBranch = Selection->GetSelectedBranchIndex();
		const int32 PrimarySelectedBranchPointIndex = Selection->GetSelectedBranchPointIndex();

		const TArray<int32>& PrimaryBranchPoints = BranchFacade.GetPoints(PrimarySelectedBranch);
		const int32 PrimarySelectedPointIndex = PrimaryBranchPoints[PrimarySelectedBranchPointIndex];
		const int32 PrimaryPointBudNumber = PointFacade.GetBudNumber(PrimarySelectedPointIndex);

		const FVector3f OriginalPosition = PointFacade.GetPosition(PrimarySelectedPointIndex) + Offsets[PrimaryPointBudNumber];
		const FVector3f NewPosition = static_cast<FVector3f>(InTransform.GetLocation());
		const FVector3f Offset = NewPosition - OriginalPosition;

		if (!Offset.IsZero())
		{
			for (const FSkeletonPointsSelection::FSelectedPoint& SelectedPoint : Selection->SelectedPoints)
			{
				// Skip the root point of a branch (index 0) as it's shared with the parent branch's point
				// and will be transformed via the parent branch
				if (!BranchFacade.IsTrunk(SelectedPoint.BranchIndex) && SelectedPoint.BranchPointIndex == 0)
				{
					continue;
				}

				const TArray<int32>& BranchPoints = BranchFacade.GetPoints(SelectedPoint.BranchIndex);
				const int32 SelectedPointIndex = BranchPoints[SelectedPoint.BranchPointIndex];
				const int32 SelectedPointBudNumber = PointFacade.GetBudNumber(SelectedPointIndex);
				Offsets[SelectedPointBudNumber] += Offset * SelectedPoint.Weight;
			}
		}

		const FQuat4f CurrentRotation = static_cast<FQuat4f>(InTransform.GetRotation());
		const FQuat4f DeltaRotation = CurrentRotation * PreviousRotation.Inverse();
		if (!DeltaRotation.IsIdentity())
		{
			for (int32 BranchPointIndex = PrimarySelectedBranchPointIndex + 1; BranchPointIndex < PrimaryBranchPoints.Num(); BranchPointIndex++)
			{
				const int32 PointIndex = PrimaryBranchPoints[BranchPointIndex];
				const int32 PointBudNumber = PointFacade.GetBudNumber(PointIndex);
				const FVector3f PointPosition = PointFacade.GetPosition(PointIndex) + Offsets[PointBudNumber];
				const FVector3f UpdatedPosition = OriginalPosition + DeltaRotation.RotateVector(PointPosition - OriginalPosition);
				const FVector3f PointOffset = UpdatedPosition - PointPosition;
				Offsets[PointBudNumber] += PointOffset;
			}

			const float PointLFR = PointFacade.GetLengthFromRoot(PrimarySelectedPointIndex);

			const TManagedArray<int32>& BranchNumbers = BranchFacade.GetBranchNumbers();
			for (int32 BranchChildNumber : BranchFacade.GetImmediateChildren(PrimarySelectedBranch))
			{
				if (const int32 BranchIndex = BranchNumbers.Find(BranchChildNumber); BranchIndex != INDEX_NONE)
				{
					const TArray<int32>& ChildBranchPoints = BranchFacade.GetPoints(BranchIndex);
					if (PointFacade.GetLengthFromRoot(ChildBranchPoints[0]) > PointLFR)
					{
						// Start from index 1 to skip the root point (index 0) of the child branch,
						// as it's shared with the parent branch's point
						for (int32 ChildBranchPointIndexInArray = 1; ChildBranchPointIndexInArray < ChildBranchPoints.Num();
						     ChildBranchPointIndexInArray++)
						{
							const int32 ChildBranchPointIndex = ChildBranchPoints[ChildBranchPointIndexInArray];
							const int32 ChildPointBudNumber = PointFacade.GetBudNumber(ChildBranchPointIndex);
							const FVector3f PointPosition = PointFacade.GetPosition(ChildBranchPointIndex) + Offsets[ChildPointBudNumber];
							const FVector3f UpdatedPosition = OriginalPosition + DeltaRotation.RotateVector(PointPosition - OriginalPosition);
							const FVector3f PointOffset = UpdatedPosition - PointPosition;
							Offsets[ChildPointBudNumber] += PointOffset;
						}

						for (int32 SubBranchChildNumber : BranchFacade.GetChildren(BranchIndex))
						{
							if (const int32 SubBranchIndex = BranchNumbers.Find(SubBranchChildNumber); SubBranchIndex != INDEX_NONE)
							{
								const TArray<int32>& SubBranchPoints = BranchFacade.GetPoints(SubBranchIndex);
								// Start from index 1 to skip the root point (index 0) of the sub-branch,
								// as it's shared with the parent branch's point
								for (int32 SubBranchPointIndexInArray = 1; SubBranchPointIndexInArray < SubBranchPoints.Num();
								     SubBranchPointIndexInArray++)
								{
									const int32 ChildSubBranchPointIndex = SubBranchPoints[SubBranchPointIndexInArray];
									const int32 SubPointBudNumber = PointFacade.GetBudNumber(ChildSubBranchPointIndex);
									const FVector3f PointPosition = PointFacade.GetPosition(ChildSubBranchPointIndex) + Offsets[SubPointBudNumber];
									const FVector3f UpdatedPosition = OriginalPosition + DeltaRotation.RotateVector(PointPosition - OriginalPosition);
									const FVector3f PointOffset = UpdatedPosition - PointPosition;
									Offsets[SubPointBudNumber] += PointOffset;
								}
							}
						}
					}
				}
			}
		}

		PreviousRotation = CurrentRotation;
	}
}

void UPVSkeletonEditTool::OnGizmoTransformEnd(UTransformProxy* InTransformProxy)
{
	GetNodeSettings()->PostEditChange();
	GetToolManager()->EndUndoTransaction();
}
