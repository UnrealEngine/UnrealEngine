// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/Line/PCGDrawSplineTool.h"

#include "PCGComponent.h"
#include "EditorMode/PCGEdModeSettings.h"
#include "EditorMode/PCGEdModeStyle.h"
#include "EditorMode/Tools/Helpers/PCGEdModeSceneVisualizeHelpers.h"
#include "EditorMode/Tools/Helpers/PCGEdModeSplineHelpers.h"

#include "BaseBehaviors/SingleClickOrDragBehavior.h"
#include "Components/SplineComponent.h"
#include "Settings/LevelEditorViewportSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGDrawSplineTool)

#define LOCTEXT_NAMESPACE "UPCGDrawSplineTool"

namespace PCGDrawSplineTool
{
	using namespace PCG::EditorMode;

	// Helper classes for making undo/redo transactions
	namespace CommandChange
	{
		class FSplineCommandChange : public FToolCommandChange
		{
		public:
			FSplineCommandChange(USplineComponent* InWorkingSpline)
				: WorkingSpline(InWorkingSpline) {}

			// These pass the working spline to the overloads below
			virtual void Apply(UObject* Object) override
			{
				if (!ensure(Object && Object->IsA<UPCGDrawSplineTool>() && WorkingSpline))
				{
					return;
				}

				Apply(*WorkingSpline);
			}

			virtual void Revert(UObject* Object) override
			{
				if (!ensure(Object && Object->IsA<UPCGDrawSplineTool>() && WorkingSpline))
				{
					return;
				}

				Revert(*WorkingSpline);
			}

		protected:
			virtual void Apply(USplineComponent& Spline) = 0;
			virtual void Revert(USplineComponent& Spline) = 0;

		private:
			USplineComponent* WorkingSpline = nullptr;
		};

		// Undoes a point addition with an auto tangent
		class FSimplePointInsertionChange final : public FSplineCommandChange
		{
		public:
			FSimplePointInsertionChange(
				USplineComponent* InWorkingSpline,
				const FVector& HitLocationIn,
				const FVector& UpVectorIn)
				: FSplineCommandChange(InWorkingSpline)
				, HitLocation(HitLocationIn)
				, UpVector(UpVectorIn) {}

			virtual void Apply(USplineComponent& Spline) override
			{
				Spline.AddSplinePoint(HitLocation, ESplineCoordinateSpace::World, false);
				const int32 PointIndex = Spline.GetNumberOfSplinePoints() - 1;
				Spline.SetUpVectorAtSplinePoint(PointIndex, UpVector, ESplineCoordinateSpace::World, true);
			}

			virtual void Revert(USplineComponent& Spline) override
			{
				if (ensure(Spline.GetNumberOfSplinePoints() > 0))
				{
					Spline.RemoveSplinePoint(Spline.GetNumberOfSplinePoints() - 1, true);
				}
			}

			virtual FString ToString() const override
			{
				return TEXT("FSimplePointInsertionChange");
			}

		protected:
			FVector HitLocation;
			FVector UpVector;
		};

		// Undoes a point addition with an explicit tangent
		class FTangentPointInsertionChange final : public FSplineCommandChange
		{
		public:
			FTangentPointInsertionChange(USplineComponent* InWorkingSpline,
										 const FVector& HitLocationIn,
										 const FVector& UpVectorIn,
										 const FVector& TangentIn)
				: FSplineCommandChange(InWorkingSpline)
				, HitLocation(HitLocationIn)
				, UpVector(UpVectorIn)
				, Tangent(TangentIn) {}

			virtual void Apply(USplineComponent& Spline) override
			{
				Spline.AddSplinePoint(HitLocation, ESplineCoordinateSpace::World, false);
				const int32 PointIndex = Spline.GetNumberOfSplinePoints() - 1;
				Spline.SetUpVectorAtSplinePoint(PointIndex, UpVector, ESplineCoordinateSpace::World, false);
				Spline.SetTangentAtSplinePoint(PointIndex, Tangent, ESplineCoordinateSpace::World, true);
			}

