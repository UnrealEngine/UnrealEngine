// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "MHTechLandmarkTrackingState.h"

#include "MHTechContourConfig.h"
#include "MHTechLandmarkTracker.h"
#include "MHTechTrackingObservationUtils.h"
#include "MetaHumanLandmarkTrackingEditTool.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanCustomMeshTrackerReadinessTest, "MetaHuman.CustomMeshTool.TrackerReadiness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanCustomMeshTrackerReadinessTest::RunTest(const FString&)
{
	class FModelInstance : public UE::NNE::IModelInstanceRunSync
	{
	public:
		AUTORTFM_ENABLE virtual ~FModelInstance() override = default;

		AUTORTFM_ENABLE virtual TConstArrayView<UE::NNE::FTensorDesc> GetInputTensorDescs() const override
		{
			return {};
		}

		AUTORTFM_ENABLE virtual TConstArrayView<UE::NNE::FTensorDesc> GetOutputTensorDescs() const override
		{
			return {};
		}

		AUTORTFM_ENABLE virtual TConstArrayView<UE::NNE::FTensorShape> GetInputTensorShapes() const override
		{
			return {};
		}

		AUTORTFM_ENABLE virtual TConstArrayView<UE::NNE::FTensorShape> GetOutputTensorShapes() const override
		{
			return {};
		}

		AUTORTFM_ENABLE virtual ESetInputTensorShapesStatus SetInputTensorShapes(TConstArrayView<UE::NNE::FTensorShape>) override
		{
			return ESetInputTensorShapesStatus::Ok;
		}

		AUTORTFM_ENABLE virtual ERunSyncStatus RunSync(TConstArrayView<UE::NNE::FTensorBindingCPU>, TConstArrayView<UE::NNE::FTensorBindingCPU>) override
		{
			return ERunSyncStatus::Ok;
		}
	};

	TStrongObjectPtr<UMHTechLandmarkTracker> Tracker(NewObject<UMHTechLandmarkTracker>());
	UMHTechTrackerModels* Asset = NewObject<UMHTechTrackerModels>(Tracker.Get());
	Tracker->Initialize(Asset);
	TStrongObjectPtr<UNNEModelData> Data(NewObject<UNNEModelData>());
	Asset->FaceDetectorModelData = Data.Get();
	Asset->FullFaceTrackerModelData = Data.Get();
	Asset->BrowsDenseTrackerModelData = Data.Get();
	Asset->EyesDenseTrackerModelData = Data.Get();
	Asset->MouthDenseTrackerModelData = Data.Get();
	Asset->LipzipDenseTrackerModelData = Data.Get();
	Asset->NasioLabialsDenseTrackerModelData = Data.Get();
	Asset->ChinDenseTrackerModelData = Data.Get();
	Asset->TeethDenseTrackerModelData = Data.Get();
	Asset->TeethConfidenceTrackerModelData = Data.Get();
	TestFalse(TEXT("Asset paths alone do not enable tracking"), Tracker->IsReady());
	const TSharedRef<FModelInstance> Model = MakeShared<FModelInstance>();
	Asset->FaceDetectorModel = Model;
	Asset->FullFaceTrackerModel = Model;
	Asset->BrowsDenseTrackerModel = Model;
	Asset->EyesDenseTrackerModel = Model;
	Asset->MouthDenseTrackerModel = Model;
	Asset->LipzipDenseTrackerModel = Model;
	Asset->NasioLabialsDenseTrackerModel = Model;
	Asset->ChinDenseTrackerModel = Model;
	Asset->TeethDenseTrackerModel = Model;
	Asset->TeethConfidenceTrackerModel = Model;
	TestFalse(TEXT("Injected models without a published backend do not enable tracking"), Tracker->IsReady());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMetaHumanCustomMeshTrackingStateTest, "MetaHuman.CustomMeshTool.TrackingState", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanCustomMeshTrackingStateTest::RunTest(const FString&)
{
	FMHTechTrackingTargetKey Key;
	Key.AssetPath = FSoftObjectPath(TEXT("/Game/Head.Head"));
	FMHTechTrackingObservation Observation;
	Observation.ImageSize = FIntPoint(2, 2);
	Observation.ImagePixels.Init(FColor::Red, 4);
	Observation.ControllerData = { 1, 2, 3 };
	Observation.Curves.Add(TEXT("eye"), { { FVector2D(0.25, 0.5), FVector2D(1.25, 1.5) } });
	Observation.ControlVertices.Add(TEXT("eye"), { { FVector2D(0.12345, 0.6789) } });
	Observation.CaptureTransform.SetTranslation(FVector(12, 34, 56));
	TestTrue(TEXT("Complete observation validates"), Observation.IsValid());
	FMHTechLandmarkTrackingState State;
	State.PerTarget.Add(Key, Observation);
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes, true);
	FObjectAndNameAsStringProxyArchive WriteAr(Writer, false);
	State.Serialize(WriteAr);
	FMHTechLandmarkTrackingState Restored;
	FMemoryReader Reader(Bytes, true);
	Reader.SetCustomVersions(WriteAr.GetCustomVersions());
	FObjectAndNameAsStringProxyArchive ReadAr(Reader, false);
	Restored.Serialize(ReadAr);
	TestFalse(TEXT("Independent state read succeeds"), ReadAr.IsError());
	TestEqual(TEXT("Independent state read consumes the full state"), ReadAr.Tell(), int64(Bytes.Num()));
	TestTrue(TEXT("State round trip preserves exact capture and controls"), State.Identical(&Restored, 0));
	TArray<uint8> UndoBytes;
	FMemoryWriter UndoWriter(UndoBytes, true);
	UndoWriter.SetIsTransacting(true);
	FObjectAndNameAsStringProxyArchive UndoWriteAr(UndoWriter, false);
	State.Serialize(UndoWriteAr);
	TestFalse(TEXT("Transaction state write succeeds"), UndoWriteAr.IsError());
	FMemoryReader UndoReader(UndoBytes, true);
	UndoReader.SetIsTransacting(true);
	UndoReader.SetCustomVersions(UndoWriteAr.GetCustomVersions());
	FObjectAndNameAsStringProxyArchive UndoAr(UndoReader, false);
	FMHTechLandmarkTrackingState UndoState;
	UndoState.Serialize(UndoAr);
	TestFalse(TEXT("Transaction state read succeeds"), UndoAr.IsError());
	TestEqual(TEXT("Transaction read consumes the full state"), UndoAr.Tell(), int64(UndoBytes.Num()));
	TestTrue(TEXT("Transaction archive retains tracking for undo"), State.Identical(&UndoState, 0));
	Restored.PerTarget[Key].ControlVertices[TEXT("eye")].Points[0].X += 0.001;
	TestFalse(TEXT("Control-only edits participate in equality"), State.Identical(&Restored, 0));
	FMHTechTrackingObservation Reordered = Observation;
	Observation.Curves.Add(TEXT("mouth"), { { FVector2D(1, 1) } });
	Reordered.Curves.Reset();
	Reordered.Curves.Add(TEXT("mouth"), { { FVector2D(1, 1) } });
	Reordered.Curves.Add(TEXT("eye"), Observation.Curves[TEXT("eye")]);
	TestTrue(TEXT("Curve map equality ignores insertion order"), Observation == Reordered);
	Observation.ImagePixels.Pop();
	TestFalse(TEXT("Mismatched pixel count is rejected"), Observation.IsValid());
	TStrongObjectPtr<UMHTechLandmarkTracker> Tracker(NewObject<UMHTechLandmarkTracker>());
	TestFalse(TEXT("Invalid images never enter the tracker pipeline"), Tracker->TrackImage({}, -1, 1024).ContainsData());
	TStrongObjectPtr<UMetaHumanLandmarkTrackingEditTool> Host(NewObject<UMetaHumanLandmarkTrackingEditTool>());
	Host->Initialize(TEXT("Tracking"), {});
	TestFalse(TEXT("Invalid observation cannot replace committed host data"), Host->CommitObservation(Key, &Observation));
	TestTrue(TEXT("Rejected observation leaves collection empty"), Host->GetState().PerTarget.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanCustomMeshVisibleContoursTest, "MetaHuman.CustomMeshTool.VisibleContours",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanCustomMeshVisibleContoursTest::RunTest(const FString&)
{
	TStrongObjectPtr<UMHTechLandmarkTracker> Tracker(NewObject<UMHTechLandmarkTracker>());
	Tracker->InitializeContourData(1024, 1024);
	FMHTechContourConfig Config;
	if (!TestTrue(TEXT("Contour configuration loads"), Config.Load()))
	{
		return false;
	}
	const FFrameTrackingContourData Preset = Config.GetDefaultContours(FVector2D(1024, 1024), EMHTechContourPreset::Tracking);
	const FFrameTrackingContourData Input = Config.GetDefaultContours(FVector2D(1024, 1024), EMHTechContourPreset::Neutral);
	const TMap<FString, TArray<FVector2D>> Tracked = Tracker->GetTrackingContours(Input);
	if (!TestFalse(TEXT("Preset yields visible curves"), Tracked.IsEmpty()))
	{
		return false;
	}
	int32 ExcludedCount = 0;
	for (const TPair<FString, FTrackingContour>& Pair : Input.TrackingContours)
	{
		if (!Preset.TrackingContours.Contains(Pair.Key))
		{
			++ExcludedCount;
			TestFalse(TEXT("Contours outside the no-brows/no-iris preset are excluded"), Tracked.Contains(Pair.Key));
		}
	}
	TestTrue(TEXT("Fixture exercises contours outside the preset"), ExcludedCount > 0);

	TSharedPtr<FMHTechCurveController> Controller = Tracker->GetCurveDataController();
	UMHTechContourState* Data = Controller->GetContourData();
	const FString HiddenName = Tracked.CreateConstIterator().Key();
	Data->FrameTrackingContourData.TrackingContours[HiddenName].State.bVisible = false;
	FString EditedName;
	for (TPair<FString, FMHTechReducedContour>& Pair : Data->ReducedContourData)
	{
		if (Pair.Key != HiddenName && Tracked.Contains(Pair.Key) && Pair.Value.ControlVertices.Num() > 1)
		{
			EditedName = Pair.Key;
			Pair.Value.ControlVertices[0].PointPosition += FVector2D(3, 4);
			Data->ManuallyModifiedCurves.Add(EditedName);
			break;
		}
	}
	if (!TestFalse(TEXT("Fixture has an editable visible curve"), EditedName.IsEmpty()))
	{
		return false;
	}
	Controller->GenerateCurvesFromControlVertices();
	FMHTechTrackingObservation Saved;
	UE::MetaHuman::LandmarkTracking::SaveController(Saved, *Controller);
	TestFalse(TEXT("Hidden contours are not saved as viewport curves"), Saved.Curves.Contains(HiddenName));
	TestTrue(TEXT("Hidden contour controls are retained"), Saved.ControlVertices.Contains(HiddenName));
	TestTrue(TEXT("Edited viewport curve uses the reduced spline"), Saved.Curves[EditedName].Points == Data->GetReducedDataForDrawing()[EditedName]);
	TestTrue(TEXT("Edited viewport points differ from raw tracker samples"),
		Saved.Curves[EditedName].Points != Data->FrameTrackingContourData.TrackingContours[EditedName].DensePoints);
	const TMap<FString, FMHTechCurvePoints> ExpectedCurves = Saved.Curves;
	// Simulate a previously saved observation with unfiltered raw contours.
	for (const TPair<FString, FTrackingContour>& Pair : Data->FrameTrackingContourData.TrackingContours)
	{
		Saved.Curves.Add(Pair.Key, { Pair.Value.DensePoints });
	}
	Tracker->InitializeContourData(1024, 1024);
	Controller = Tracker->GetCurveDataController();
	TestTrue(TEXT("Full controller data restores"), UE::MetaHuman::LandmarkTracking::LoadController(Saved, *Controller));
	Controller->GenerateCurvesFromControlVertices();
	Controller->GenerateDrawDataForDensePoints();
	UE::MetaHuman::LandmarkTracking::UpdateVisibleCurves(Saved, *Controller);
	TestTrue(TEXT("Restored legacy display map uses only visible, edited curves"), Saved.Curves.OrderIndependentCompareEqual(ExpectedCurves));
	TestTrue(
		TEXT("Hidden controller contour survives serialization"), Controller->GetContourData()->FrameTrackingContourData.TrackingContours.Contains(HiddenName));
	return true;
}
#endif
