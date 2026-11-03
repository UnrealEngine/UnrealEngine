// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAnimatorScriptingSubsystem.h"
#include "MetaHumanAnimatorScriptingUtils.h"

#include "Algo/AnyOf.h"
#include "Editor.h"
#include "MetaHumanContourData.h"
#include "MetaHumanCurveDataController.h"
#include "MetaHumanIdentity.h"
#include "MetaHumanIdentityParts.h"
#include "MetaHumanIdentityPose.h"
#include "MetaHumanIdentityPromotedFrames.h"
#include "ScopedTransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"

#define LOCTEXT_NAMESPACE "MetaHumanAnimatorScriptingIdentity"

namespace UE::MetaHumanAnimatorScripting::Private
{

static TSubclassOf<UMetaHumanIdentityPart> GetPartClass(EMetaHumanAnimatorIdentityPart InPart)
{
	return InPart == EMetaHumanAnimatorIdentityPart::Body ? TSubclassOf<UMetaHumanIdentityPart>(UMetaHumanIdentityBody::StaticClass()) : TSubclassOf<UMetaHumanIdentityPart>(UMetaHumanIdentityFace::StaticClass());
}

static FString GetPoseName(EIdentityPoseType InPose)
{
	return StaticEnum<EIdentityPoseType>()->GetNameStringByValue(static_cast<int64>(InPose));
}

static UMetaHumanIdentityFace* FindFace(UMetaHumanIdentity* InIdentity)
{
	UMetaHumanIdentityFace* Face = InIdentity->FindPartOfClass<UMetaHumanIdentityFace>();
	if (!Face)
	{
		RaiseError(ErrorCode::NotFound, TEXT("Identity"), FString::Printf(TEXT("Identity '%s' has no Face part. CreateIdentityFromFootage creates Identities with one."), *InIdentity->GetName()));
	}
	return Face;
}

/** The promoted frame a marker function addresses, with markers to work on; raises and returns null otherwise. */
static UMetaHumanIdentityPromotedFrame* FindMarkerFrame(UMetaHumanIdentity* InIdentity, EIdentityPoseType InPose, int32 InFrameIndex, bool bInForWrite)
{
	if (!ValidateAssetArgument(InIdentity, TEXT("Identity"), bInForWrite))
	{
		return nullptr;
	}

	UMetaHumanIdentityFace* Face = FindFace(InIdentity);
	if (!Face)
	{
		return nullptr;
	}

	UMetaHumanIdentityPose* Pose = Face->FindPoseByType(InPose);
	if (!Pose)
	{
		RaiseError(ErrorCode::NotFound, TEXT("Pose"), FString::Printf(TEXT("The Face of Identity '%s' has no %s pose."), *InIdentity->GetName(), *GetPoseName(InPose)));
		return nullptr;
	}

	if (!Pose->PromotedFrames.IsValidIndex(InFrameIndex))
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("FrameIndex"), FString::Printf(
			TEXT("The %s pose has %d promoted frames, so there is no frame %d. Pass an index from 0 to %d."),
			*GetPoseName(InPose), Pose->PromotedFrames.Num(), InFrameIndex, Pose->PromotedFrames.Num() - 1));
		return nullptr;
	}

	UMetaHumanIdentityPromotedFrame* Frame = Pose->PromotedFrames[InFrameIndex];
	if (!Frame || !Frame->ContourData || Frame->ContourData->FrameTrackingContourData.TrackingContours.IsEmpty())
	{
		RaiseError(ErrorCode::NotFound, TEXT("FrameIndex"), FString::Printf(
			TEXT("Promoted frame %d of the %s pose has no markers. Track the frame first."), InFrameIndex, *GetPoseName(InPose)));
		return nullptr;
	}
	return Frame;
}

static FTrackingContour* FindCurve(UMetaHumanIdentityPromotedFrame* InFrame, const FString& InCurveName)
{
	FTrackingContour* Curve = InFrame->ContourData->FrameTrackingContourData.TrackingContours.Find(InCurveName);
	if (!Curve)
	{
		RaiseError(ErrorCode::NotFound, TEXT("CurveName"), FString::Printf(TEXT("The frame has no marker curve '%s'. GetMarkerCurves lists them."), *InCurveName));
	}
	return Curve;
}

/** As the Identity editor's markers outliner keeps a key point in step with the curves that start or end at it. */
static void UpdateKeyPointState(TMap<FString, FTrackingContour>& InOutCurves, const FString& InKeyPointName)
{
	FTrackingContour* KeyPoint = InKeyPointName.IsEmpty() ? nullptr : InOutCurves.Find(InKeyPointName);
	if (!KeyPoint)
	{
		return;
	}

	bool bActive = false;
	bool bVisible = false;
	for (const TPair<FString, FTrackingContour>& Curve : InOutCurves)
	{
		if (Curve.Value.StartPointName == InKeyPointName || Curve.Value.EndPointName == InKeyPointName)
		{
			bActive |= Curve.Value.State.bActive;
			bVisible |= Curve.Value.State.bVisible;
		}
	}
	KeyPoint->State.bActive = bActive;
	KeyPoint->State.bVisible = bVisible;
}