			virtual void Revert(USplineComponent& Spline) override
			{
				if (ensure(Spline.GetNumberOfSplinePoints() > 0))
				{
					Spline.RemoveSplinePoint(Spline.GetNumberOfSplinePoints() - 1, true);
				}
			}

			virtual FString ToString() const override
			{
				return TEXT("FTangentPointInsertionChange");
			}

		protected:
			FVector HitLocation;
			FVector UpVector;
			FVector Tangent;
		};

		// Undoes a free draw stroke (multiple points at once)
		class FStrokeInsertionChange final : public FSplineCommandChange
		{
		public:
			FStrokeInsertionChange(USplineComponent* InWorkingSpline,
								   const TArray<FVector>& HitLocationsIn,
								   const TArray<FVector>& UpVectorsIn)
				: FSplineCommandChange(InWorkingSpline)
				, HitLocations(HitLocationsIn)
				, UpVectors(UpVectorsIn)
			{
				if (!ensure(HitLocations.Num() == UpVectors.Num()))
				{
					const int32 Num = FMath::Min(HitLocations.Num(), UpVectors.Num());
					HitLocations.SetNum(Num);
					UpVectors.SetNum(Num);
				}
			}

			virtual void Apply(USplineComponent& Spline) override
			{
				for (int32 i = 0; i < HitLocations.Num(); ++i)
				{
					Spline.AddSplinePoint(HitLocations[i], ESplineCoordinateSpace::World, false);
					const int32 PointIndex = Spline.GetNumberOfSplinePoints() - 1;
					Spline.SetUpVectorAtSplinePoint(PointIndex, UpVectors[i], ESplineCoordinateSpace::World, false);
				}
				Spline.UpdateSpline();
			}

			virtual void Revert(USplineComponent& Spline) override
			{
				for (int32 i = 0; i < HitLocations.Num(); ++i)
				{
					if (!ensure(Spline.GetNumberOfSplinePoints() > 0))
					{
						break;
					}
					Spline.RemoveSplinePoint(Spline.GetNumberOfSplinePoints() - 1, false);
				}
				Spline.UpdateSpline();
			}

			virtual FString ToString() const override
			{
				return TEXT("FStrokeInsertionChange");
			}

		protected:
			TArray<FVector> HitLocations;
			TArray<FVector> UpVectors;
		};
	} // namespace CommandChange

	namespace Constants
	{
		const FText ToolName = LOCTEXT("ToolName", "DrawSpline");
		const FText ToolDescription = LOCTEXT("DrawSplineDisplayMessage", "Draw a spline and distribute spline data directly to a PCG Graph Instance.");
		static const FText AddPointTransactionName = LOCTEXT("AddPointTransactionName", "Add Point");
	}
} // namespace PCGDrawSplineTool

UPCGDrawSplineToolSettings::UPCGDrawSplineToolSettings()
	: SplineName(GetDefault<UPCGEditorModeSettings>()->DefaultNewSplineComponentName)
{
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		UPCGDrawSplineToolSettings::TryLoadDefaultGraph();
	}
}

FText UPCGDrawSplineToolSettings::GetToolTag() const
{
	return PCGDrawSplineTool::Constants::ToolName;
}

