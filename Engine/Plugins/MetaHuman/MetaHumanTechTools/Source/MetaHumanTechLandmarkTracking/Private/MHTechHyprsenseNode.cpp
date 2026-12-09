// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MHTechHyprsenseNode.h"

#include "MetaHumanTrace.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "MetaHuman"

namespace UE::MetaHuman::Pipeline
{
	FMHTechHyprsenseNode::FMHTechHyprsenseNode(const FString& InName) : FMHTechHyprsenseNodeBase(TEXT("Hyprsense"), InName)
	{
		Pins.Add(FPin(TEXT("UE Image In"), EPinDirection::Input, EPinType::UE_Image));
		Pins.Add(FPin(TEXT("Contours Out"), EPinDirection::Output, EPinType::Contours));
		// Each paired eye/brow model runs once in the left slot and produces both sides.
		ProcessPart = { false, true, false, true, true, true, true, true, true, false, true };
		TrackerPartInputSizeX = { 256, 256, 512, 512, 512, 256, 256, 512, 256, 0, 256 };
		TrackerPartInputSizeY = { 256, 256, 512, 512, 512, 256, 256, 512, 256, 0, 256 };
	}

	bool FMHTechHyprsenseNode::Start(const TSharedPtr<FPipelineData>& InPipelineData)
	{
		if (!bIsInitialized)
		{
			ErrorCode = EErrorCode::InvalidTracker;
			ErrorMessage = TEXT("Not initialized.");
			InPipelineData->SetErrorNodeCode(ErrorCode);
			InPipelineData->SetErrorNodeMessage(ErrorMessage);
			return false;
		}

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		NNEModels[1] = EyebrowTracker;
		NNEModels[3] = EyeTracker;
		NNEModels[4] = LipsTracker;
		NNEModels[5] = LipzipTracker;
		NNEModels[6] = NasolabialNoseTracker;
		NNEModels[7] = ChinTracker;
		NNEModels[8] = TeethTracker;
		NNEModels[10] = TeethConfidenceTracker;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		NNERunSyncModels[1] = EyebrowTrackerModel;
		NNERunSyncModels[3] = EyeTrackerModel;
		NNERunSyncModels[4] = LipsTrackerModel;
		NNERunSyncModels[5] = LipzipTrackerModel;
		NNERunSyncModels[6] = NasolabialNoseTrackerModel;
		NNERunSyncModels[7] = ChinTrackerModel;
		NNERunSyncModels[8] = TeethTrackerModel;
		NNERunSyncModels[10] = TeethConfidenceTrackerModel;

		InitTransformLandmark131to159();

		bIsFaceDetected = false;
		ErrorMessage = TEXT("");
		LastTransform << 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f;

		return true;
	}

	bool FMHTechHyprsenseNode::Process(const TSharedPtr<FPipelineData>& InPipelineData)
	{
		MHA_CPUPROFILER_EVENT_SCOPE(FMHTechHyprsenseNode::Process);

		if (!bIsInitialized)
		{
			ErrorCode = EErrorCode::InvalidTracker;
			ErrorMessage = TEXT("Not initialized.");
			InPipelineData->SetErrorNodeCode(ErrorCode);
			InPipelineData->SetErrorNodeMessage(ErrorMessage);
			return false;
		}

		const FUEImageDataType& Input = InPipelineData->GetData<FUEImageDataType>(Pins[0]);
		FPartPoints SparseTrackerPointsInversed;
		TArray<FPartPoints> OutputArrayPerModelInversed;
		bool bProcessedSuccessfully = ProcessLandmarks(Input, false, OutputArrayPerModelInversed, SparseTrackerPointsInversed, false);

		if (!bProcessedSuccessfully)
		{
			InPipelineData->SetErrorNodeCode(ErrorCode);
			InPipelineData->SetErrorNodeMessage(ErrorMessage);
			return false;
		}
		else
		{
			FFrameTrackingContourData Output;

			// Sparse tracker results
			if (bAddSparseTrackerResultsToOutput)
			{
				AddContourToOutput(SparseTrackerPointsInversed.Points, EmptyConfidences(SparseTrackerPointsInversed.Points.Num()), CurveSparseTrackerMap,
					LandmarkSparseTrackerMap, Output);
			}

			// Brow
			AddContourToOutput(
				OutputArrayPerModelInversed[1].Points, EmptyConfidences(OutputArrayPerModelInversed[1].Points.Num()), CurveBrowMap, LandmarkBrowMap, Output);

			// Eye-Iris
			AddContourToOutput(OutputArrayPerModelInversed[3].Points, EmptyConfidences(OutputArrayPerModelInversed[3].Points.Num()), CurveEyeIrisMap,
				LandmarkEyeIrisMap, Output);

			// Lip
			AddContourToOutput(
				OutputArrayPerModelInversed[4].Points, EmptyConfidences(OutputArrayPerModelInversed[4].Points.Num()), CurveLipMap, LandmarkLipMap, Output);

			// LipZip
			AddContourToOutput(OutputArrayPerModelInversed[5].Points, EmptyConfidences(OutputArrayPerModelInversed[5].Points.Num()), CurveLipzipMap,
				LandmarkLipzipMap, Output);

			TArray<float> NasoOutArray, NoseOutArray;
			if (!OutputArrayPerModelInversed[6].Points.IsEmpty())
			{
				NasoOutArray.SetNum(100); //The number of nasolabial landmarks (x,y) 50 * 2 = 10
				NoseOutArray.SetNum(98);  //The number of nose landmarks (x,y) 49 * 2 = 98

				// Since nose & nasolabial are combined in the tracker, you need to separate output result
				FMemory::Memcpy(NasoOutArray.GetData(), OutputArrayPerModelInversed[6].Points.GetData(), 100 * sizeof(float));
				FMemory::Memcpy(NoseOutArray.GetData(), OutputArrayPerModelInversed[6].Points.GetData() + 100, 98 * sizeof(float));
			}

			// Nasolab
			AddContourToOutput(NasoOutArray, EmptyConfidences(NasoOutArray.Num()), CurveNasolabMap, LandmarkNasolabMap, Output);

			// Nose
			AddContourToOutput(NoseOutArray, EmptyConfidences(NoseOutArray.Num()), CurveNoseMap, LandmarkNoseMap, Output);

			// Chin
			AddContourToOutput(
				OutputArrayPerModelInversed[7].Points, EmptyConfidences(OutputArrayPerModelInversed[7].Points.Num()), CurveChinMap, LandmarkChinMap, Output);

			// Teeth
			AddContourToOutput(OutputArrayPerModelInversed[8].Points, OutputArrayPerModelInversed[10].Points, CurveTeethMap, LandmarkTeethMap, Output);

			InPipelineData->SetData<FFrameTrackingContourData>(Pins[1], MoveTemp(Output));
			return true;
		}
	}

