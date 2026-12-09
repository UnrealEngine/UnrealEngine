// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Dom/JsonObject.h"
#include "MHTechContourConfig.h"
#include "MHTechHyprsenseNode.h"
#include "MHTechLandmarkTracker.h"
#include "UObject/GarbageCollection.h"
#include "MHTechShapeAnnotation.h"
#include "MHTechShapeAnnotationWrapper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include <atomic>

namespace
{
	class FRegressionModelInstance : public UE::NNE::IModelInstanceCPU
	{
	public:
		bool bFaceModel = false;
		bool bFail = false;
		std::atomic<int32> RunCount{ 0 };
		TArray<UE::NNE::FTensorDesc> OutputDescs = {
			UE::NNE::FTensorDesc::Make(TEXT("Points"), UE::NNE::FSymbolicTensorShape::Make({ 4 }), ENNETensorDataType::Float)
		};

		virtual TConstArrayView<UE::NNE::FTensorDesc> GetInputTensorDescs() const override { return {}; }
		virtual TConstArrayView<UE::NNE::FTensorDesc> GetOutputTensorDescs() const override
		{
			return OutputDescs;
		}
		virtual TConstArrayView<UE::NNE::FTensorShape> GetInputTensorShapes() const override { return {}; }
		virtual TConstArrayView<UE::NNE::FTensorShape> GetOutputTensorShapes() const override { return {}; }
		virtual ESetInputTensorShapesStatus SetInputTensorShapes(TConstArrayView<UE::NNE::FTensorShape>) override
		{
			return ESetInputTensorShapesStatus::Ok;
		}

		virtual ERunSyncStatus RunSync(TConstArrayView<UE::NNE::FTensorBindingCPU>, TConstArrayView<UE::NNE::FTensorBindingCPU> Outputs) override
		{
			++RunCount;
			if (bFail)
			{
				return ERunSyncStatus::Fail;
			}
			if (bFaceModel)
			{
				float* Points = static_cast<float*>(Outputs[0].Data);
				for (int32 Index = 0; Index < 131; ++Index)
				{
					Points[2 * Index] = 40.0f + 10.0f * (Index % 13);
					Points[2 * Index + 1] = 40.0f + 10.0f * (Index / 13);
				}
				*static_cast<float*>(Outputs[1].Data) = 1.0f;
			}
			else
			{
				FMemory::Memzero(Outputs[0].Data, Outputs[0].SizeInBytes);
			}
			return ERunSyncStatus::Ok;
		}
	};

	class FShapeValidationModelInstance : public FRegressionModelInstance
	{
	public:
		TArray<UE::NNE::FTensorDesc> InputDescs;
		TArray<UE::NNE::FTensorShape> ConfiguredInputShapes;

		virtual TConstArrayView<UE::NNE::FTensorDesc> GetInputTensorDescs() const override
		{
			return InputDescs;
		}

		virtual ESetInputTensorShapesStatus SetInputTensorShapes(TConstArrayView<UE::NNE::FTensorShape> Shapes) override
		{
			ConfiguredInputShapes.Reset();
			ConfiguredInputShapes.Append(Shapes.GetData(), Shapes.Num());
			return ESetInputTensorShapesStatus::Ok;
		}
	};

	class FRegressionHyprsenseNode : public UE::MetaHuman::Pipeline::FMHTechHyprsenseNode
	{
	public:
		FRegressionHyprsenseNode() : FMHTechHyprsenseNode(TEXT("Regression"))
		{
			TSharedRef<FRegressionModelInstance> Face = MakeShared<FRegressionModelInstance>();
			Face->bFaceModel = true;
			FaceTrackerModel = Face;
			InitTransformLandmark131to159();
			for (int32 Index = 0; Index < EFacePart::Num; ++Index)
			{
				if (ProcessPart[Index])
				{
					Models.Add(Index, MakeShared<FRegressionModelInstance>());
					NNERunSyncModels[Index] = Models[Index];
				}
			}
		}

		bool Track()
		{
			bIsFaceDetected = true;
			LastTransform << 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f;
			UE::MetaHuman::Pipeline::FUEImageDataType Image;
			Image.Width = 256;
			Image.Height = 256;
			Image.Data.SetNumZeroed(Image.Width * Image.Height * 4);
			TArray<FPartPoints> Dense;
			FPartPoints Sparse;
			return ProcessLandmarks(Image, false, Dense, Sparse, false);
		}

		using FMHTechHyprsenseNodeBase::GetRotationToUpright;
		using FMHTechHyprsenseNodeBase::CheckTrackers;

		FIntPoint GetCombinedTrackerInputSize() const
		{
			return FIntPoint(TrackerPartInputSizeX[LipsNasoNoseTeeth], TrackerPartInputSizeY[LipsNasoNoseTeeth]);
		}

		void SetPairedPartFlags(bool bRight, bool bLeft)
		{
			ProcessPart[RightEyeBrow] = bRight;
			ProcessPart[LeftEyeBrow] = bLeft;
			ProcessPart[RightEye] = bRight;
			ProcessPart[LeftEye] = bLeft;
			NNERunSyncModels[RightEyeBrow] = Models[LeftEyeBrow];
			NNERunSyncModels[RightEye] = Models[LeftEye];
		}