/** Lets an open Identity editor redraw the frame's markers. */
static void NotifyMarkersChanged(UMetaHumanIdentityPromotedFrame* InFrame)
{
	if (TSharedPtr<FMetaHumanCurveDataController> Controller = InFrame->GetCurveDataController())
	{
		Controller->TriggerContourUpdate().Broadcast();
	}
}

}

void UMetaHumanAnimatorScriptingSubsystem::RemovePart(UMetaHumanIdentity* Identity, EMetaHumanAnimatorIdentityPart Part)
{
	using namespace UE::MetaHumanAnimatorScripting::Private;

	if (!ValidateAssetArgument(Identity, TEXT("Identity"), true))
	{
		return;
	}

	// The editor's parts tree and preview would keep the removed part.
	if (GEditor && GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->FindEditorForAsset(Identity, false))
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("Identity"), FString::Printf(
			TEXT("Identity '%s' is open in its editor. Close the editor first."), *Identity->GetName()));
		return;
	}

	UMetaHumanIdentityPart* IdentityPart = Identity->FindPartOfClass(GetPartClass(Part));
	if (!IdentityPart)
	{
		const FString PartName = StaticEnum<EMetaHumanAnimatorIdentityPart>()->GetNameStringByValue(static_cast<int64>(Part));
		RaiseError(ErrorCode::NotFound, TEXT("Part"), FString::Printf(TEXT("Identity '%s' has no %s part."), *Identity->GetName(), *PartName));
		return;
	}

	// Work in flight on the Face uses it when it completes: the AutoRig service's reply applies its DNA to the Face, even
	// after the rig result was canceled.
	if (const UMetaHumanIdentityFace* Face = Cast<UMetaHumanIdentityFace>(IdentityPart))
	{
		const TCHAR* InFlight = Identity->IsAutoRiggingInProgress() ? TEXT("a GenerateIdentityRig request")
			: Identity->IsFrameTrackingPipelineProcessing() ? TEXT("frame tracking")
			: Face->IsAsyncPredictiveSolverTrainingActive() ? TEXT("PrepareIdentityForPerformance training")
			: Face->IsAsyncPredictiveSolverTrainingCancelling() ? TEXT("canceled PrepareIdentityForPerformance training, which is still finishing,")
			: Face->IsAsyncPredictiveSolverTrainingPending() ? TEXT("finished PrepareIdentityForPerformance training, whose results are still being applied,")
			: nullptr;
		if (InFlight)
		{
			RaiseError(ErrorCode::OperationFailed, TEXT("Part"), FString::Printf(
				TEXT("The Face of Identity '%s' cannot be removed while %s is in flight on it. Wait for it to finish, then retry."), *Identity->GetName(), InFlight));
			return;
		}
	}

	const FScopedTransaction Transaction(UMetaHumanIdentity::IdentityTransactionContext, LOCTEXT("RemoveIdentityPart", "Remove Part from MetaHuman Identity"), Identity);
	Identity->Modify();
	Identity->Parts.Remove(IdentityPart);
	Identity->MarkPackageDirty();
}

void UMetaHumanAnimatorScriptingSubsystem::ResetTemplateMesh(UMetaHumanIdentity* Identity)
{
	using namespace UE::MetaHumanAnimatorScripting::Private;

	if (!ValidateAssetArgument(Identity, TEXT("Identity"), true))
	{
		return;
	}

	UMetaHumanIdentityFace* Face = FindFace(Identity);
	if (!Face)
	{
		return;
	}

	// No transaction: undo would restore the Face's properties but not the template meshes, whose geometry the undo
	// system does not record (UDynamicMesh skips its mesh data while transacting).
	Face->Modify();
	// As the editor does: ResetTemplateMesh resets the template mesh's transform by the conformed state.
	Face->bIsConformed = false;
	Face->ResetTemplateMesh();
	Identity->MarkPackageDirty();
}

TArray<FMetaHumanIdentityMarkerCurve> UMetaHumanAnimatorScriptingSubsystem::GetMarkerCurves(UMetaHumanIdentity* Identity, EIdentityPoseType Pose, int32 FrameIndex)
{
	using namespace UE::MetaHumanAnimatorScripting::Private;

	TArray<FMetaHumanIdentityMarkerCurve> Curves;
	UMetaHumanIdentityPromotedFrame* Frame = FindMarkerFrame(Identity, Pose, FrameIndex, false);
	if (!Frame)
	{
		return Curves;
	}

	UMetaHumanContourData* ContourData = Frame->ContourData;
	for (const TPair<FString, FTrackingContour>& Contour : ContourData->FrameTrackingContourData.TrackingContours)
	{
		FMetaHumanIdentityMarkerCurve& Curve = Curves.AddDefaulted_GetRef();
		Curve.Name = Contour.Key;
		Curve.bActive = Contour.Value.State.bActive;
		Curve.bVisible = Contour.Value.State.bVisible;
		Curve.StartKeyPoint = Contour.Value.StartPointName;
		Curve.EndKeyPoint = Contour.Value.EndPointName;
		Curve.bManuallyModified = ContourData->ManuallyModifiedCurves.Contains(Contour.Key);

		const TArray<FControlVertex> ControlVertices = ContourData->GetControlVerticesForCurve(Contour.Key);
		// A key point is a single point, whether it stands alone or ends curves.
		Curve.bIsKeyPoint = Contour.Value.DensePoints.Num() == 1;
		for (const FControlVertex& Vertex : ControlVertices)
		{
			Curve.ControlPoints.Add(Vertex.PointPosition);
		}
	}

	Curves.Sort([](const FMetaHumanIdentityMarkerCurve& A, const FMetaHumanIdentityMarkerCurve& B) { return A.Name < B.Name; });
	return Curves;
}