bool UPCGDrawSplineToolSettings::ApplyTool(UWorld* World, const USplineComponent* ToolSplineComponent, FText& OutWarning) const
{
	using namespace PCG::EditorMode;

	check(World);
	check(ToolSplineComponent);

	if (!TargetGraph)
	{
		OutWarning = LOCTEXT("InvalidGraphInstance", "[Spline Tool] Failed: Invalid Graph Instance");
		return false;
	}

	AActor* Actor = nullptr;
	UPCGComponent* PCGComponent = nullptr;

	switch (Interaction)
	{
		case EPCGToolInteractionMode::CreateNewActor:
		{
			Actor = Actor::Spawn(World, NewActorName, FTransform::Identity);
		}
		break;
		case EPCGToolInteractionMode::AddToSelectedActor:
		{
			if (!TargetActor.IsValid())
			{
				OutWarning = LOCTEXT("InvalidActorWarning", "Invalid Actor!");
				return false;
			}

			Actor = TargetActor.Get();
			PCGComponent = PCGComponent::Find(Actor);
		}
		break;
		default:
			checkNoEntry();
	}

	// @todo_pcg: Will overwrite the current spline. Could be an option.
	USplineComponent* NewSpline = Spline::FindComponent(Actor);
	if (!NewSpline)
	{
		NewSpline = Spline::CreateComponent(Actor, SplineName, ToolSplineComponent, /*bTransactional=*/true);
		check(NewSpline);
	}
	else
	{
		Spline::CopySplinePoints(*ToolSplineComponent, *NewSpline, /*bTransactional=*/true);
	}

	if (TargetGraph)
	{
		if (!PCGComponent)
		{
			PCGComponent = PCGComponent::Create(Actor, NewPCGComponentName);
			check(PCGComponent);
		}

		PCGComponent->SetGraph(TargetGraph);

		if (bAutoGenerate)
		{
			PCGComponent->Generate();
		}
	}

	return true;
}

FSoftObjectPath UPCGDrawSplineToolSettings::GetDefaultGraph() const
{
	// @todo_pcg: Once finalized, the default graph asset for this tool is returned here. Ex:
	// return FSoftObjectPath(TEXT("/PCG/EdMode/ToolGraphs/DrawSpline/PCG_Spline.PCG_Spline"));
	return FSoftObjectPath{};
}

void UPCGDrawSplineTool::Setup()
{
	using namespace PCGDrawSplineTool;

	Super::Setup();

	// @todo_pcg: These are set up to be re-used between edits. For now, they should be wiped every time.
	check(!WorkingActor.IsValid())
	check(!WorkingComponent.IsValid())
	check(!WorkingSpline)

	UPCGDrawSplineToolSettings* Settings = CastChecked<UPCGDrawSplineToolSettings>(ToolSettings);
	CachedMinPointSpacingSquared = Settings->MinPointSpacing * Settings->MinPointSpacing;

	WorkingActor = Actor::SpawnWorking(GetContextualWorld());
	check(WorkingActor.IsValid());

	// @todo_pcg: Maybe a helper to validate the graph?
	if (!Settings->TargetGraph)
	{
		NotifyError(LOCTEXT("InvalidGraph", "Invalid or non-existent graph. Shutting down."));
		GetToolManager()->ShutdownAfterError();
		return;
	}

	WorkingComponent = PCGComponent::CreateWorking(WorkingActor.Get());
	check(WorkingComponent.IsValid());
	WorkingComponent->SetGraph(Settings->TargetGraph);

	WorkingSpline = Spline::CreateWorkingComponent(WorkingActor.Get());
	check(WorkingSpline);

	WorkingSpline->ClearSplinePoints();
	WorkingSpline->SetClosedLoop(bIsSplineSurface);
	WorkingSpline->bSplineHasBeenEdited = true;

	ClickOrDragBehavior = NewObject<USingleClickOrDragInputBehavior>();
	ClickOrDragBehavior->Initialize(this, this);
	AddInputBehavior(ClickOrDragBehavior);

	// @todo_pcg: Make adjustments to this and check when properties change.
	CachedRayParams =
	{
		.World = GetWorld()
	};

	Settings->WatchProperty(Settings->TargetActor, [this](TWeakObjectPtr<AActor> TargetActor)
	{
		if (!TargetActor.IsValid())
		{
			SetWarning(LOCTEXT("TargetActorSetToInvalid", "Target actor is invalid!"));
		}
	});

	Settings->SilentUpdateWatched();
}

void UPCGDrawSplineTool::Shutdown(const EToolShutdownType ShutdownType)
{
	using namespace PCGDrawSplineTool;

	if (ShutdownType == EToolShutdownType::Accept && WorkingSpline && WorkingSpline->GetNumberOfSplinePoints() > 0)
	{
		ApplyToolInternal();
	}

	if (WorkingComponent.IsValid())
	{
		WorkingComponent->CleanupLocalImmediate(/*bRemoveAllComponents=*/true, /*bCleanUpLocalComponents=*/true);
		WorkingComponent->bActivated = false;
		WorkingComponent->DestroyComponent();
	}

	if (WorkingSpline)
	{
		WorkingSpline->DestroyComponent();
		WorkingSpline = nullptr;
	}

	if (WorkingActor.IsValid())
	{
		WorkingActor->MarkAsGarbage();
		WorkingActor = nullptr;
	}

	Super::Shutdown(ShutdownType);
}