		void RemoveModel(int32 Index)
		{
			NNERunSyncModels[Index].Reset();
		}
		TMap<int32, TSharedPtr<FRegressionModelInstance>> Models;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechDenseModelFailureTest, "MetaHuman.TechLandmarkTracking.DenseModelFailures",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechDenseModelFailureTest::RunTest(const FString&)
{
	FRegressionHyprsenseNode Node;
	TestTrue(TEXT("All dense models succeed"), Node.Track());
	TestEqual(TEXT("One eyebrow model invocation for both sides"), Node.Models[1]->RunCount.load(), 1);
	TestEqual(TEXT("One eye model invocation for both sides"), Node.Models[3]->RunCount.load(), 1);
	TestFalse(TEXT("Right eyebrow is not a separate model"), Node.Models.Contains(0));
	TestFalse(TEXT("Right eye is not a separate model"), Node.Models.Contains(2));

	const TMap<int32, FString> FailureCases = {
		{ 1, TEXT("EyebrowTracker") }, { 3, TEXT("EyeTracker") }, { 4, TEXT("LipsTracker") },
		{ 5, TEXT("LipzipTracker") }, { 6, TEXT("NasoLabialTracker") }, { 7, TEXT("ChinTracker") },
		{ 8, TEXT("TeethTracker") }, { 10, TEXT("FaceTeethConfidenceTracker") }
	};
	for (const TPair<int32, FString>& Failure : FailureCases)
	{
		Node.Models[Failure.Key]->bFail = true;
		TestFalse(TEXT("A failed dense model fails the frame"), Node.Track());
		TestEqual(TEXT("Failure names the actual tracker"), Node.GetErrorMessage(), Failure.Value + TEXT(" failed to track"));
		Node.Models[Failure.Key]->bFail = false;
	}
	Node.RemoveModel(1);
	TestFalse(TEXT("A missing active model fails validation"), Node.Track());
	TestEqual(TEXT("Missing model names the eyebrow tracker"), Node.GetErrorMessage(), FString(TEXT("EyebrowTracker is invalid")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechPairedTrackerDispatchTest, "MetaHuman.TechLandmarkTracking.PairedTrackerDispatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechPairedTrackerDispatchTest::RunTest(const FString&)
{
	for (int32 Flags = 1; Flags <= 3; ++Flags)
	{
		FRegressionHyprsenseNode Node;
		Node.SetPairedPartFlags((Flags & 1) != 0, (Flags & 2) != 0);
		TestTrue(TEXT("Either or both side flags run the shared batches"), Node.Track());
		TestEqual(TEXT("Eyebrow batch runs once"), Node.Models[1]->RunCount.load(), 1);
		TestEqual(TEXT("Eye batch runs once"), Node.Models[3]->RunCount.load(), 1);

		Node.RemoveModel(0);
		Node.RemoveModel(2);
		TestTrue(TEXT("Right-side flags do not require separate right-side models"), Node.Track());
		TestEqual(TEXT("Eyebrow batch still runs once per frame"), Node.Models[1]->RunCount.load(), 2);
		TestEqual(TEXT("Eye batch still runs once per frame"), Node.Models[3]->RunCount.load(), 2);

		Node.Models[1]->bFail = true;
		TestFalse(TEXT("A failed shared batch fails the frame"), Node.Track());
		TestEqual(TEXT("Shared batch failure is reported once"), Node.GetErrorMessage(), FString(TEXT("EyebrowTracker failed to track")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechMissingSplineEndpointTest, "MetaHuman.TechLandmarkTracking.MissingSplineEndpoints",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechMissingSplineEndpointTest::RunTest(const FString&)
{
	using namespace MHTechShapeAnnotation;
	const TMap<FString, FKeypoint> Keypoints = {
		{ TEXT("Start"), { { 0.0, 0.0 }, EVertexStyle::Smooth, true } },
		{ TEXT("Join"), { { 3.0, 0.0 }, EVertexStyle::Smooth, true } },
		{ TEXT("End"), { { 6.0, 0.0 }, EVertexStyle::Smooth, true } }
	};
	const TMap<FString, FKeypointCurve> Curves = {
		{ TEXT("First"), { TEXT("Start"), TEXT("Join"), {} } },
		{ TEXT("Second"), { TEXT("Join"), TEXT("End"), {} } }
	};

	// Exercise both direct copying and resampling, including neighbouring curves with no internal controls.
	for (const int32 Density : { 0, 5 })
	{
		const TMap<FString, int32> Densities = { { TEXT("First"), Density }, { TEXT("Second"), Density } };
		for (const FString& MissingKey : { FString(TEXT("Start")), FString(TEXT("Join")), FString(TEXT("End")) })
		{
			FMHTechShapeAnnotation Annotation;
			TMap<FString, FKeypoint> IncompleteKeypoints = Keypoints;
			IncompleteKeypoints.Remove(MissingKey);
			Annotation.Initialize(IncompleteKeypoints, Curves);
			TestTrue(TEXT("A missing endpoint rejects the complete spline set"), Annotation.GetDrawingSplines(Densities).IsEmpty());

			Annotation.GetKeypointsRef().Add(MissingKey, Keypoints[MissingKey]);
			const TMap<FString, TArray<FPoint2D>> Recovered = Annotation.GetDrawingSplines(Densities);
			TestEqual(TEXT("Restoring the endpoint allows both curves to be generated"), Recovered.Num(), 2);
			for (const TPair<FString, TArray<FPoint2D>>& Spline : Recovered)
			{
				TestEqual(TEXT("Recovered spline includes the requested internal points and both endpoints"), Spline.Value.Num(), Density + 2);
			}

			Annotation.GetKeypointsRef().Remove(MissingKey);
			TestTrue(TEXT("Endpoint removal after generation is validated again"), Annotation.GetDrawingSplines(Densities).IsEmpty());
		}

		FMHTechShapeAnnotation Annotation;
		Annotation.Initialize(Keypoints, Curves);
		Annotation.GetKeypointCurvesRef()[TEXT("Second")].EndKeypointName = TEXT("Missing");
		TestTrue(TEXT("Changing an endpoint reference after initialization is validated"), Annotation.GetDrawingSplines(Densities).IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechContourBoundaryTest, "MetaHuman.TechLandmarkTracking.ContourBoundaries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechContourBoundaryTest::RunTest(const FString&)
{
	FMHTechShapeAnnotationWrapper Wrapper;
	TArray<FVector2D> Points;
	for (int32 Index = 0; Index < 24; ++Index)
	{
		Points.Emplace(Index, Index);
	}
	const TArray<FVector2D> Fallback = Wrapper.GetControlVerticesForCurve(Points, TEXT("crv_brow_upper_r"), EMHTechCurveDisplayMode::Visualization);
	TestEqual(TEXT("Preset index equal to point count uses all internal points"), Fallback.Num(), 22);
	Points.Emplace(24, 24);
	const TArray<FVector2D> Preset = Wrapper.GetControlVerticesForCurve(Points, TEXT("crv_brow_upper_r"), EMHTechCurveDisplayMode::Visualization);
	TestEqual(TEXT("A valid final preset index retains the preset"), Preset.Num(), 7);

	TestTrue(TEXT("An unknown visualization preset has no internal control points"),
		Wrapper.GetControlVerticesForCurve(Points, TEXT("Unknown"), EMHTechCurveDisplayMode::Visualization).IsEmpty());
	TestTrue(TEXT("Endpoint-only curves have no internal control points"),
		Wrapper.GetControlVerticesForCurve({ { 0.0, 0.0 }, { 1.0, 1.0 } }, TEXT("crv_brow_upper_r"), EMHTechCurveDisplayMode::Visualization).IsEmpty());
	TestTrue(TEXT("Empty curves have no control points"),
		Wrapper.GetControlVerticesForCurve({}, TEXT("Unknown"), EMHTechCurveDisplayMode::Editing).IsEmpty());

	using namespace MHTechShapeAnnotation;
	const TMap<FString, FKeypoint> Keypoints = {
		{ TEXT("Start"), { { -2.0, 0.0 }, EVertexStyle::Sharp, true } },
		{ TEXT("Join"), { { 0.0, 0.0 }, EVertexStyle::Smooth, true } },
		{ TEXT("End"), { { 1.0, 2.0 }, EVertexStyle::Sharp, true } }
	};
	TMap<FString, FKeypointCurve> Curves = {
		{ TEXT("First"), { TEXT("Start"), TEXT("Join"), { { -1.0, 0.0 } } } },
		{ TEXT("Second"), { TEXT("Join"), TEXT("End"), { { 0.5, 1.0 } } } }
	};
	const TMap<FString, int32> Densities = { { TEXT("First"), 10 }, { TEXT("Second"), 10 } };
	FMHTechShapeAnnotation Annotation;
	Annotation.Initialize(Keypoints, Curves);
	const TArray<FPoint2D> Forward = Annotation.GetDrawingSplines(Densities)[TEXT("First")];
	Swap(Curves[TEXT("Second")].StarKeypointName, Curves[TEXT("Second")].EndKeypointName);
	Annotation.Initialize(Keypoints, Curves);
	const TArray<FPoint2D> Reversed = Annotation.GetDrawingSplines(Densities)[TEXT("First")];
	if (!TestEqual(TEXT("Connected curve reversal preserves sample count"), Reversed.Num(), Forward.Num()))
	{
		return false;
	}
	for (int32 Index = 0; Index < Forward.Num(); ++Index)
	{
		TestTrue(TEXT("Joining the start or end of another curve gives the same spline"), (Forward[Index] - Reversed[Index]).Length() < 1.e-6);
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechContourSelectionLifetimeTest, "MetaHuman.TechLandmarkTracking.ContourSelectionLifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechContourSelectionLifetimeTest::RunTest(const FString&)
{
	TStrongObjectPtr<UMHTechLandmarkTracker> Tracker(NewObject<UMHTechLandmarkTracker>());
	Tracker->InitializeContourData(256, 256);
	TSharedPtr<FMHTechCurveController> Controller = Tracker->GetCurveDataController();
	TWeakObjectPtr<UMHTechContourState> PreviousState = Controller->GetContourData().Get();
	Tracker->InitializeContourData(256, 256);
	CollectGarbage(RF_NoFlags);
	if (!TestTrue(TEXT("A retained controller keeps the previous contour state alive"), PreviousState.IsValid()))
	{
		return false;
	}

	Controller->ResolveCurveSelectionFromSelectedPoints({ INDEX_NONE, MAX_int32 });
	TestTrue(TEXT("Stale point IDs select no curves"), PreviousState->GetSelectedCurves().IsEmpty());
	Controller->UpdateDensePointsAfterDragging({ INDEX_NONE, MAX_int32 });
	TestFalse(TEXT("Adding a point to an unknown curve is rejected"), Controller->AddRemoveKey(FVector2D::ZeroVector, TEXT("Unknown"), true));

	bool bClearedPointSelection = false;
	Controller->GetCurvesSelectedDelegate().AddLambda([&bClearedPointSelection](bool bClearPoints)
	{
		bClearedPointSelection |= bClearPoints;
	});
	Controller->UpdateIndividualCurves(FFrameTrackingContourData());
	TestTrue(TEXT("Rebuilding point IDs clears the old point selection"), bClearedPointSelection);

	TWeakObjectPtr<UMHTechLandmarkTracker> WeakTracker = Tracker.Get();
	Tracker.Reset();
	CollectGarbage(RF_NoFlags);
	TestFalse(TEXT("A retained controller does not retain the tracker"), WeakTracker.IsValid());
	TestTrue(TEXT("Contour state survives its tracker"), PreviousState.IsValid());
	Controller.Reset();
	CollectGarbage(RF_NoFlags);
	TestFalse(TEXT("Releasing the controller releases the previous contour state"), PreviousState.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechSplineSamplingTest, "MetaHuman.TechLandmarkTracking.SplineSampling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechSplineSamplingTest::RunTest(const FString&)
{
	using namespace MHTechShapeAnnotation;
	const TMap<FString, FKeypoint> Keypoints = {
		{ TEXT("Start"), { { 0.0, 0.0 }, EVertexStyle::Sharp, true } },
		{ TEXT("End"), { { 4.0, 0.0 }, EVertexStyle::Sharp, true } }
	};
	TMap<FString, FKeypointCurve> Curves = {
		{ TEXT("Curve"), { TEXT("Start"), TEXT("End"), { { 1.0, 1.0 }, { 2.0, 0.0 }, { 3.0, 1.0 } } } }
	};
	const TMap<FString, int32> Densities = { { TEXT("Curve"), 20 } };
	FMHTechShapeAnnotation Annotation;
	Annotation.Initialize(Keypoints, Curves);
	const TArray<FPoint2D> Forward = Annotation.GetDrawingSplines(Densities)[TEXT("Curve")];
	FKeypointCurve& Curve = Curves[TEXT("Curve")];
	Swap(Curve.StarKeypointName, Curve.EndKeypointName);
	Swap(Curve.InternalPoints[0], Curve.InternalPoints[2]);
	Annotation.Initialize(Keypoints, Curves);
	const TArray<FPoint2D> Reversed = Annotation.GetDrawingSplines(Densities)[TEXT("Curve")];
	if (!TestEqual(TEXT("Spline reversal preserves sample count"), Reversed.Num(), Forward.Num()))
	{
		return false;
	}
	for (int32 Index = 0; Index < Forward.Num(); ++Index)
	{
		TestTrue(TEXT("Equal-length sections are sampled independently of direction"),
			(Forward[Index] - Reversed[Reversed.Num() - Index - 1]).Length() < 1.e-6);
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechUprightRotationTest, "MetaHuman.TechLandmarkTracking.UprightRotation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechUprightRotationTest::RunTest(const FString&)
{
	FRegressionHyprsenseNode Node;
	TArray<float> Landmarks;
	Landmarks.SetNumZeroed(166);
	Landmarks[140] = 10.25f;
	Landmarks[141] = 20.125f;
	Landmarks[164] = 30.75f;
	Landmarks[165] = 21.875f;
	const float Rotation = Node.GetRotationToUpright(Landmarks);
	TestTrue(TEXT("Upright rotation retains subpixel eye positions"), FMath::IsNearlyEqual(Rotation, FMath::Atan2(1.75f, 20.5f), 1.e-6f));

	for (float& Coordinate : Landmarks)
	{
		Coordinate += 0.375f;
	}
	TestTrue(TEXT("Subpixel translation preserves upright rotation"), FMath::IsNearlyEqual(Node.GetRotationToUpright(Landmarks), Rotation, 1.e-6f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechContourConfigValidationTest, "MetaHuman.TechLandmarkTracking.ContourConfigValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechContourConfigValidationTest::RunTest(const FString&)
{
	const FString Json = TEXT(R"({
		"version": { "major": 1, "minor": 0 },
		"data": {
			"Start": { "type": "landmark", "screen_default": [0.25, 0.5] },
			"End": { "type": "landmark", "screen_default": [0.75, 0.5] },
			"Curve": { "type": "curve", "start": "Start", "end": "End", "screen_default": [0.25, 0.5, 0.5, 0.5, 0.75, 0.5] },
			"Point": { "type": "landmark", "point_curve": true, "screen_default": [0.5, 0.5] }
		}
	})");
	TSharedPtr<FJsonObject> Root;
	if (!TestTrue(TEXT("Config fixture parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) && Root.IsValid()))
	{
		return false;
	}
	FMHTechContourConfig Config;
	TestTrue(TEXT("Valid curve endpoints and standalone points are accepted"), Config.Parse(*Root));
	TestEqual(TEXT("Defaults include both endpoints, the curve and the standalone point"),
		Config.GetDefaultContours(FVector2D(256, 256)).TrackingContours.Num(), 4);

	struct FScalingCase
	{
		FVector2D ImageSize;
		FVector2D Start;
		FVector2D Center;
		FVector2D End;
	};
	const FScalingCase ScalingCases[] = {
		{ { 16, 16 }, { 4, 8 }, { 8, 8 }, { 12, 8 } },
		{ { 1024, 1024 }, { 256, 512 }, { 512, 512 }, { 768, 512 } },
		{ { 2048, 2048 }, { 512, 1024 }, { 1024, 1024 }, { 1536, 1024 } },
		{ { 4096, 4096 }, { 1024, 2048 }, { 2048, 2048 }, { 3072, 2048 } },
		{ { 640, 480 }, { 160, 240 }, { 320, 240 }, { 480, 240 } }
	};
	for (const FScalingCase& ScalingCase : ScalingCases)
	{
		const FFrameTrackingContourData Scaled = Config.GetDefaultContours(ScalingCase.ImageSize);
		const FTrackingContour* ScaledCurve = Scaled.TrackingContours.Find(TEXT("Curve"));
		if (!ScaledCurve || ScaledCurve->DensePoints.Num() != 3)
		{
			AddError(TEXT("Scaling must preserve the fixture curve's three points"));
			return false;
		}
		TestTrue(TEXT("Curve start scales to image pixels"), ScaledCurve->DensePoints[0].Equals(ScalingCase.Start));
		TestTrue(TEXT("Curve center scales to image pixels"), ScaledCurve->DensePoints[1].Equals(ScalingCase.Center));
		TestTrue(TEXT("Curve end scales to image pixels"), ScaledCurve->DensePoints[2].Equals(ScalingCase.End));
		const TMap<FString, FVector2D> ExpectedLandmarks = {
			{ TEXT("Start"), ScalingCase.Start }, { TEXT("End"), ScalingCase.End }, { TEXT("Point"), ScalingCase.Center }
		};
		for (const TPair<FString, FVector2D>& Expected : ExpectedLandmarks)
		{
			const FTrackingContour* Landmark = Scaled.TrackingContours.Find(Expected.Key);
			if (!Landmark || Landmark->DensePoints.Num() != 1)
			{
				AddError(TEXT("Scaling must preserve endpoints and standalone landmarks"));
				return false;
			}
			TestTrue(TEXT("Landmark uses the same pixel mapping as curves"), Landmark->DensePoints[0].Equals(Expected.Value));
		}
	}

	const TSharedPtr<FJsonObject> Curve = Root->GetObjectField(TEXT("data"))->GetObjectField(TEXT("Curve"));
	for (const FString& Field : { FString(TEXT("start")), FString(TEXT("end")) })
	{
		const FString Endpoint = Curve->GetStringField(Field);
		Curve->RemoveField(Field);
		TestFalse(Field + TEXT(" must be present"), Config.Parse(*Root));
		Curve->SetStringField(Field, TEXT(""));
		TestFalse(Field + TEXT(" must not be empty"), Config.Parse(*Root));
		Curve->SetNumberField(Field, 1);
		TestFalse(Field + TEXT(" must be a string"), Config.Parse(*Root));
		Curve->SetStringField(Field, TEXT("Unknown"));
		TestFalse(Field + TEXT(" must identify a known endpoint"), Config.Parse(*Root));
		Curve->SetStringField(Field, Endpoint);
	}
	TestTrue(TEXT("Restoring endpoints restores a valid config"), Config.Parse(*Root));
	TestTrue(TEXT("Packaged tracking configuration remains valid"), Config.Load());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechSparseSplineTest, "MetaHuman.TechLandmarkTracking.SparseSpline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechSparseSplineTest::RunTest(const FString&)
{
	using namespace MHTechShapeAnnotation;
	const TMap<FString, FKeypoint> Keypoints = {
		{ TEXT("Start"), { { 0.0, 0.0 }, EVertexStyle::Sharp, true } },
		{ TEXT("End"), { { 3.0, 0.0 }, EVertexStyle::Sharp, true } }
	};
	for (int32 ControlCount = 0; ControlCount <= 2; ++ControlCount)
	{
		FKeypointCurve Curve{ TEXT("Start"), TEXT("End"), {} };
		for (int32 Index = 0; Index < ControlCount; ++Index)
		{
			Curve.InternalPoints.Emplace(3.0 * (Index + 1) / (ControlCount + 1), 0.0);
		}
		FMHTechShapeAnnotation Annotation;
		Annotation.Initialize(Keypoints, { { TEXT("Curve"), Curve } });
		for (int32 Density = 0; Density <= 2; ++Density)
		{
			const FString Context = FString::Printf(TEXT("%d controls, %d internal samples: "), ControlCount, Density);
			const TMap<FString, TArray<FPoint2D>> Splines = Annotation.GetDrawingSplines({ { TEXT("Curve"), Density } });
			const TArray<FPoint2D>* Points = Splines.Find(TEXT("Curve"));
			if (!Points)
			{
				AddError(Context + TEXT("curve is missing"));
				return false;
			}
			if (!TestEqual(Context + TEXT("sample count includes both endpoints"), Points->Num(), Density + 2))
			{
				return false;
			}
			for (int32 Index = 0; Index < Points->Num(); ++Index)
			{
				const FPoint2D Expected(3.0 * Index / (Density + 1), 0.0);
				TestTrue(Context + TEXT("samples retain the straight curve and endpoints"), ((*Points)[Index] - Expected).Length() < 1.e-6);
			}
		}
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechContourDragDensityTest, "MetaHuman.TechLandmarkTracking.ContourDragDensity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechContourDragDensityTest::RunTest(const FString&)
{
	for (const int32 PointCount : { 2, 3, 26 })
	{
		if (PointCount < 2)
		{
			AddError(TEXT("Contour drag fixture requires at least two dense points"));
			return false;
		}

		FFrameTrackingContourData TrackingData;
		FTrackingContour Curve;
		Curve.StartPointName = TEXT("Start");
		Curve.EndPointName = TEXT("End");
		for (int32 Index = 0; Index < PointCount; ++Index)
		{
			Curve.DensePoints.Emplace(100.0 * Index / (PointCount - 1), 0.0);
		}
		TrackingData.TrackingContours.Add(TEXT("Start")).DensePoints = { Curve.DensePoints[0] };
		TrackingData.TrackingContours.Add(TEXT("End")).DensePoints = { Curve.DensePoints.Last() };
		TrackingData.TrackingContours.Add(TEXT("Curve"), MoveTemp(Curve));
		TrackingData.TrackingContours.Add(TEXT("Point")).DensePoints = { FVector2D(50.0, 50.0) };

		TStrongObjectPtr<UMHTechContourState> State(NewObject<UMHTechContourState>());
		FMHTechCurveController Controller(State.Get());
		Controller.InitializeContoursFromConfig(TrackingData, TEXT("1.0.0"));
		const TArray<FMHTechControlVertex> StartVertices = State->GetControlVerticesForCurve(TEXT("Start"));
		const TArray<FMHTechControlVertex> PointVertices = State->GetControlVerticesForCurve(TEXT("Point"));
		if (StartVertices.Num() != 1 || PointVertices.Num() != 1)
		{
			AddError(TEXT("Fixture must supply endpoint and standalone point controls"));
			return false;
		}

		for (int32 Drag = 0; Drag < 5; ++Drag)
		{
			const FString Context = FString::Printf(TEXT("%d dense points, drag %d: "), PointCount, Drag);
			const FVector2D StartPosition(0.0, Drag + 1.0);
			const FVector2D PointPosition(50.0, 51.0 + Drag);
			Controller.MoveSelectedPoint(StartPosition, StartVertices[0].PointId);
			Controller.MoveSelectedPoint(PointPosition, PointVertices[0].PointId);
			const TArray<FVector2D>* DrawingPoints = State->GetReducedDataForDrawing().Find(TEXT("Curve"));
			if (!DrawingPoints)
			{
				AddError(Context + TEXT("generated spline is missing"));
				return false;
			}
			TestEqual(Context + TEXT("generated spline preserves sample count"), DrawingPoints->Num(), PointCount);
			Controller.UpdateDensePointsAfterDragging({ StartVertices[0].PointId, PointVertices[0].PointId });
			const TArray<FVector2D>& DensePoints = State->FrameTrackingContourData.TrackingContours[TEXT("Curve")].DensePoints;
			if (!TestEqual(Context + TEXT("committed spline preserves sample count"), DensePoints.Num(), PointCount))
			{
				return false;
			}
			TestTrue(Context + TEXT("drag updates the start endpoint"), DensePoints[0].Equals(StartPosition));
			TestTrue(Context + TEXT("drag preserves the end endpoint"), DensePoints.Last().Equals(FVector2D(100.0, 0.0)));
			const TArray<FVector2D>& SinglePoint = State->FrameTrackingContourData.TrackingContours[TEXT("Point")].DensePoints;
			if (!TestEqual(Context + TEXT("standalone point retains one sample"), SinglePoint.Num(), 1))
			{
				return false;
			}
			TestTrue(Context + TEXT("standalone point follows the drag"), SinglePoint[0].Equals(PointPosition));
		}
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechDragPreservesUnrelatedCurvesTest, "MetaHuman.TechLandmarkTracking.DragPreservesUnrelatedCurves",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechDragPreservesUnrelatedCurvesTest::RunTest(const FString&)
{
	FFrameTrackingContourData TrackingData;
	TrackingData.TrackingContours.Add(TEXT("Start")).DensePoints = { { 0.0, 0.0 } };
	TrackingData.TrackingContours.Add(TEXT("End")).DensePoints = { { 100.0, 0.0 } };
	TrackingData.TrackingContours.Add(TEXT("OtherEnd")).DensePoints = { { 100.0, 100.0 } };
	TrackingData.TrackingContours.Add(TEXT("UnrelatedStart")).DensePoints = { { 200.0, 200.0 } };
	TrackingData.TrackingContours.Add(TEXT("UnrelatedEnd")).DensePoints = { { 300.0, 200.0 } };
	FTrackingContour Curve;
	Curve.StartPointName = TEXT("Start");
	Curve.EndPointName = TEXT("End");
	Curve.DensePoints = { { 0.0, 0.0 }, { 50.0, 0.0 }, { 100.0, 0.0 } };
	TrackingData.TrackingContours.Add(TEXT("Curve"), Curve);
	Curve.EndPointName = TEXT("OtherEnd");
	Curve.DensePoints = { { 0.0, 0.0 }, { 50.0, 50.0 }, { 100.0, 100.0 } };
	TrackingData.TrackingContours.Add(TEXT("SharedEndpointCurve"), Curve);
	Curve.StartPointName = TEXT("UnrelatedStart");
	Curve.EndPointName = TEXT("UnrelatedEnd");
	Curve.DensePoints = { { 200.0, 200.0 }, { 250.0, 210.0 }, { 300.0, 200.0 } };
	TrackingData.TrackingContours.Add(TEXT("Unrelated"), Curve);
	const TArray<FVector2D> OriginalUnrelatedPoints = Curve.DensePoints;
	TStrongObjectPtr<UMHTechContourState> State(NewObject<UMHTechContourState>());
	FMHTechCurveController Controller(State.Get());
	Controller.InitializeContoursFromConfig(TrackingData, TEXT("1.0.0"));
	FMHTechReducedContour* Unrelated = State->ReducedContourData.Find(TEXT("Unrelated"));
	const TArray<FMHTechControlVertex> StartVertices = State->GetControlVerticesForCurve(TEXT("Start"));
	if (!Unrelated || StartVertices.Num() != 1)
	{
		AddError(TEXT("Fixture requires an unrelated curve and a shared endpoint control"));
		return false;
	}
	// A simplified curve need not reproduce the original tracked samples.
	Unrelated->ControlVertices.Reset();
	const FVector2D NewStart(5.0, 10.0);
	Controller.MoveSelectedPoint(NewStart, StartVertices[0].PointId);
	const TArray<FVector2D>* GeneratedUnrelated = State->GetReducedDataForDrawing().Find(TEXT("Unrelated"));
	if (!GeneratedUnrelated || !TestTrue(TEXT("Fixture exposes a change if the unrelated spline is committed"), *GeneratedUnrelated != OriginalUnrelatedPoints))
	{
		return false;
	}
	Controller.UpdateDensePointsAfterDragging({ StartVertices[0].PointId });
	for (const FString Name : { TEXT("Curve"), TEXT("SharedEndpointCurve") })
	{
		const FTrackingContour* Updated = State->FrameTrackingContourData.TrackingContours.Find(Name);
		if (!Updated || Updated->DensePoints.IsEmpty())
		{
			AddError(TEXT("Connected curve must retain its dense points"));
			return false;
		}
		TestTrue(TEXT("Both curves sharing the dragged endpoint are updated"), Updated->DensePoints[0].Equals(NewStart));
	}
	Controller.UpdateDensePointsAfterDragging({ INDEX_NONE });
	TestTrue(TEXT("Dragging and an invalid selection leave unrelated tracked samples unchanged"),
		State->FrameTrackingContourData.TrackingContours[TEXT("Unrelated")].DensePoints == OriginalUnrelatedPoints);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechClearDrawDataTest, "MetaHuman.TechLandmarkTracking.ClearDrawData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechClearDrawDataTest::RunTest(const FString&)
{
	FFrameTrackingContourData TrackingData;
	FTrackingContour& Curve = TrackingData.TrackingContours.Add(TEXT("Curve"));
	Curve.StartPointName = TEXT("Start");
	Curve.EndPointName = TEXT("End");
	Curve.DensePoints = { { 0.0, 0.0 }, { 20.0, 20.0 }, { 40.0, 0.0 } };
	TrackingData.TrackingContours.Add(TEXT("Start")).DensePoints = { { 0.0, 0.0 } };
	TrackingData.TrackingContours.Add(TEXT("End")).DensePoints = { { 40.0, 0.0 } };
	TrackingData.TrackingContours.Add(TEXT("Point")).DensePoints = { { 50.0, 50.0 } };
	TStrongObjectPtr<UMHTechContourState> State(NewObject<UMHTechContourState>());
	FMHTechCurveController Controller(State.Get());
	Controller.InitializeContoursFromConfig(TrackingData, TEXT("1.0.0"));
	const TArray<FMHTechControlVertex> StartVertices = State->GetControlVerticesForCurve(TEXT("Start"));
	if (StartVertices.Num() != 1)
	{
		AddError(TEXT("Fixture must supply a start endpoint"));
		return false;
	}
	// Leave an edit uncommitted so rebuilding from the original tracking data would lose it.
	Controller.MoveSelectedPoint(FVector2D(5.0, 10.0), StartVertices[0].PointId);
	const TMap<FString, FMHTechReducedContour> OriginalControls = State->ReducedContourData;
	const TMap<FString, TArray<FVector2D>> OriginalSplines = State->GetReducedDataForDrawing();
	const TMap<FString, TArray<FVector2D>> OriginalDense = State->GetTrackingContourDataForDrawing();
	TestFalse(TEXT("Fixture has generated splines"), OriginalSplines.IsEmpty());
	TestFalse(TEXT("Fixture has dense draw data"), OriginalDense.IsEmpty());

	Controller.ClearDrawData();
	TestTrue(TEXT("Reduced draw cache is cleared"), State->GetReducedDataForDrawing().IsEmpty());
	TestTrue(TEXT("Dense draw cache is cleared"), State->GetTrackingContourDataForDrawing().IsEmpty());
	TestEqual(TEXT("Configuration is retained"), State->ContourDataConfigVersion, FString(TEXT("1.0.0")));
	TestEqual(TEXT("Editable contours are retained"), State->ReducedContourData.Num(), OriginalControls.Num());
	TestTrue(TEXT("Manual edit markers are retained"), State->ManuallyModifiedCurves.Contains(TEXT("Curve")));
	for (const TPair<FString, FMHTechReducedContour>& Original : OriginalControls)
	{
		for (const FMHTechControlVertex& Vertex : Original.Value.ControlVertices)
		{
			const FMHTechControlVertex* Retained = State->GetControlVertexFromPointId(Vertex.PointId);
			if (!Retained)
			{
				AddError(TEXT("Clearing draw data must retain every editable vertex"));
				return false;
			}
			TestTrue(TEXT("Uncommitted control positions are retained"), Retained->PointPosition.Equals(Vertex.PointPosition));
		}
	}
	Controller.GenerateCurvesFromControlVertices();
	Controller.GenerateDrawDataForDensePoints();
	TestTrue(TEXT("Spline rebuild preserves uncommitted edits"), State->GetReducedDataForDrawing().OrderIndependentCompareEqual(OriginalSplines));
	TestTrue(TEXT("Dense rebuild preserves tracking data"), State->GetTrackingContourDataForDrawing().OrderIndependentCompareEqual(OriginalDense));

	Controller.ClearDrawData();
	Controller.OffsetSelectedPoints({ INDEX_NONE }, FVector2D(1.0, 1.0));
	TestTrue(TEXT("Missing selection safely rebuilds the retained splines"), State->GetReducedDataForDrawing().OrderIndependentCompareEqual(OriginalSplines));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechMissingReducedSplineTest, "MetaHuman.TechLandmarkTracking.MissingReducedSpline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechMissingReducedSplineTest::RunTest(const FString&)
{
	FFrameTrackingContourData TrackingData;
	FTrackingContour Curve;
	Curve.StartPointName = TEXT("Start");
	Curve.EndPointName = TEXT("End");
	Curve.DensePoints = { { 0.0, 0.0 }, { 20.0, 0.0 }, { 40.0, 0.0 }, { 60.0, 0.0 } };
	Curve.State.bVisible = true;
	TrackingData.TrackingContours.Add(TEXT("Curve"), Curve);
	TrackingData.TrackingContours.Add(TEXT("Unedited"), Curve);
	Curve.State.bVisible = false;
	TrackingData.TrackingContours.Add(TEXT("Hidden"), Curve);
	TrackingData.TrackingContours.Add(TEXT("Start")).DensePoints = { { 0.0, 0.0 } };
	TrackingData.TrackingContours.Add(TEXT("End")).DensePoints = { { 60.0, 0.0 } };
	TStrongObjectPtr<UMHTechContourState> State(NewObject<UMHTechContourState>());
	FMHTechCurveController Controller(State.Get());
	Controller.InitializeContoursFromConfig(TrackingData, TEXT("1.0.0"));
	FMHTechReducedContour* Reduced = State->ReducedContourData.Find(TEXT("Curve"));
	if (!Reduced)
	{
		AddError(TEXT("Fixture must supply editable controls"));
		return false;
	}
	Reduced->ControlVertices.Reset();
	FMHTechControlVertex& Vertex = Reduced->ControlVertices.AddDefaulted_GetRef();
	Vertex.PointPosition = FVector2D(30.0, 20.0);
	Vertex.CurveNames = { TEXT("Curve") };
	State->ManuallyModifiedCurves.Add(TEXT("Curve"));
	State->ManuallyModifiedCurves.Add(TEXT("Hidden"));
	Controller.GenerateCurvesFromControlVertices();
	const TArray<FVector2D>* Generated = State->GetReducedDataForDrawing().Find(TEXT("Curve"));
	if (!Generated)
	{
		AddError(TEXT("Valid endpoints must generate an edited spline"));
		return false;
	}
	const TArray<FVector2D> EditedPoints = *Generated;
	TestTrue(TEXT("Edited fixture differs from tracking points"), EditedPoints != Curve.DensePoints);
	const TMap<FString, TArray<FVector2D>> ExpectedEdited = { { TEXT("Curve"), EditedPoints }, { TEXT("Unedited"), Curve.DensePoints } };
	const TMap<FString, TArray<FVector2D>> ExpectedFallback = { { TEXT("Curve"), Curve.DensePoints }, { TEXT("Unedited"), Curve.DensePoints } };
	TestTrue(TEXT("Valid draw data uses edits only for modified visible curves"),
		Controller.GetDensePointsForVisibleCurves().OrderIndependentCompareEqual(ExpectedEdited));

	for (const bool bMissingStart : { true, false })
	{
		FTrackingContour& InvalidCurve = State->FrameTrackingContourData.TrackingContours[TEXT("Curve")];
		FString& Endpoint = bMissingStart ? InvalidCurve.StartPointName : InvalidCurve.EndPointName;
		const FString OriginalEndpoint = Endpoint;
		Endpoint = TEXT("Missing");
		Controller.GenerateCurvesFromControlVertices();
		TestTrue(TEXT("Missing endpoint rejects the generated spline set"), State->GetReducedDataForDrawing().IsEmpty());
		TestTrue(TEXT("Missing reduced data falls back to tracking points and keeps hidden curves hidden"),
			Controller.GetDensePointsForVisibleCurves().OrderIndependentCompareEqual(ExpectedFallback));
		TestTrue(TEXT("Fallback preserves the authored edit marker"), State->ManuallyModifiedCurves.Contains(TEXT("Curve")));
		TestTrue(TEXT("Fallback preserves editable control positions"),
			State->GetControlVertexPositions(TEXT("Curve")) == TArray<FVector2D>{ FVector2D(30.0, 20.0) });
		Endpoint = OriginalEndpoint;
		Controller.GenerateCurvesFromControlVertices();
		TestTrue(TEXT("Restoring the endpoint displays the original edited spline again"),
			Controller.GetDensePointsForVisibleCurves().OrderIndependentCompareEqual(ExpectedEdited));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechCurveInsertionTest, "MetaHuman.TechLandmarkTracking.CurveInsertion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechCurveInsertionTest::RunTest(const FString&)
{
	struct FInsertionCase
	{
		int32 ControlCount;
		double Position;
		int32 ExpectedIndex;
	};
	const FInsertionCase Cases[] = {
		{ 0, 0.0, 0 }, { 1, 0.0, 0 }, { 2, 0.0, 0 },
		{ 2, 10.0, 0 }, { 2, 30.0, 1 }, { 2, 50.0, 2 }, { 2, 60.0, 2 }
	};
	for (const FInsertionCase& InsertionCase : Cases)
	{
		FFrameTrackingContourData TrackingData;
		FTrackingContour& Curve = TrackingData.TrackingContours.Add(TEXT("Curve"));
		Curve.StartPointName = TEXT("Start");
		Curve.EndPointName = TEXT("End");
		Curve.DensePoints = { { 0.0, 0.0 }, { 20.0, 0.0 }, { 40.0, 0.0 }, { 60.0, 0.0 } };
		TrackingData.TrackingContours.Add(TEXT("Start")).DensePoints = { { 0.0, 0.0 } };
		TrackingData.TrackingContours.Add(TEXT("End")).DensePoints = { { 60.0, 0.0 } };
		TStrongObjectPtr<UMHTechContourState> State(NewObject<UMHTechContourState>());
		FMHTechCurveController Controller(State.Get());
		Controller.InitializeContoursFromConfig(TrackingData, TEXT("1.0.0"));
		FMHTechReducedContour* Reduced = State->ReducedContourData.Find(TEXT("Curve"));
		if (!Reduced)
		{
			AddError(TEXT("Fixture must supply a reduced curve"));
			return false;
		}
		Reduced->ControlVertices.Reset();
		TArray<FVector2D> ExpectedPositions;
		for (int32 Index = 0; Index < InsertionCase.ControlCount; ++Index)
		{
			FMHTechControlVertex& Vertex = Reduced->ControlVertices.AddDefaulted_GetRef();
			Vertex.PointPosition = FVector2D(20.0 * (Index + 1), 0.0);
			Vertex.CurveNames = { TEXT("Curve") };
			ExpectedPositions.Add(Vertex.PointPosition);
		}
		const FVector2D InsertionPosition(InsertionCase.Position, 0.0);
		ExpectedPositions.Insert(InsertionPosition, InsertionCase.ExpectedIndex);
		const FString Context = FString::Printf(TEXT("%d controls, insert at %.1f: "), InsertionCase.ControlCount, InsertionCase.Position);
		TestTrue(Context + TEXT("key is added"), Controller.AddRemoveKey(InsertionPosition, TEXT("Curve"), true));
		const TArray<FMHTechControlVertex> Vertices = State->GetControlVerticesForCurve(TEXT("Curve"));
		if (!TestEqual(Context + TEXT("one control is added"), Vertices.Num(), ExpectedPositions.Num()))
		{
			return false;
		}
		for (int32 Index = 0; Index < Vertices.Num(); ++Index)
		{
			TestTrue(Context + TEXT("control order is preserved"), Vertices[Index].PointPosition.Equals(ExpectedPositions[Index]));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechTrackerInputShapeTest, "MetaHuman.TechLandmarkTracking.TrackerInputShape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechTrackerInputShapeTest::RunTest(const FString&)
{
	using namespace UE::NNE;
	using FNode = UE::MetaHuman::Pipeline::FMHTechHyprsenseNodeBase;
	using ETrackerType = FNode::ETrackerType;
	AddExpectedError(TEXT("Using custom tracker model of input resolution"), EAutomationExpectedErrorFlags::Contains, 4);
	for (const ETrackerType Type : { ETrackerType::FaceTracker, ETrackerType::EyeTracker, ETrackerType::EyebrowTracker,
		ETrackerType::LipsNasoNoseTeethTracker })
	{
		const int32 Batch = Type == ETrackerType::EyeTracker || Type == ETrackerType::EyebrowTracker ? 2 : 1;
		const TMap<ETrackerType, FTensorShape> Inputs = { { Type, FTensorShape::Make({ static_cast<uint32>(Batch), 3, 256, 256 }) } };
		const TMap<ETrackerType, TArray<FTensorShape>> Outputs = { { Type, { FTensorShape::Make({ 4 }) } } };
		const TArray<TArray<int32>> InvalidShapes = {
			{ Batch + 1, 3, 256, 256 }, { Batch, 1, 256, 256 }, { Batch, 4, 256, 256 },
			{ -1, 3, 256, 256 }, { Batch, -1, 256, 256 }, { Batch, 3, 0, 0 },
			{ Batch, 3, -1, -1 }, { Batch, 3, 128, 256 }
		};
		for (const TArray<int32>& Shape : InvalidShapes)
		{
			FRegressionHyprsenseNode Node;
			TSharedPtr<FShapeValidationModelInstance> Model = MakeShared<FShapeValidationModelInstance>();
			Model->InputDescs = { FTensorDesc::Make(TEXT("Image"), FSymbolicTensorShape::Make(Shape), ENNETensorDataType::Float) };
			TestFalse(TEXT("Incompatible input shape is rejected"), Node.CheckTrackers(Inputs, Outputs, { { Model, Type } }));
			TestTrue(TEXT("Rejected shape is not sent to NNE"), Model->ConfiguredInputShapes.IsEmpty());
			TestTrue(TEXT("Rejected shape reports an invalid tracker"), Node.GetErrorCode() == FNode::EErrorCode::InvalidTracker);
		}
		for (const int32 Resolution : { 256, 128 })
		{
			FRegressionHyprsenseNode Node;
			TSharedPtr<FShapeValidationModelInstance> Model = MakeShared<FShapeValidationModelInstance>();
			Model->InputDescs = {
				FTensorDesc::Make(TEXT("Image"), FSymbolicTensorShape::Make({ Batch, 3, Resolution, Resolution }), ENNETensorDataType::Float)
			};
			TestTrue(TEXT("Expected batch and channels permit square resolutions"), Node.CheckTrackers(Inputs, Outputs, { { Model, Type } }));
			if (!TestEqual(TEXT("Valid shape is configured in NNE"), Model->ConfiguredInputShapes.Num(), 1))
			{
				return false;
			}
			const TConstArrayView<uint32> Configured = Model->ConfiguredInputShapes[0].GetData();
			if (!TestEqual(TEXT("Configured input has four dimensions"), Configured.Num(), 4))
			{
				return false;
			}
			TestEqual(TEXT("Configured batch matches the tracker"), Configured[0], static_cast<uint32>(Batch));
			TestEqual(TEXT("Configured input has RGB channels"), Configured[1], 3u);
			TestEqual(TEXT("Configured height matches the model"), Configured[2], static_cast<uint32>(Resolution));
			TestEqual(TEXT("Configured width matches the model"), Configured[3], static_cast<uint32>(Resolution));
			if (Type == ETrackerType::LipsNasoNoseTeethTracker)
			{
				TestEqual(TEXT("Combined tracker crop dimensions match its input"), Node.GetCombinedTrackerInputSize(), FIntPoint(Resolution, Resolution));
			}
		}
	}
	return true;
}
#endif
