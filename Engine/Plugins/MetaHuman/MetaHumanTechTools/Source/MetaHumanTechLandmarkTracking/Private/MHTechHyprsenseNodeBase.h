// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Nodes/HyprsenseUtils.h"

#include "NNE.h"
#include "NNEModelData.h"
#include "NNERuntimeCPU.h"
#include "NNERuntimeGPU.h"
#include "Pipeline/Node.h"
#include "Pipeline/PipelineData.h"

#define UE_API METAHUMANTECHLANDMARKTRACKING_API

namespace UE::MetaHuman::Pipeline
{
	class FMHTechHyprsenseNodeBase : public FNode, public FHyprsenseUtils
	{
	public:
		enum EErrorCode
		{
			InvalidTracker = 0,
			ModelNotLoaded,
			InvalidIOConfig,
			FailedToTrack
		};

		enum class ETrackerType : uint8
		{
			FaceTracker = 0,
			FaceDetector,
			EyebrowTracker,
			EyeTracker,
			LipsTracker,
			LipzipTracker,
			NasoLabialTracker,
			ChinTracker,
			TeethTracker,
			LipsNasoNoseTeethTracker,
			TeethConfidenceTracker,
		};

		struct FInterval
		{
			// Defines continuous interval of indices [Start,End]
			int32 Start{};
			int32 End{};

			// Any additional indices added to continuous interval above
			TArray<int32> AdditionalIndices{};
		};

		UE_API FMHTechHyprsenseNodeBase(const FString& InTypeName, const FString& InName);

		virtual bool Start(const TSharedPtr<FPipelineData>& InPipelineData) override = 0;
		virtual bool Process(const TSharedPtr<FPipelineData>& InPipelineData) override = 0;

		UE_API FString GetErrorMessage() const;
		UE_API EErrorCode GetErrorCode() const;

	protected:
		enum EFacePart
		{
			RightEyeBrow,
			LeftEyeBrow,
			RightEye,
			LeftEye,
			Lips,
			Lipzip,
			NasolabialNose,
			Chin,
			Teeth,
			LipsNasoNoseTeeth,
			TeethConfidence,
			Num = 11
		};

		struct FPartPoints
		{
			TArray<float> Points;
		};

		UE_API Matrix23f GetTransformFromLandmarkPart(
			int32 InImageWidth, int32 InImageHeight, int32 InCropBoxSize, const TArray<float>& InLandmarks, float InRotation, bool bFlip, PartType InPartType);
		UE_API Matrix23f GetTransformFromLandmarkFacePart(int32 InImageWidth, int32 InImageHeight, int32 InCropBoxSize, const TArray<float>& InLandmarks,
			EFacePart InPartName, float InRotation, bool bFlip, bool bIsRealtime);

		UE_API TArray<float> SelectLandmarksToCrop(const TArray<float>& InLandmarks, const TArray<int32>& InLandmarkIndices,
			const TArray<int32>& LandmarkRangeIdxNormal, const TArray<int32>& InLandmarkIdxRangeExtra, const TArray<int32>& InLandmarkIdxCenter,
			const TArray<int32>& InLandmarkIdxCenterExtra, const TArray<int32>& InLandmarkIdxExtra);

		UE_API void AddContourToOutput(const TArray<float>& InPoints, const TArray<float>& InConfidences, const TMap<FString, FInterval>& InCurveMap,
			const TMap<FString, int32>& InLandmarkMap, FFrameTrackingContourData& OutResult);

		UE_API float GetRotationToUpright(const TArray<float>& InLandmarks);

		UE_API Bbox GetInversedBbox(Bbox& InBbox, const Matrix23f& InTransform);
		UE_API TArray<float> GetInversedPoints(float* InLandmarks, int32 InNum, const Matrix23f& InTransform);

		UE_API void InitTransformLandmark131to159();
		UE_API TArray<float> GetLandmark131to159(const TArray<float>& InLandmarks131);
		TArray<int32> Index131to159;

		UE_API bool ProcessLandmarks(const FUEImageDataType& Input, bool bIsRealtime, TArray<FPartPoints>& OutDenseTrackerPointsPerModelInversed,
			FPartPoints& OutSparseTrackerPointsInversed, bool bInRunSparseTrackerOnly);

		static inline TArray<float> EmptyConfidences(int32 Size)
		{
			TArray<float> Confidences;
			Confidences.Init(1.0f, Size);
			return Confidences;
		}