	bool FMHTechHyprsenseNode::SetTrackers(const TSharedPtr<UE::NNE::IModelInstanceGPU>& InFaceTracker,
		const TSharedPtr<UE::NNE::IModelInstanceGPU>& InFaceDetector, const TSharedPtr<UE::NNE::IModelInstanceGPU>& InEyebrowTracker,
		const TSharedPtr<UE::NNE::IModelInstanceGPU>& InEyeTracker, const TSharedPtr<UE::NNE::IModelInstanceGPU>& InLipsTracker,
		const TSharedPtr<UE::NNE::IModelInstanceGPU>& InLipZipTracker, const TSharedPtr<UE::NNE::IModelInstanceGPU>& InNasolabialNoseTracker,
		const TSharedPtr<UE::NNE::IModelInstanceGPU>& InChinTracker, const TSharedPtr<UE::NNE::IModelInstanceGPU>& InTeethTracker,
		const TSharedPtr<UE::NNE::IModelInstanceGPU>& InTeethConfidenceTracker)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		FaceTracker = InFaceTracker;
		FaceDetector = InFaceDetector;
		EyebrowTracker = InEyebrowTracker;
		EyeTracker = InEyeTracker;
		LipsTracker = InLipsTracker;
		LipzipTracker = InLipZipTracker;
		NasolabialNoseTracker = InNasolabialNoseTracker;
		ChinTracker = InChinTracker;
		TeethTracker = InTeethTracker;
		TeethConfidenceTracker = InTeethConfidenceTracker;