void UPCGDrawSplineTool::AddSplinePoint(const FVector& HitLocation, const FVector& HitNormal) const
{
	using namespace PCGDrawSplineTool;
	if (!WorkingSpline)
	{
		return;
	}

	const int32 NumSplinePoints = WorkingSpline->GetNumberOfSplinePoints();
	const FVector NewNormal = GetNewPointNormal(HitNormal);

	FVector FinalLocation = HitLocation;
	const UPCGDrawSplineToolSettings* Settings = CastChecked<UPCGDrawSplineToolSettings>(ToolSettings);
	switch (Settings->Target.OffsetMode)
	{
		case EPCGToolDrawTargetOffset::DistanceOffset:
			check(HitNormal.IsNormalized());
			FinalLocation += Settings->Target.OffsetDistance * NewNormal;
			break;
		case EPCGToolDrawTargetOffset::ExplicitOffset:
			FinalLocation += Settings->Target.OffsetVector;
			break;
		default: // fall-through
		case EPCGToolDrawTargetOffset::HitLocation:
			break;
	}

	WorkingSpline->AddSplinePoint(FinalLocation, ESplineCoordinateSpace::World, /*bUpdate=*/false);
	WorkingSpline->SetUpVectorAtSplinePoint(NumSplinePoints, NewNormal, ESplineCoordinateSpace::World, /*bUpdate=*/true);
}

FVector UPCGDrawSplineTool::GetNewPointNormal(const FVector& HitNormal) const
{
	const UPCGDrawSplineToolSettings* Settings = CastChecked<UPCGDrawSplineToolSettings>(ToolSettings);
	const int32 NumSplinePoints = WorkingSpline->GetNumberOfSplinePoints();
	switch (Settings->Target.NormalMode)
	{
		case EPCGToolDrawTargetNormal::AlignToPrevious:
		{
			if (NumSplinePoints == 1)
			{
				/*
				 * If there's only one point, GetUpVectorAtSplinePoint is unreliable because it seeks to build a quaternion
				 * from the tangent and the set-up vector, and the tangent is zero. We want to use the "stored" up
				 * vector directly.
				 */
				const FVector LocalUpVector = WorkingSpline->GetRotationAtSplinePoint(0, ESplineCoordinateSpace::Local).RotateVector(WorkingSpline->DefaultUpVector);
				return WorkingSpline->GetComponentTransform().TransformVectorNoScale(LocalUpVector);
			}
			else if (NumSplinePoints > 1)
			{
				return WorkingSpline->GetUpVectorAtSplinePoint(NumSplinePoints - 1, ESplineCoordinateSpace::World);
			}
			else // NumSplinePoints is zero or negative, which should never happen.
			{
				ensure(false);
				return HitNormal;
			}
		}
		case EPCGToolDrawTargetNormal::WorldUp:
			return FVector::UnitZ();
		case EPCGToolDrawTargetNormal::Explicit:
			return Settings->Target.Normal;
		default: // fall-through
		case EPCGToolDrawTargetNormal::HitNormal:
			return HitNormal;
	}
}

void UPCGDrawSplineTool::ApplyToolInternal() const
{
	GetToolManager()->BeginUndoTransaction(LOCTEXT("DrawSplineTransactionName", "[PCG Tool] Draw Spline"));
	const UPCGDrawSplineToolSettings* Settings = CastChecked<UPCGDrawSplineToolSettings>(ToolSettings);

	FText Warnings;
	if (!Settings->ApplyTool(GetContextualWorldChecked(), WorkingSpline.Get(), Warnings))
	{
		NotifyError(Warnings);
	}

	GetToolManager()->EndUndoTransaction();
}