		UE_API bool CheckTrackers(const TMap<ETrackerType, UE::NNE::FTensorShape>& InputValidationMap,
			const TMap<ETrackerType, TArray<UE::NNE::FTensorShape>>& OutputValidationMap,
			const TMap<TSharedPtr<UE::NNE::IModelInstanceRunSync>, ETrackerType>& TrackerTypeMap);

		// Face detector anchor counts (dimension 1 of the {1, N, 2} scores and {1, N, 4} boxes outputs) that CheckTrackers accepts.
		static constexpr int32 SupportedDetectorOutputCounts[] = { 4212, 3000 };

		int32 TrackerInputSizeX = 256;
		int32 TrackerInputSizeY = 256;

		TArray<int32> TrackerPartInputSizeX;
		TArray<int32> TrackerPartInputSizeY;

		UE_DEPRECATED(5.8, "FaceTracker is deprecated. Use FaceTrackerModel instead.")
		TSharedPtr<UE::NNE::IModelInstanceGPU> FaceTracker{};
		UE_DEPRECATED(5.8, "FaceDetector is deprecated. Use FaceDetectorModel instead.")
		TSharedPtr<UE::NNE::IModelInstanceGPU> FaceDetector{};
		UE_DEPRECATED(5.8, "EyebrowTracker is deprecated. Use EyebrowTrackerModel instead.")
		TSharedPtr<UE::NNE::IModelInstanceGPU> EyebrowTracker{};
		UE_DEPRECATED(5.8, "EyeTracker is deprecated. Use EyeTrackerModel instead.")
		TSharedPtr<UE::NNE::IModelInstanceGPU> EyeTracker{};
		UE_DEPRECATED(5.8, "LipsTracker is deprecated. Use LipsTrackerModel instead.")
		TSharedPtr<UE::NNE::IModelInstanceGPU> LipsTracker{};
		UE_DEPRECATED(5.8, "LipzipTracker is deprecated. Use LipzipTrackerModel instead.")
		TSharedPtr<UE::NNE::IModelInstanceGPU> LipzipTracker{};
		UE_DEPRECATED(5.8, "NasolabialNoseTracker is deprecated. Use NasolabialNoseTrackerModel instead.")
		TSharedPtr<UE::NNE::IModelInstanceGPU> NasolabialNoseTracker{};
		UE_DEPRECATED(5.8, "ChinTracker is deprecated. Use ChinTrackerModel instead.")
		TSharedPtr<UE::NNE::IModelInstanceGPU> ChinTracker{};
		UE_DEPRECATED(5.8, "TeethTracker is deprecated. Use TeethTrackerModel instead.")
		TSharedPtr<UE::NNE::IModelInstanceGPU> TeethTracker{};
		UE_DEPRECATED(5.8, "LipsNasoNoseTeethTracker is deprecated. Use LipsNasoNoseTeethTrackerModel instead.")
		TSharedPtr<UE::NNE::IModelInstanceGPU> LipsNasoNoseTeethTracker{};
		UE_DEPRECATED(5.8, "TeethConfidenceTracker is deprecated. Use TeethConfidenceTrackerModel instead.")
		TSharedPtr<UE::NNE::IModelInstanceGPU> TeethConfidenceTracker{};

		TSharedPtr<UE::NNE::IModelInstanceRunSync> FaceTrackerModel{};
		TSharedPtr<UE::NNE::IModelInstanceRunSync> FaceDetectorModel{};
		TSharedPtr<UE::NNE::IModelInstanceRunSync> EyebrowTrackerModel{};
		TSharedPtr<UE::NNE::IModelInstanceRunSync> EyeTrackerModel{};
		TSharedPtr<UE::NNE::IModelInstanceRunSync> LipsTrackerModel{};
		TSharedPtr<UE::NNE::IModelInstanceRunSync> LipzipTrackerModel{};
		TSharedPtr<UE::NNE::IModelInstanceRunSync> NasolabialNoseTrackerModel{};
		TSharedPtr<UE::NNE::IModelInstanceRunSync> ChinTrackerModel{};
		TSharedPtr<UE::NNE::IModelInstanceRunSync> TeethTrackerModel{};
		TSharedPtr<UE::NNE::IModelInstanceRunSync> LipsNasoNoseTeethTrackerModel{};
		TSharedPtr<UE::NNE::IModelInstanceRunSync> TeethConfidenceTrackerModel{};