		return SetTrackers(static_cast<TSharedPtr<UE::NNE::IModelInstanceRunSync>>(FaceTracker),
			static_cast<TSharedPtr<UE::NNE::IModelInstanceRunSync>>(FaceDetector), static_cast<TSharedPtr<UE::NNE::IModelInstanceRunSync>>(EyebrowTracker),
			static_cast<TSharedPtr<UE::NNE::IModelInstanceRunSync>>(EyeTracker), static_cast<TSharedPtr<UE::NNE::IModelInstanceRunSync>>(LipsTracker),
			static_cast<TSharedPtr<UE::NNE::IModelInstanceRunSync>>(LipzipTracker),
			static_cast<TSharedPtr<UE::NNE::IModelInstanceRunSync>>(NasolabialNoseTracker),
			static_cast<TSharedPtr<UE::NNE::IModelInstanceRunSync>>(ChinTracker), static_cast<TSharedPtr<UE::NNE::IModelInstanceRunSync>>(TeethTracker),
			static_cast<TSharedPtr<UE::NNE::IModelInstanceRunSync>>(TeethConfidenceTracker));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	bool FMHTechHyprsenseNode::SetTrackers(const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InFaceTracker,
		const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InFaceDetector, const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InEyebrowTracker,
		const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InEyeTracker, const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InLipsTracker,
		const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InLipZipTracker, const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InNasolabialNoseTracker,
		const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InChinTracker, const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InTeethTracker,
		const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InTeethConfidenceTracker)
	{
		using namespace UE::NNE;

		FaceTrackerModel = InFaceTracker;
		FaceDetectorModel = InFaceDetector;
		EyebrowTrackerModel = InEyebrowTracker;
		EyeTrackerModel = InEyeTracker;
		LipsTrackerModel = InLipsTracker;
		LipzipTrackerModel = InLipZipTracker;
		NasolabialNoseTrackerModel = InNasolabialNoseTracker;
		ChinTrackerModel = InChinTracker;
		TeethTrackerModel = InTeethTracker;
		TeethConfidenceTrackerModel = InTeethConfidenceTracker;

		const TMap<TSharedPtr<IModelInstanceRunSync>, ETrackerType> TrackerTypeMap = {
			{ FaceTrackerModel, ETrackerType::FaceTracker },
			{ FaceDetectorModel, ETrackerType::FaceDetector },
			{ EyebrowTrackerModel, ETrackerType::EyebrowTracker },
			{ EyeTrackerModel, ETrackerType::EyeTracker },
			{ LipsTrackerModel, ETrackerType::LipsTracker },
			{ LipzipTrackerModel, ETrackerType::LipzipTracker },
			{ NasolabialNoseTrackerModel, ETrackerType::NasoLabialTracker },
			{ ChinTrackerModel, ETrackerType::ChinTracker },
			{ TeethTrackerModel, ETrackerType::TeethTracker },
			{ TeethConfidenceTrackerModel, ETrackerType::TeethConfidenceTracker },
		};

		const TMap<ETrackerType, UE::NNE::FTensorShape> InputValidationMap = {
			{ ETrackerType::FaceDetector, FTensorShape::Make({ 1, 3, (unsigned int)DetectorInputSizeY, (unsigned int)DetectorInputSizeX }) },
			{ ETrackerType::FaceTracker, FTensorShape::Make({ 1, 3, (unsigned int)TrackerInputSizeY, (unsigned int)TrackerInputSizeX }) },
			{ ETrackerType::EyebrowTracker, FTensorShape::Make({ 2, 3, (unsigned int)TrackerInputSizeY, (unsigned int)TrackerInputSizeX }) },
			{ ETrackerType::EyeTracker, FTensorShape::Make({ 2, 3, 512, 512 }) }, { ETrackerType::LipsTracker, FTensorShape::Make({ 1, 3, 512, 512 }) },
			{ ETrackerType::LipzipTracker, FTensorShape::Make({ 1, 3, (unsigned int)TrackerInputSizeY, (unsigned int)TrackerInputSizeX }) },
			{ ETrackerType::NasoLabialTracker, FTensorShape::Make({ 1, 3, (unsigned int)TrackerInputSizeY, (unsigned int)TrackerInputSizeX }) },
			{ ETrackerType::ChinTracker, FTensorShape::Make({ 1, 3, 512, 512 }) },
			{ ETrackerType::TeethTracker, FTensorShape::Make({ 1, 3, (unsigned int)TrackerInputSizeY, (unsigned int)TrackerInputSizeX }) },
			{ ETrackerType::TeethConfidenceTracker, FTensorShape::Make({ 1, 3, (unsigned int)TrackerInputSizeY, (unsigned int)TrackerInputSizeX }) }
		};

		// note that we represent expected scalars as empty tensor shapes
		const TMap<ETrackerType, TArray<UE::NNE::FTensorShape>> OutputValidationMap = {
			{ ETrackerType::FaceDetector, { FTensorShape::Make({ 1, 4212, 2 }), FTensorShape::Make({ 1, 4212, 4 }) } },
			{ ETrackerType::FaceTracker, { FTensorShape::Make({ 1, 131, 2 }), FTensorShape::Make({ 1, 1 }) } },
			{ ETrackerType::EyebrowTracker, { FTensorShape::Make({ 2, 48, 2 }), FTensorShape{} } },
			{ ETrackerType::EyeTracker, { FTensorShape::Make({ 2, 64, 2 }), FTensorShape{} } },
			{ ETrackerType::LipsTracker, { FTensorShape::Make({ 1, 216, 2 }), FTensorShape{} } },
			{ ETrackerType::LipzipTracker, { FTensorShape::Make({ 1, 2, 2 }), FTensorShape{} } },
			{ ETrackerType::NasoLabialTracker, { FTensorShape::Make({ 1, 99, 2 }), FTensorShape{} } },
			{ ETrackerType::ChinTracker, { FTensorShape::Make({ 1, 49, 2 }), FTensorShape{} } },
			{ ETrackerType::TeethTracker, { FTensorShape::Make({ 1, 4, 2 }), FTensorShape{} } },
			{ ETrackerType::TeethConfidenceTracker, { FTensorShape::Make({ 1, 4 }) } }
		};

		return CheckTrackers(InputValidationMap, OutputValidationMap, TrackerTypeMap);
	}

}

#undef LOCTEXT_NAMESPACE