FInputRayHit UPCGDrawSplineTool::IsHitByClick(const FInputDeviceRay& ClickPosition)
{
	using namespace PCG::EditorMode;
	if (TOptional<Scene::FViewHitResult> Result = ViewportRay(ClickPosition, CachedRayParams))
	{
		return Result->ToInputRayHit();
	}

	return {};
}

void UPCGDrawSplineTool::OnClicked(const FInputDeviceRay& ClickPosition)
{
	using namespace PCGDrawSplineTool;

	if (TOptional<Scene::FViewHitResult> Result = ViewportRay(ClickPosition, CachedRayParams))
	{
		const UPCGDrawSplineToolSettings* Settings = CastChecked<UPCGDrawSplineToolSettings>(ToolSettings);
		switch (Settings->DrawMode)
		{
			case EPCGDrawSplineDrawMode::ClickAutoTangent:
			case EPCGDrawSplineDrawMode::FreeDraw:
			{
				AddSplinePoint(Result->ImpactPosition, Result->ImpactNormal);

				const int32 PointIndex = WorkingSpline->GetNumberOfSplinePoints() - 1;
				GetToolManager()->EmitObjectChange(this,
												   MakeUnique<CommandChange::FSimplePointInsertionChange>(
													   WorkingSpline.Get(),
													   Result->ImpactPosition,
													   WorkingSpline->GetUpVectorAtSplinePoint(PointIndex, ESplineCoordinateSpace::World)),
												   Constants::AddPointTransactionName);
				break;
			}
			case EPCGDrawSplineDrawMode::TangentDrag:
			{
				AddSplinePoint(Result->ImpactPosition, Result->ImpactNormal);

				const int32 PointIndex = WorkingSpline->GetNumberOfSplinePoints() - 1;
				WorkingSpline->SetTangentAtSplinePoint(PointIndex,
													   FVector::Zero(),
													   ESplineCoordinateSpace::World, true);

				GetToolManager()->EmitObjectChange(
					this,
					MakeUnique<CommandChange::FTangentPointInsertionChange>(
						WorkingSpline.Get(),
						Result->ImpactPosition,
						WorkingSpline->GetUpVectorAtSplinePoint(PointIndex, ESplineCoordinateSpace::World),
						FVector::Zero()),
					Constants::AddPointTransactionName);
				break;
			}
		}
	}
}

FInputRayHit UPCGDrawSplineTool::CanBeginClickDragSequence(const FInputDeviceRay& DragPosition)
{
	using namespace PCG::EditorMode::Scene;
	if (TOptional<FViewHitResult> Result = ViewportRay(DragPosition, CachedRayParams))
	{
		return Result->ToInputRayHit();
	}

	return {};
}

void UPCGDrawSplineTool::OnClickPress(const FInputDeviceRay& ClickPosition)
{
	using namespace PCG::EditorMode::Scene;
	if (TOptional<FViewHitResult> Result = ViewportRay(ClickPosition, CachedRayParams))
	{
		AddSplinePoint(Result->ImpactPosition, Result->ImpactNormal);

		const UPCGDrawSplineToolSettings* Settings = CastChecked<UPCGDrawSplineToolSettings>(ToolSettings);
		if (Settings->DrawMode == EPCGDrawSplineDrawMode::FreeDraw)
		{
			// Cache the index for where this stroke began
			FreeDrawStrokeStartIndex = WorkingSpline->GetNumberOfSplinePoints() - 1;
		}
	}
}