		TArray<TArray<float>> FaceTrackerOutputData;
		TArray<TArray<float>> FaceDetectorOutputData;
		TArray<TArray<float>> EyebrowTrackerOutputData;
		TArray<TArray<float>> EyeTrackerOutputData;
		TArray<TArray<float>> LipsTrackerOutputData;
		TArray<TArray<float>> LipzipTrackerOutputData;
		TArray<TArray<float>> NasolabialNoseTrackerOutputData;
		TArray<TArray<float>> ChinTrackerOutputData;
		TArray<TArray<float>> TeethTrackerOutputData;
		TArray<TArray<float>> LipsNasoNoseTeethTrackerOutputData;
		TArray<TArray<float>> TeethConfidenceTrackerOutputData;

		FString NNEBackend;
		UE_API FString GetNNEBackend() const;

		FString ErrorMessage{ TEXT("Not initialized.") };
		EErrorCode ErrorCode{};

		bool bIsInitialized{};
		bool bIsFaceDetected{};

		UE_DEPRECATED(5.8, "NNEModels is deprecated. Use NNERunSyncModels instead.")
		TArray<TSharedPtr<UE::NNE::IModelInstanceGPU>> NNEModels = { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
			nullptr };

		TArray<TSharedPtr<UE::NNE::IModelInstanceRunSync>> NNERunSyncModels = { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
			nullptr, nullptr };

		// To make right part of eye/eyebrow to "left-looking" to make an input for partwise tracker.
		const bool bImageFlipPart[EFacePart::Num] = { true, false, true, false, false, false, false, false, false, false, false };

		// for separating and merging left/right part
		const bool bCombineDataPart[EFacePart::Num] = { false, true, false, true, false, false, false, false, false, false, false };

		// if the output of the model is the score rather than points, it doesn't need to be translated to resolution
		const bool bIsScore[EFacePart::Num] = { false, false, false, false, false, false, false, false, false, false, true };

		TArray<bool> ProcessPart;

		const float FaceScoreThreshold = 0.5f;
		const int InvalidMarker = -1;
		Matrix23f LastTransform;

		const TMap<FString, FInterval> CurveLipMap = { { FString(TEXT("crv_lip_upper_outer_r")), { 24, 0 } },
			{ FString(TEXT("crv_lip_philtrum_r")), { 31, 24 } }, { FString(TEXT("crv_lip_philtrum_l")), { 31, 38 } },
			{ FString(TEXT("crv_lip_upper_outer_l")), { 38, 62 } }, { FString(TEXT("crv_lip_lower_outer_l")), { 90, 62 } },
			{ FString(TEXT("crv_lip_lower_outer_r")), { 90, 117, { 0 } } }, //{0} is additional discrete index
			{ FString(TEXT("crv_lip_upper_inner_r")), { 142, 118, { 0 } } }, { FString(TEXT("crv_lip_upper_inner_l")), { 142, 166, { 62 } } },
			{ FString(TEXT("crv_lip_lower_inner_l")), { 191, 167, { 62 } } }, { FString(TEXT("crv_lip_lower_inner_r")), { 191, 215, { 0 } } } };

		const TMap<FString, int32> LandmarkLipMap = { { FString(TEXT("pt_lip_lower_inner_m")), 191 }, { FString(TEXT("pt_lip_lower_outer_m")), 90 },
			{ FString(TEXT("pt_lip_philtrum_r")), 24 }, { FString(TEXT("pt_lip_philtrum_l")), 38 }, { FString(TEXT("pt_lip_upper_inner_m")), 142 },
			{ FString(TEXT("pt_lip_upper_outer_m")), 31 }, { FString(TEXT("pt_mouth_corner_r")), 0 }, { FString(TEXT("pt_mouth_corner_l")), 62 } };

		const TMap<FString, FInterval> CurveNasolabMap = { { FString(TEXT("crv_nasolabial_r")), { 0, 24 } },
			{ FString(TEXT("crv_nasolabial_l")), { 25, 49 } } };

		const TMap<FString, int32> LandmarkNasolabMap = { { FString(TEXT("pt_naso_upper_r")), 0 }, { FString(TEXT("pt_naso_lower_r")), 24 },
			{ FString(TEXT("pt_naso_upper_l")), 25 }, { FString(TEXT("pt_naso_lower_l")), 49 } };

		const TMap<FString, FInterval> CurveNoseMap = { { FString(TEXT("crv_nose_r")), { 24, 0 } }, { FString(TEXT("crv_nose_l")), { 24, 48 } } };

		const TMap<FString, int32> LandmarkNoseMap = { { FString(TEXT("pt_nose_r")), 0 }, { FString(TEXT("pt_nose_m")), 24 },
			{ FString(TEXT("pt_nose_l")), 48 } };

		const TMap<FString, FInterval> CurveChinMap = { { FString(TEXT("crv_chin_r")), { 24, 0 } }, { FString(TEXT("crv_chin_l")), { 24, 48 } } };