void UMetaHumanAnimatorScriptingSubsystem::SetMarkerCurveState(UMetaHumanIdentity* Identity, EIdentityPoseType Pose, int32 FrameIndex, const FString& CurveName, bool bActive, bool bVisible)
{
	using namespace UE::MetaHumanAnimatorScripting::Private;

	UMetaHumanIdentityPromotedFrame* Frame = FindMarkerFrame(Identity, Pose, FrameIndex, true);
	FTrackingContour* Curve = Frame ? FindCurve(Frame, CurveName) : nullptr;
	if (!Curve)
	{
		return;
	}
	// As in the markers outliner, a key point that curves start or end at takes its state from them. A single-point
	// curve that no curve starts or ends at has its own state.
	const TMap<FString, FTrackingContour>& AllCurves = Frame->ContourData->FrameTrackingContourData.TrackingContours;
	const bool bIsLinkedKeyPoint = Curve->DensePoints.Num() == 1 && Algo::AnyOf(AllCurves, [&CurveName](const TPair<FString, FTrackingContour>& Other)
	{
		return Other.Value.StartPointName == CurveName || Other.Value.EndPointName == CurveName;
	});
	if (bIsLinkedKeyPoint)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("CurveName"), FString::Printf(
			TEXT("'%s' is a key point: its state follows the curves that start or end at it. Set the state of those curves instead."), *CurveName));
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetMarkerCurveState", "Edit Marker Curve State"));
	Frame->Modify();
	Frame->ContourData->Modify();

	Curve->State.bActive = bActive;
	Curve->State.bVisible = bVisible;

	const FString StartKeyPoint = Curve->StartPointName;
	const FString EndKeyPoint = Curve->EndPointName;
	TMap<FString, FTrackingContour>& Curves = Frame->ContourData->FrameTrackingContourData.TrackingContours;
	UpdateKeyPointState(Curves, StartKeyPoint);
	UpdateKeyPointState(Curves, EndKeyPoint);

	NotifyMarkersChanged(Frame);
	Identity->MarkPackageDirty();
}

void UMetaHumanAnimatorScriptingSubsystem::SetMarkerCurvePoints(UMetaHumanIdentity* Identity, EIdentityPoseType Pose, int32 FrameIndex, const FString& CurveName, const TArray<FVector2D>& Positions)
{
	using namespace UE::MetaHumanAnimatorScripting::Private;

	UMetaHumanIdentityPromotedFrame* Frame = FindMarkerFrame(Identity, Pose, FrameIndex, true);
	if (!Frame || !FindCurve(Frame, CurveName))
	{
		return;
	}

	const TArray<FControlVertex> ControlVertices = Frame->ContourData->GetControlVerticesForCurve(CurveName);
	if (Positions.Num() != ControlVertices.Num())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Positions"), FString::Printf(
			TEXT("Curve '%s' has %d control points, but %d positions were passed. Pass one position per control point GetMarkerCurves lists."),
			*CurveName, ControlVertices.Num(), Positions.Num()));
		return;
	}

	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		if (!FMath::IsFinite(Positions[Index].X) || !FMath::IsFinite(Positions[Index].Y))
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("Positions"), FString::Printf(TEXT("Position %d is not a finite number of pixels."), Index));
			return;
		}
	}

	TSharedPtr<FMetaHumanCurveDataController> Controller = Frame->GetCurveDataController();
	if (!Controller)
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("FrameIndex"), TEXT("The promoted frame's markers cannot be edited."));
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetMarkerCurvePoints", "Move Marker Curve Points"));
	Frame->Modify();
	Frame->ContourData->Modify();

	// As dragging the points in the editor does.
	TSet<int32> MovedPointIds;
	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		Controller->MoveSelectedPoint(Positions[Index], ControlVertices[Index].PointId);
		MovedPointIds.Add(ControlVertices[Index].PointId);
	}
	Controller->UpdateDensePointsAfterDragging(MovedPointIds);

	NotifyMarkersChanged(Frame);
	Identity->MarkPackageDirty();
}

#undef LOCTEXT_NAMESPACE