void UPCGDrawSplineTool::OnClickDrag(const FInputDeviceRay& DragPosition)
{
	using namespace PCG::EditorMode::Scene;

	const int32 NumSplinePoints = WorkingSpline->GetNumberOfSplinePoints();
	if (!ensure(NumSplinePoints > 0))
	{
		return;
	}

	if (TOptional<FViewHitResult> Result = ViewportRay(DragPosition, CachedRayParams))
	{
		const int32 FinalSplinePoint = NumSplinePoints - 1;
		const UPCGDrawSplineToolSettings* Settings = CastChecked<UPCGDrawSplineToolSettings>(ToolSettings);
		switch (Settings->DrawMode)
		{
			case EPCGDrawSplineDrawMode::ClickAutoTangent:
			{
				// Drag the last placed point
				const FVector Normal = GetNewPointNormal(Result->ImpactNormal);
				WorkingSpline->SetLocationAtSplinePoint(FinalSplinePoint, Result->ImpactPosition, ESplineCoordinateSpace::World, false);
				WorkingSpline->SetUpVectorAtSplinePoint(FinalSplinePoint, Normal, ESplineCoordinateSpace::World, true);

				break;
			}
			case EPCGDrawSplineDrawMode::TangentDrag:
			{
				// Set the tangent
				const FVector LastPoint = WorkingSpline->GetLocationAtSplinePoint(FinalSplinePoint, ESplineCoordinateSpace::World);
				const FVector Tangent = (Result->ImpactPosition - LastPoint) / FMath::Min(0.5f, GetDefault<ULevelEditorViewportSettings>()->SplineTangentScale);
				WorkingSpline->SetTangentAtSplinePoint(FinalSplinePoint, Tangent, ESplineCoordinateSpace::World, true);
				bDrawTangentForPreviousPoint = true;
				break;
			}

			case EPCGDrawSplineDrawMode::FreeDraw:
			{
				/*
				 * Instead of dragging the first placed point (which gets placed in OnClickPress), drag a second "preview" one
				 * until far enough from the previous to place a new control point.
				 */
				if (!bFreeDrawPlacedPreviewPoint)
				{
					AddSplinePoint(Result->ImpactPosition, Result->ImpactNormal);
					bFreeDrawPlacedPreviewPoint = true;
				}
				else
				{
					FVector FinalLocation = Result->ImpactPosition;
					const FVector Normal = GetNewPointNormal(Result->ImpactNormal);

					switch (Settings->Target.OffsetMode)
					{
						case EPCGToolDrawTargetOffset::DistanceOffset:
							check(Result->ImpactNormal.IsNormalized());
							FinalLocation += Settings->Target.OffsetDistance * Normal;
							break;
						case EPCGToolDrawTargetOffset::ExplicitOffset:
							FinalLocation += Settings->Target.OffsetVector;
							break;
						default: // fall-through
						case EPCGToolDrawTargetOffset::HitLocation:
							break;
					}

					WorkingSpline->SetLocationAtSplinePoint(FinalSplinePoint, FinalLocation, ESplineCoordinateSpace::World, /*bUpdateSpline=*/false);
					WorkingSpline->SetUpVectorAtSplinePoint(FinalSplinePoint, Normal, ESplineCoordinateSpace::World, /*bUpdateSpline=*/true);
					const FVector PreviousPoint = WorkingSpline->GetLocationAtSplinePoint(FinalSplinePoint - 1, ESplineCoordinateSpace::World);
					if (FVector::DistSquared(FinalLocation, PreviousPoint) >= CachedMinPointSpacingSquared)
					{
						AddSplinePoint(Result->ImpactPosition, Result->ImpactNormal);
					}
				}
				break;
			}
		}
	}
}

void UPCGDrawSplineTool::OnClickRelease(const FInputDeviceRay& ReleasePosition)
{
	// Activate the final position
	OnClickDrag(ReleasePosition);
	OnTerminateDragSequence();
}