		const TMap<FString, int32> LandmarkChinMap = { { FString(TEXT("pt_chin_r")), 0 }, { FString(TEXT("pt_chin_m")), 24 },
			{ FString(TEXT("pt_chin_l")), 48 } };

		const TMap<FString, FInterval> CurveLipzipMap = {};

		const TMap<FString, int32> LandmarkLipzipMap = { { FString(TEXT("pt_right_contact")), 0 }, { FString(TEXT("pt_left_contact")), 1 } };

		const TMap<FString, FInterval> CurveTeethMap = {};

		const TMap<FString, int32> LandmarkTeethMap = { { FString(TEXT("pt_tooth_upper")), 0 }, { FString(TEXT("pt_tooth_lower")), 1 },
			{ FString(TEXT("pt_tooth_upper_2")), 2 }, { FString(TEXT("pt_tooth_lower_2")), 3 } };

		const TMap<FString, FInterval> CurveEyeIrisMap = { { FString(TEXT("crv_eyelid_upper_r")), { 19, 0 } },
			{ FString(TEXT("crv_eyelid_lower_r")), { 19, 37, { 0 } } }, { FString(TEXT("crv_iris_r")), { 63, 38 } },
			{ FString(TEXT("crv_eyelid_upper_l")), { 83, 64 } }, { FString(TEXT("crv_eyelid_lower_l")), { 83, 101, { 64 } } },
			{ FString(TEXT("crv_iris_l")), { 127, 102 } } };

		const TMap<FString, int32> LandmarkEyeIrisMap = { { FString(TEXT("pt_eye_corner_inner_r")), 19 }, { FString(TEXT("pt_eye_corner_inner_l")), 83 },
			{ FString(TEXT("pt_eye_corner_outer_r")), 0 }, { FString(TEXT("pt_eye_corner_outer_l")), 64 }, { FString(TEXT("pt_iris_top_r")), 38 },
			{ FString(TEXT("pt_iris_top_l")), 102 } };

		const TMap<FString, FInterval> CurveBrowMap = { { FString(TEXT("crv_brow_upper_r")), { 24, 0 } },
			{ FString(TEXT("crv_brow_lower_r")), { 29, 47, { 0 } } }, { FString(TEXT("crv_brow_intermediate_r")), { 24, 29 } },
			{ FString(TEXT("crv_brow_intermediate_l")), { 72, 77 } }, { FString(TEXT("crv_brow_upper_l")), { 72, 48 } },
			{ FString(TEXT("crv_brow_lower_l")), { 77, 95, { 48 } } } };

		const TMap<FString, int32> LandmarkBrowMap = { { FString(TEXT("pt_brow_inner_r")), 24 }, { FString(TEXT("pt_brow_inner_l")), 72 },
			{ FString(TEXT("pt_brow_intermediate_r")), 29 }, { FString(TEXT("pt_brow_intermediate_l")), 77 }, { FString(TEXT("pt_brow_outer_r")), 0 },
			{ FString(TEXT("pt_brow_outer_l")), 48 } };

		const TMap<FString, FInterval> CurveSparseTrackerMap = { { FString(TEXT("crv_sparse_chin_r")), { 8, 0 } },
			{ FString(TEXT("crv_sparse_chin_l")), { 8, 16 } }, { FString(TEXT("crv_sparse_brow_upper_r")), { 25, 17 } },
			{ FString(TEXT("crv_sparse_brow_lower_r")), { 26, 33, { 17 } } }, { FString(TEXT("crv_sparse_brow_intermediate_r")), { 25, 26 } },
			{ FString(TEXT("crv_sparse_brow_upper_l")), { 42, 34 } }, { FString(TEXT("crv_sparse_brow_lower_l")), { 43, 50, { 34 } } },
			{ FString(TEXT("crv_sparse_brow_intermediate_l")), { 42, 43 } }, { FString(TEXT("crv_sparse_lip_upper_outer_r")), { 100, 94 } },
			{ FString(TEXT("crv_sparse_lip_upper_outer_l")), { 100, 106 } }, { FString(TEXT("crv_sparse_lip_upper_inner_r")), { 121, 118, { 94 } } },
			{ FString(TEXT("crv_sparse_lip_upper_inner_l")), { 121, 124, { 106 } } }, { FString(TEXT("crv_sparse_lip_lower_outer_r")), { 112, 117, { 94 } } },
			{ FString(TEXT("crv_sparse_lip_lower_outer_l")), { 112, 106 } }, { FString(TEXT("crv_sparse_lip_lower_inner_r")), { 128, 131, { 94 } } },
			{ FString(TEXT("crv_sparse_lip_lower_inner_l")), { 128, 125, { 106 } } }, { FString(TEXT("crv_sparse_nasolabial_r")), { 154, 151, { 59 } } },
			{ FString(TEXT("crv_sparse_nasolabial_l")), { 158, 155, { 65 } } }, { FString(TEXT("crv_sparse_nose_r")), { 55, 62 } },
			{ FString(TEXT("crv_sparse_nose_l")), { 69, 62 } }, { FString(TEXT("crv_sparse_nose_m")), { 51, 54, { 62 } } },
			{ FString(TEXT("crv_sparse_eyelid_upper_r")), { 76, 70 } }, { FString(TEXT("crv_sparse_eyelid_lower_r")), { 76, 81, { 70 } } },
			{ FString(TEXT("crv_sparse_iris_r")), { 133, 140 } }, { FString(TEXT("crv_sparse_eyelid_upper_l")), { 88, 82 } },
			{ FString(TEXT("crv_sparse_eyelid_lower_l")), { 88, 93, { 82 } } }, { FString(TEXT("crv_sparse_iris_l")), { 142, 149 } }

		};

		const TMap<FString, int32> LandmarkSparseTrackerMap = { { FString(TEXT("pt_sparse_chin_r")), 0 }, { FString(TEXT("pt_sparse_chin_m")), 8 },
			{ FString(TEXT("pt_sparse_chin_l")), 16 }, { FString(TEXT("pt_sparse_brow_inner_r")), 25 }, { FString(TEXT("pt_sparse_brow_inner_l")), 42 },
			{ FString(TEXT("pt_sparse_brow_intermediate_r")), 26 }, { FString(TEXT("pt_sparse_brow_intermediate_l")), 43 },
			{ FString(TEXT("pt_sparse_brow_outer_r")), 17 }, { FString(TEXT("pt_sparse_brow_outer_l")), 34 },
			{ FString(TEXT("pt_sparse_eye_corner_inner_r")), 76 }, { FString(TEXT("pt_sparse_eye_corner_inner_l")), 88 },
			{ FString(TEXT("pt_sparse_eye_corner_outer_r")), 70 }, { FString(TEXT("pt_sparse_eye_corner_outer_l")), 82 },
			{ FString(TEXT("pt_sparse_pupil_r")), 141 }, { FString(TEXT("pt_sparse_pupil_l")), 150 }, { FString(TEXT("pt_sparse_nose_upper_m")), 51 },
			{ FString(TEXT("pt_sparse_nose_lower_m")), 62 }, { FString(TEXT("pt_sparse_naso_upper_r")), 59 }, { FString(TEXT("pt_sparse_naso_lower_r")), 154 },
			{ FString(TEXT("pt_sparse_naso_upper_l")), 65 }, { FString(TEXT("pt_sparse_naso_lower_l")), 158 },
			{ FString(TEXT("pt_sparse_lip_lower_inner_m")), 128 }, { FString(TEXT("pt_sparse_lip_lower_outer_m")), 112 },
			{ FString(TEXT("pt_sparse_lip_upper_inner_m")), 121 }, { FString(TEXT("pt_sparse_lip_upper_outer_m")), 100 },
			{ FString(TEXT("pt_sparse_mouth_corner_r")), 94 }, { FString(TEXT("pt_sparse_mouth_corner_l")), 106 },
			{ FString(TEXT("pt_sparse_mouth_tongue_m")), 132 } };

		const TMap<ETrackerType, FString> TrackerNames = {
			{ ETrackerType::FaceTracker, TEXT("FaceTracker") },
			{ ETrackerType::FaceDetector, TEXT("FaceDetector") },
			{ ETrackerType::EyebrowTracker, TEXT("EyebrowTracker") },
			{ ETrackerType::EyeTracker, TEXT("EyeTracker") },
			{ ETrackerType::LipsTracker, TEXT("LipsTracker") },
			{ ETrackerType::LipzipTracker, TEXT("LipzipTracker") },
			{ ETrackerType::NasoLabialTracker, TEXT("NasoLabialTracker") },
			{ ETrackerType::ChinTracker, TEXT("ChinTracker") },
			{ ETrackerType::TeethTracker, TEXT("TeethTracker") },
			{ ETrackerType::LipsNasoNoseTeethTracker, TEXT("LipsNasoNoseTeethTracker") },
			{ ETrackerType::TeethConfidenceTracker, TEXT("FaceTeethConfidenceTracker") },
		};
	};

}

#undef UE_API