void UPCGDrawSplineTool::OnTerminateDragSequence()
{
	using namespace PCGDrawSplineTool;
	check(WorkingSpline);

	bDrawTangentForPreviousPoint = false;
	bFreeDrawPlacedPreviewPoint = false;

	const int32 NumSplinePoints = WorkingSpline->GetNumberOfSplinePoints();
	const int32 PreviousSplinePoint = NumSplinePoints - 1;

	check(PreviousSplinePoint >= 0);

	const UPCGDrawSplineToolSettings* Settings = CastChecked<UPCGDrawSplineToolSettings>(ToolSettings);
	// Emit the appropriate undo transaction
	switch (Settings->DrawMode)
	{
		case EPCGDrawSplineDrawMode::ClickAutoTangent:
		{
			GetToolManager()->EmitObjectChange(
				this,
				MakeUnique<CommandChange::FSimplePointInsertionChange>(
					WorkingSpline.Get(),
					WorkingSpline->GetLocationAtSplinePoint(PreviousSplinePoint, ESplineCoordinateSpace::World),
					WorkingSpline->GetUpVectorAtSplinePoint(PreviousSplinePoint, ESplineCoordinateSpace::World)),
				Constants::AddPointTransactionName);
			break;
		}
		case EPCGDrawSplineDrawMode::TangentDrag:
		{
			GetToolManager()->EmitObjectChange(
				this,
				MakeUnique<CommandChange::FTangentPointInsertionChange>(
					WorkingSpline.Get(),
					WorkingSpline->GetLocationAtSplinePoint(PreviousSplinePoint, ESplineCoordinateSpace::World),
					WorkingSpline->GetUpVectorAtSplinePoint(PreviousSplinePoint, ESplineCoordinateSpace::World),
					WorkingSpline->GetTangentAtSplinePoint(PreviousSplinePoint, ESplineCoordinateSpace::World)),
				Constants::AddPointTransactionName);
			break;
		}

		case EPCGDrawSplineDrawMode::FreeDraw:
		{
			TArray<FVector> HitLocations;
			TArray<FVector> UpVectors;
			for (int32 Index = FreeDrawStrokeStartIndex; Index < NumSplinePoints; ++Index)
			{
				HitLocations.Add(WorkingSpline->GetLocationAtSplinePoint(Index, ESplineCoordinateSpace::World));
				UpVectors.Add(WorkingSpline->GetUpVectorAtSplinePoint(Index, ESplineCoordinateSpace::World));
			}

			GetToolManager()->EmitObjectChange(
				this,
				MakeUnique<CommandChange::FStrokeInsertionChange>(WorkingSpline.Get(), HitLocations, UpVectors),
				Constants::AddPointTransactionName);
			break;
		}
	}
}

void UPCGDrawSplineTool::OnTick(const float DeltaTime)
{
	if (!WorkingSpline)
	{
		GetToolManager()->PostActiveToolShutdownRequest(
			this,
			EToolShutdownType::Cancel,
			/*bShowUnexpectedShutdownMessage=*/true,
			LOCTEXT("LostWorkingSpline", "The Draw Spline tool must close because the in-progress spline has been unexpectedly deleted."));
	}

	Super::OnTick(DeltaTime);
}

void UPCGDrawSplineTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	using namespace PCG::EditorMode::Scene;

	if (WorkingSpline)
	{
		const int32 LastPointIndex = WorkingSpline->GetNumberOfSplinePoints() - 1;

		if (bDrawTangentForPreviousPoint)
		{
			Visualize::SplineTangent(*WorkingSpline, *RenderAPI, LastPointIndex);
		}

		Visualize::Spline(*WorkingSpline, *RenderAPI, LastPointIndex, /*bShouldVisualizeScale=*/false, /*bShouldVisualizeTangents=*/true);
	}
}

void UPCGDrawSplineTool::OnRefresh()
{
	if (WorkingSpline)
	{
		WorkingSpline->PostEditChange();
	}

	Super::OnRefresh();
}

bool UPCGDrawSplineTool::CanAccept() const
{
	return WorkingSpline && WorkingSpline->GetNumberOfSplinePoints() > 0;
}

bool UPCGDrawSplineToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	return true;
}

UInteractiveTool* UPCGDrawSplineToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UPCGDrawSplineTool* NewTool = NewObject<UPCGDrawSplineTool>(SceneState.ToolManager);

	NewTool->SetIsSplineSurface(bIsSplineSurface);

	NewTool->SetToolInfo(
	{
		.ToolDisplayName = PCGDrawSplineTool::Constants::ToolName,
		.ToolDisplayMessage = PCGDrawSplineTool::Constants::ToolDescription,
		.ToolIcon = FPCGEditorModeStyle::Get().GetBrush("PCGEditorMode.Tools.DrawSpline")
	});

	return NewTool;
}

#undef LOCTEXT_NAMESPACE
