// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MHTechHyprsenseNodeBase.h"

#include "Async/ParallelFor.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MetaHumanTrace.h"
#include "RenderGraphBuilder.h"

#define LOCTEXT_NAMESPACE "MetaHuman"

DEFINE_LOG_CATEGORY_STATIC(LogMHTechHyprsenseNodeBase, Verbose, All);

// Macros for handling back-compatibility of GPU models

#define UE_MHTECH_EFFECTIVE_TRACKER(TRACKER)                                                                                                                             \
	PRAGMA_DISABLE_DEPRECATION_WARNINGS                                                                                                                        \
	TSharedPtr<IModelInstanceRunSync> Effective##TRACKER = TRACKER.IsValid() ? TRACKER : TRACKER##Model;                                                       \
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

#define UE_MHTECH_EFFECTIVE_NNE_MODEL(INDEX)                                                                                                                             \
	PRAGMA_DISABLE_DEPRECATION_WARNINGS                                                                                                                        \
	TSharedPtr<IModelInstanceRunSync> EffectiveNNEModel = (NNEModels[INDEX] && NNEModels[INDEX].IsValid()) ? NNEModels[INDEX] : NNERunSyncModels[INDEX];       \
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

namespace UE::MetaHuman::Pipeline
{
	FMHTechHyprsenseNodeBase::FMHTechHyprsenseNodeBase(const FString& InTypeName, const FString& InName) : FNode(InTypeName, InName)
	{
	}

	void FMHTechHyprsenseNodeBase::AddContourToOutput(const TArray<float>& InPoints, const TArray<float>& InConfidences,
		const TMap<FString, FInterval>& InCurveMap, const TMap<FString, int32>& InLandmarkMap, FFrameTrackingContourData& OutResult)
	{
		MHA_CPUPROFILER_EVENT_SCOPE(FMHTechHyprsenseNodeBase::AddContourToOutput);

		if (!InPoints.IsEmpty())
		{
			for (const TPair<FString, FInterval>& Curve : InCurveMap)
			{
				int32 Size = FMath::Abs(Curve.Value.End - Curve.Value.Start) + 1 + Curve.Value.AdditionalIndices.Num();
				FTrackingContour Contour;
				Contour.DensePoints.SetNum(Size);
				Contour.DensePointsConfidence.SetNum(Size);

				int32 Step = Curve.Value.End > Curve.Value.Start ? 1 : -1;

				int32 K{};
				for (int32 I = Curve.Value.Start; Step > 0 ? I <= Curve.Value.End : I >= Curve.Value.End; I += Step, ++K)
				{
					Contour.DensePoints[K].X = InPoints[2 * I];
					Contour.DensePoints[K].Y = InPoints[2 * I + 1];
					Contour.DensePointsConfidence[K] = InConfidences[I];
				}
				for (int32 I = 0; I < Curve.Value.AdditionalIndices.Num(); ++I, ++K)
				{
					const int32 Index = Curve.Value.AdditionalIndices[I];
					Contour.DensePoints[K].X = InPoints[2 * Index];
					Contour.DensePoints[K].Y = InPoints[2 * Index + 1];
					Contour.DensePointsConfidence[K] = InConfidences[Index];
				}
				OutResult.TrackingContours.Add(Curve.Key, Contour);
			}

			for (const TPair<FString, int32>& Landmark : InLandmarkMap)
			{
				FTrackingContour Contour;
				Contour.DensePoints.SetNum(1);
				Contour.DensePointsConfidence.SetNum(1);
				Contour.DensePoints[0].X = InPoints[2 * Landmark.Value];
				Contour.DensePoints[0].Y = InPoints[2 * Landmark.Value + 1];
				Contour.DensePointsConfidence[0] = InConfidences[Landmark.Value];

				OutResult.TrackingContours.Add(Landmark.Key, Contour);
			}
		}
	}

	bool FMHTechHyprsenseNodeBase::CheckTrackers(const TMap<ETrackerType, UE::NNE::FTensorShape>& InputValidationMap,
		const TMap<ETrackerType, TArray<UE::NNE::FTensorShape>>& OutputValidationMap,
		const TMap<TSharedPtr<UE::NNE::IModelInstanceRunSync>, ETrackerType>& TrackerTypeMap)
	{
		// TODO not that this function may be costly to call. It is currently only called in SetTrackers() but we may want to re-organize the code slightly if it is to
		// be called separately
		using namespace UE::NNE;

		// first check if any of the trackers are custom trackers in input size and check validity
		const TMap<ETrackerType, TArray<EFacePart>> InputSizeMap = { { ETrackerType::EyebrowTracker, { RightEyeBrow, LeftEyeBrow } },
			{ ETrackerType::EyeTracker, { RightEye, LeftEye } }, { ETrackerType::LipsTracker, { Lips } }, { ETrackerType::LipzipTracker, { Lipzip } },
			{ ETrackerType::NasoLabialTracker, { NasolabialNose } }, { ETrackerType::ChinTracker, { Chin } }, { ETrackerType::TeethTracker, { Teeth } },
			{ ETrackerType::LipsNasoNoseTeethTracker, { LipsNasoNoseTeeth } }, { ETrackerType::TeethConfidenceTracker, { TeethConfidence } } };

		// inputs may be different if a custom tracker has been trained, but outputs remain the same
		TMap<ETrackerType, UE::NNE::FTensorShape> NewInputValidationMap;

		for (TPair<TSharedPtr<UE::NNE::IModelInstanceRunSync>, ETrackerType> Tuple : TrackerTypeMap)
		{
			TSharedPtr<IModelInstanceRunSync>& Model = Tuple.Key;
			FTensorShape ModelInputInfo = InputValidationMap[Tuple.Value];
			FString TrackerName = TrackerNames[Tuple.Value];

			if (!Model.IsValid())
			{
				ErrorCode = EErrorCode::InvalidTracker;
				ErrorMessage = TrackerName + TEXT(" is invalid.");
				return false;
			}

			TConstArrayView<FTensorDesc> InputTensorDesc = Model->GetInputTensorDescs();
			if (InputTensorDesc.Num() == 1)
			{
				FSymbolicTensorShape TensorShape = InputTensorDesc[0].GetShape();
				TConstArrayView<int32> ShapeData = TensorShape.GetData();
				if (ShapeData.Num() == 4)
				{
					TConstArrayView<uint32> OrigShapeData = ModelInputInfo.GetData();
					if (ShapeData[0] != static_cast<int32>(OrigShapeData[0]) || ShapeData[1] != static_cast<int32>(OrigShapeData[1]))
					{
						ErrorCode = EErrorCode::InvalidTracker;
						ErrorMessage = TrackerName + TEXT(" tracker input batch and channel dimensions do not match the expected shape.");
						return false;
					}
					if (ShapeData[2] <= 0 || ShapeData[3] <= 0)
					{
						ErrorCode = EErrorCode::InvalidTracker;
						ErrorMessage = TrackerName + TEXT(" tracker requires positive input image dimensions.");
						return false;
					}
					bool bFlag = false;
					for (int32 I = 0; I < ShapeData.Num(); I++)
					{
						if (ShapeData[I] != OrigShapeData[I])
						{
							bFlag = true;
						}
					}
					if (bFlag)
					{
						// check that the input data size is the same for x and y
						if (ShapeData[2] != ShapeData[3])
						{
							ErrorCode = EErrorCode::InvalidTracker;
							ErrorMessage = TrackerName + TEXT(" tracker expects a non-square input image which is not allowed.");
							return false;
						}
						UE_LOGF(LogMHTechHyprsenseNodeBase, Warning, "%ls",
							*FString::Printf(
								TEXT("Using custom tracker model of input resolution %d x %d for part: %s"), ShapeData[2], ShapeData[3], *TrackerName));
					}

					FTensorShape NewTensorShape =
						FTensorShape::Make({ (unsigned int)ShapeData[0], (unsigned int)ShapeData[1], (unsigned int)ShapeData[2], (unsigned int)ShapeData[3] });
					NewTensorShape.MakeFromSymbolic(TensorShape);
					NewInputValidationMap.Add(Tuple.Value, NewTensorShape);

					if (Tuple.Value == ETrackerType::FaceDetector)
					{
						DetectorInputSizeX = ShapeData[2];
						DetectorInputSizeY = ShapeData[3];
					}
					else if (Tuple.Value == ETrackerType::FaceTracker)
					{
						TrackerInputSizeX = ShapeData[2];
						TrackerInputSizeY = ShapeData[3];
					}
					else
					{
						const TArray<EFacePart>* Parts = InputSizeMap.Find(Tuple.Value);
						if (!Parts)
						{
							ErrorCode = EErrorCode::InvalidTracker;
							ErrorMessage = TrackerName + TEXT(" has no input-size mapping.");
							return false;
						}
						for (int32 I : *Parts)
						{
							TrackerPartInputSizeX[I] = ShapeData[2];
							TrackerPartInputSizeY[I] = ShapeData[3];
						}
					}
				}
				else
				{
					ErrorCode = EErrorCode::InvalidTracker;
					ErrorMessage = TrackerName + TEXT(" tracker expects a single input with shape data of length 4.");
					return false;
				}
			}
			else
			{
				ErrorCode = EErrorCode::InvalidTracker;
				ErrorMessage = TrackerName + TEXT(" tracker expects a single input.");
				return false;
			}

			// check the output tensor sizes
			TConstArrayView<FTensorDesc> OutputTensorDesc = Model->GetOutputTensorDescs();
			const TArray<FTensorShape>* Shapes = OutputValidationMap.Find(Tuple.Value);
			check(Shapes != nullptr);
			if (OutputTensorDesc.Num() == Shapes->Num())
			{
				// The face detector may have any of the supported anchor counts, which is read from the first (scores) output.
				// Both detector outputs must then match that count.
				const bool bIsFaceDetector = (Tuple.Value == ETrackerType::FaceDetector);
				int32 DetectorCount = SupportedDetectorOutputCounts[0];
				if (bIsFaceDetector && OutputTensorDesc.Num() > 0)
				{
					TConstArrayView<int32> ScoresShapeData = OutputTensorDesc[0].GetShape().GetData();
					if (ScoresShapeData.Num() == 3)
					{
						for (const int32 SupportedCount : SupportedDetectorOutputCounts)
						{
							if (ScoresShapeData[1] == SupportedCount)
							{
								DetectorCount = SupportedCount;
								break;
							}
						}
					}
				}

				for (int32 ShapeInd = 0; ShapeInd < Shapes->Num(); ++ShapeInd)
				{
					TConstArrayView<uint32> ShapeDataExpected = (*Shapes)[static_cast<uint32>(ShapeInd)].GetData();
					FSymbolicTensorShape TensorShape = OutputTensorDesc[ShapeInd].GetShape();
					TConstArrayView<int32> ShapeData = TensorShape.GetData();

					if (TensorShape.Rank() == 0) // we represent scalars by an empty array
					{
						if (!ShapeDataExpected.IsEmpty())
						{
							ErrorCode = EErrorCode::InvalidTracker;
							ErrorMessage = TrackerName + TEXT(" tracker number of outputs is incorrect");
							return false;
						}
					}
					else
					{

						if (ShapeData.Num() == ShapeDataExpected.Num())
						{
							for (int32 ShapeDataInd = 0; ShapeDataInd < ShapeData.Num(); ++ShapeDataInd)
							{
								int32 ExpectedValue = static_cast<int32>(ShapeDataExpected[ShapeDataInd]);
								if (bIsFaceDetector && ShapeDataInd == 1)
								{
									ExpectedValue = DetectorCount;
								}

								if (ExpectedValue != ShapeData[ShapeDataInd])
								{
									ErrorCode = EErrorCode::InvalidTracker;
									ErrorMessage = TrackerName + TEXT(" tracker number of outputs is incorrect");
									return false;
								}
							}
						}
						else
						{
							ErrorCode = EErrorCode::InvalidTracker;
							ErrorMessage = TrackerName + TEXT(" tracker number of outputs is incorrect");
							return false;
						}
					}
				}
			}
			else
			{
				ErrorCode = EErrorCode::InvalidTracker;
				ErrorMessage = TrackerName + TEXT(" tracker number of outputs is incorrect");
				return false;
			}
		}

		bIsInitialized = false;
		for (TPair<TSharedPtr<UE::NNE::IModelInstanceRunSync>, ETrackerType> Tuple : TrackerTypeMap)
		{
			FString TrackerName = TrackerNames[Tuple.Value];
			TSharedPtr<IModelInstanceRunSync>& Model = Tuple.Key;
			FTensorShape ModelInfo = NewInputValidationMap[Tuple.Value];
			if (!Model.IsValid())
			{
				ErrorCode = EErrorCode::InvalidTracker;
				ErrorMessage = TrackerName + " is invalid";
				return false;
			}
			if (Model->SetInputTensorShapes({ ModelInfo }) != IModelInstanceRunSync::ESetInputTensorShapesStatus::Ok)
			{
				ErrorCode = EErrorCode::InvalidTracker;
				ErrorMessage = TrackerName + " is invalid";
				return false;
			}
		}
		bIsInitialized = true;
		return true;
	}

	bool FMHTechHyprsenseNodeBase::ProcessLandmarks(const FUEImageDataType& Input, bool bIsRealtime,
		TArray<FMHTechHyprsenseNodeBase::FPartPoints>& OutDenseTrackerPointsPerModelInversed,
		FMHTechHyprsenseNodeBase::FPartPoints& OutSparseTrackerPointsInversed, bool bInRunSparseTrackerOnly)
	{
		using namespace UE::NNE;

		const ETrackerType FacePartTrackerTypes[EFacePart::Num] = {
			ETrackerType::EyebrowTracker, ETrackerType::EyebrowTracker, ETrackerType::EyeTracker, ETrackerType::EyeTracker,
			ETrackerType::LipsTracker, ETrackerType::LipzipTracker, ETrackerType::NasoLabialTracker, ETrackerType::ChinTracker,
			ETrackerType::TeethTracker, ETrackerType::LipsNasoNoseTeethTracker, ETrackerType::TeethConfidenceTracker
		};

		bool bIsFaceTracked = true;
		TArray<float> DetectorInputArray;
		const uint8* OrgImg = Input.Data.GetData();

		OutDenseTrackerPointsPerModelInversed.Empty();

		// if face is not detected in previous frame, we need to run face detector to find the face box
		if (!bIsFaceDetected)
		{
			Bbox FullBox = { 0, 0, 1.f, 1.f };
			Matrix23f iTransform = GetTransformFromBbox(FullBox, Input.Width, Input.Height, DetectorInputSizeX, 0.0f, false, PartType::FaceDetector);

			// resize image for detector input size
			DetectorInputArray = WarpAffineBilinear(OrgImg, Input.Width, Input.Height, iTransform, DetectorInputSizeX, DetectorInputSizeY, true);

			// Output
			int32 OutSize = SupportedDetectorOutputCounts[0];
			TArray<float, TAlignedHeapAllocator<64>> Scores{}, Boxes{};

			UE_MHTECH_EFFECTIVE_TRACKER(FaceDetector);
			if (EffectiveFaceDetector.IsValid())
			{
				// The anchor count is read from the model; CheckTrackers has already rejected unsupported counts.
				TConstArrayView<FTensorDesc> DetectorOutputDescs = EffectiveFaceDetector->GetOutputTensorDescs();
				if (DetectorOutputDescs.Num() > 0)
				{
					TConstArrayView<int32> ScoresShapeData = DetectorOutputDescs[0].GetShape().GetData();
					if (ScoresShapeData.Num() == 3)
					{
						OutSize = ScoresShapeData[1];
					}
				}

				Scores.SetNumUninitialized(1 * OutSize * 2);
				Boxes.SetNumUninitialized(1 * OutSize * 4);
				TArray<FTensorBindingCPU> Inputs = { { (void*)DetectorInputArray.GetData(), DetectorInputArray.Num() * sizeof(float) } };
				TArray<FTensorBindingCPU> Outputs = { { (void*)Scores.GetData(), Scores.Num() * sizeof(float) },
					{ (void*)Boxes.GetData(), Boxes.Num() * sizeof(float) } };
				if (EffectiveFaceDetector->RunSync(Inputs, Outputs) != IModelInstanceRunSync::ERunSyncStatus::Ok)
				{
					ErrorCode = EErrorCode::FailedToTrack;
					ErrorMessage = TEXT("Failed to run Face Detector model");
					return false;
				}
			}
			else
			{
				ErrorCode = EErrorCode::InvalidTracker;
				ErrorMessage = TEXT("Face Detector model is invalid");
				return false;
			}

			const float IouThreshold = 0.45f;
			const float ProbThreshold = 0.3f;
			const int32 TopK = 20;

			// calculate the most accurate face by score
			TArray<Bbox> ResultBoxes = HardNMS(Scores, Boxes, IouThreshold, ProbThreshold, OutSize, TopK);
			if (ResultBoxes.IsEmpty())
			{
				bIsFaceTracked = false;
				bIsFaceDetected = false;
			}
			else
			{
				// face detected
				LastTransform = GetTransformFromBbox(ResultBoxes[0], Input.Width, Input.Height, TrackerInputSizeX, 0.0f, false, PartType::SparseTracker);
				bIsFaceDetected = true;
			}
		}

		TArray<float>& OutputArrayInversed = OutSparseTrackerPointsInversed.Points;
		TArray<FPartPoints> OutputArrayPartInversed;
		OutputArrayInversed.Empty();
		OutputArrayPartInversed.SetNum(EFacePart::Num);
		OutDenseTrackerPointsPerModelInversed.SetNum(EFacePart::Num);

		// detector found a face already or face is still tracked from last frame
		if (bIsFaceTracked)
		{
			// resize original image to face tracker input size
			TArray<float, TAlignedHeapAllocator<64>> ResizedNNInput =
				WarpAffineBilinear(OrgImg, Input.Width, Input.Height, LastTransform, TrackerInputSizeX, TrackerInputSizeY, false);

			const int32 Landmarks = 131;
			TArray<float> OutputArrayCropped{}, Score{};

			UE_MHTECH_EFFECTIVE_TRACKER(FaceTracker);
			if (EffectiveFaceTracker.IsValid())
			{
				MHA_CPUPROFILER_EVENT_SCOPE(FMHTechHyprsenseNodeBase::FaceTracker_Run);

				OutputArrayCropped.SetNumUninitialized(1 * Landmarks * 2);
				Score.SetNumUninitialized(1);

				TArray<FTensorBindingCPU> Inputs = { { (void*)ResizedNNInput.GetData(), ResizedNNInput.Num() * sizeof(float) } };
				TArray<FTensorBindingCPU> Outputs = { { (void*)OutputArrayCropped.GetData(), OutputArrayCropped.Num() * sizeof(float) },
					{ (void*)Score.GetData(), Score.Num() * sizeof(float) } };

				if (EffectiveFaceTracker->RunSync(Inputs, Outputs) != IModelInstanceRunSync::ERunSyncStatus::Ok)
				{
					ErrorCode = EErrorCode::FailedToTrack;
					ErrorMessage = TEXT("Failed to run Face Tracker model");
					return false;
				}
			}
			else
			{
				ErrorCode = EErrorCode::InvalidTracker;
				ErrorMessage = TEXT("Face Tracker model is invalid");
				return false;
			}

			// if there's no output from face tracker or face tracking score is too low, it means face is lost
			if (OutputArrayCropped.IsEmpty() || Score[0] < FaceScoreThreshold)
			{
				bIsFaceDetected = false;
			}
			else
			{
				// make 159 number of landmarks from 131 number of landmarks with interpolation
				OutputArrayCropped = GetLandmark131to159(OutputArrayCropped);

				// make inverse transform from cropped image(for face tracker input) coordinate to full/original image coordinate
				OutputArrayInversed = GetInversedPoints(OutputArrayCropped.GetData(), OutputArrayCropped.Num(), LastTransform);
				float Rotation = GetRotationToUpright(OutputArrayInversed);

				// save transform (to crop the face for next frame) based on current landmarks
				LastTransform =
					GetTransformFromLandmarkPart(Input.Width, Input.Height, TrackerInputSizeX, OutputArrayInversed, Rotation, false, PartType::SparseTracker);

				if (!bInRunSparseTrackerOnly)
				{
					TArray<TArray<float>> ResizedNNInputPart;
					alignas(64) TArray<Matrix23f> TransformPart;

					ResizedNNInputPart.SetNum(EFacePart::Num);
					TransformPart.SetNum(EFacePart::Num);

					// Either side requests the shared batch, which runs only from its left-side model slot.
					TArray<bool> ProcessModel = ProcessPart;
					ProcessModel[LeftEyeBrow] = ProcessPart[RightEyeBrow] || ProcessPart[LeftEyeBrow];
					ProcessModel[RightEyeBrow] = false;
					ProcessModel[LeftEye] = ProcessPart[RightEye] || ProcessPart[LeftEye];
					ProcessModel[RightEye] = false;

					// check once if models are valid
					for (int32 I = 0; I < EFacePart::Num; ++I)
					{
						if (ProcessModel[I])
						{
							UE_MHTECH_EFFECTIVE_NNE_MODEL(I);
							if (!EffectiveNNEModel.IsValid())
							{
								ErrorCode = EErrorCode::InvalidTracker;
								ErrorMessage = TrackerNames[FacePartTrackerTypes[I]] + TEXT(" is invalid");
								return false;
							}
						}
					}

					auto ProcessParts = [this, &Input, &OutputArrayInversed, &Rotation, &bIsRealtime, &TransformPart, &ResizedNNInputPart, &OrgImg,
											&OutputArrayPartInversed,
											&OutDenseTrackerPointsPerModelInversed](const int32 InModelIndex, const TArray<int32>& InModels) -> bool
					{
						ParallelFor(InModels.Num(),
							[this, &InModels, &Input, &OutputArrayInversed, &Rotation, &bIsRealtime, &TransformPart, &ResizedNNInputPart, &OrgImg](
								int32 InModelArrayIndex)
							{
								const int32 ModelIndex = InModels[InModelArrayIndex];
								const int32 InputX = TrackerPartInputSizeX[ModelIndex];
								const int32 InputY = TrackerPartInputSizeY[ModelIndex];

								// get bounding box from landmarks and get transform out of the bounding box with flip(for right eye+iris, eyebrow to make it "left-looking"
								TransformPart[ModelIndex] = GetTransformFromLandmarkFacePart(Input.Width, Input.Height, InputX, OutputArrayInversed,
									static_cast<FMHTechHyprsenseNodeBase::EFacePart>(ModelIndex), Rotation, bImageFlipPart[ModelIndex], bIsRealtime);

								// crop image and prepare input to inject to each partwise tracker
								ResizedNNInputPart[ModelIndex] =
									WarpAffineBilinear(OrgImg, Input.Width, Input.Height, TransformPart[ModelIndex], InputX, InputY, false);
							});

						int32 PointCount = 0;
						for (int32 ModelIndex : InModels)
						{
							PointCount += ResizedNNInputPart[ModelIndex].Num();
						}

						TArray<float> NNInput;
						NNInput.Reserve(PointCount);

						for (int32 ModelIndex : InModels)
						{
							NNInput += ResizedNNInputPart[ModelIndex];
						}

						TArray<FTensorBindingCPU> Inputs = { { (void*)NNInput.GetData(), NNInput.Num() * sizeof(float) } };

						UE_MHTECH_EFFECTIVE_NNE_MODEL(InModelIndex);
						TConstArrayView<FTensorDesc> OutputDescs = EffectiveNNEModel->GetOutputTensorDescs();
						TArray<TArray<float>> OutputArrays;
						TArray<FTensorBindingCPU> Outputs;

						OutputArrays.SetNum(OutputDescs.Num());
						Outputs.SetNum(OutputDescs.Num());
						for (int OutputIndex = 0; OutputIndex < OutputDescs.Num(); OutputIndex++)
						{
							int Volume = FTensorShape::MakeFromSymbolic(OutputDescs[OutputIndex].GetShape()).Volume();
							OutputArrays[OutputIndex].SetNumUninitialized(Volume > 0 ? Volume : 1);
							Outputs[OutputIndex] = { (void*)OutputArrays[OutputIndex].GetData(), OutputArrays[OutputIndex].Num() * sizeof(float) };
						}
						if (EffectiveNNEModel->RunSync(Inputs, Outputs) != IModelInstanceRunSync::ERunSyncStatus::Ok)
						{
							return false;
						}

						TArrayView<float> OutputArrayPart = OutputArrays[0];

						// size and offset will be different depends on the part (eye+iris, eyebrow != lips, Nasolabial)
						int32 Size = OutputArrayPart.Num();
						Size = (bCombineDataPart[InModelIndex]) ? Size / 2 : Size;
						const int32 Offset = (bCombineDataPart[InModelIndex]) ? Size : 0;

						// whether the output of the model is the points or scores
						if (bIsScore[InModelIndex])
						{
							OutputArrayPartInversed[InModelIndex].Points.SetNum(Size);
							FMemory::Memcpy(OutputArrayPartInversed[InModelIndex].Points.GetData(), OutputArrayPart.GetData() + Offset, Size * sizeof(float));
							OutDenseTrackerPointsPerModelInversed[InModelIndex].Points += OutputArrayPartInversed[InModelIndex].Points;
						}
						else
						{
							// for eye+iris or eyebrow part, output will be attached to hard-wire for refinement tracker (Right -> Left order)
							if (bCombineDataPart[InModelIndex])
							{
								OutputArrayPartInversed[InModelIndex - 1].Points =
									GetInversedPoints(OutputArrayPart.GetData(), Size, TransformPart[InModelIndex - 1]);
								OutDenseTrackerPointsPerModelInversed[InModelIndex].Points = OutputArrayPartInversed[InModelIndex - 1].Points;
							}

							OutputArrayPartInversed[InModelIndex].Points =
								GetInversedPoints(OutputArrayPart.GetData() + Offset, Size, TransformPart[InModelIndex]);
							OutDenseTrackerPointsPerModelInversed[InModelIndex].Points += OutputArrayPartInversed[InModelIndex].Points;
						}

						return true;
					};

					TArray<bool> ProcessedSuccessfully;
					TArray<FString> ErrorMessages;
					ProcessedSuccessfully.SetNum(ProcessModel.Num());
					ErrorMessages.SetNum(ProcessModel.Num());

					ParallelFor(EFacePart::Num,
						[this, &ProcessModel, &ProcessedSuccessfully, &ErrorMessages, &ProcessParts, &FacePartTrackerTypes](int32 InModelIdx)
						{
							if (ProcessModel[InModelIdx])
							{
								ProcessedSuccessfully[InModelIdx] = true;

								UE_MHTECH_EFFECTIVE_NNE_MODEL(InModelIdx);
								if (EffectiveNNEModel != nullptr) // discard threads so that modelIdx is only models not face parts
								{

									switch (InModelIdx) // basic omp parallel sections
									{
										case EFacePart::LeftEyeBrow:
										{
											ProcessedSuccessfully[InModelIdx] = ProcessParts(InModelIdx, { EFacePart::RightEyeBrow, EFacePart::LeftEyeBrow });
											break;
										}
										case EFacePart::LeftEye:
										{
											ProcessedSuccessfully[InModelIdx] = ProcessParts(InModelIdx, { EFacePart::RightEye, EFacePart::LeftEye });
											break;
										}
										default: // all other batchsize 1 models go here
										{
											ProcessedSuccessfully[InModelIdx] = ProcessParts(InModelIdx, { InModelIdx });
											break;
										}
									}
								}

								if (!ProcessedSuccessfully[InModelIdx])
								{
									const FString& Name = TrackerNames.FindChecked(FacePartTrackerTypes[InModelIdx]);
									ErrorMessages[InModelIdx] = Name + TEXT(" failed to track");
								}
							}
						});

					// check if any failure codes and set the error message(s) and return false
					ErrorMessage = FString{};
					bool bTrackingError = false;
					for (int32 ModelIndex = 0; ModelIndex < ProcessModel.Num(); ++ModelIndex)
					{
						if (ProcessModel[ModelIndex] && !ProcessedSuccessfully[ModelIndex])
						{
							ErrorCode = EErrorCode::FailedToTrack;
							bTrackingError = true;
							if (ErrorMessage.IsEmpty())
							{
								ErrorMessage = ErrorMessages[ModelIndex];
							}
							else
							{
								ErrorMessage = ErrorMessage + "\n" + ErrorMessages[ModelIndex];
							}
						}
					}
					if (bTrackingError)
					{
						return false;
					}
				}
			}
		}
		return true;
	}

	FString FMHTechHyprsenseNodeBase::GetErrorMessage() const
	{
		return ErrorMessage;
	}

	FMHTechHyprsenseNodeBase::EErrorCode FMHTechHyprsenseNodeBase::GetErrorCode() const
	{
		return ErrorCode;
	}

	void FMHTechHyprsenseNodeBase::InitTransformLandmark131to159()
	{
		MHA_CPUPROFILER_EVENT_SCOPE(FMHTechHyprsenseNodeBase::InitTransformLandmark131to159);

		Index131to159.SetNum(159);

		const TArray<int32> Target = { 18, 20, 22, 24, 27, 29, 31, 33, 35, 37, 39, 41, 44, 46, 48, 50, 71, 73, 75, 77, 79, 81, 83, 85, 87, 89, 91, 93, -1 };
		int32 TargetIdx = 0;
		int32 LandmarkIdx = 0;
		int32 Idx = 0;

		while (Idx < 159)
		{
			if (Target[TargetIdx] == Idx)
			{
				Index131to159[Idx++] = InvalidMarker;
				Index131to159[Idx++] = LandmarkIdx;
				TargetIdx++;
			}
			else
			{
				Index131to159[Idx++] = LandmarkIdx;
			}
			LandmarkIdx++;
		}
	}

	TArray<float> FMHTechHyprsenseNodeBase::GetLandmark131to159(const TArray<float>& InLandmarks131)
	{
		MHA_CPUPROFILER_EVENT_SCOPE(FMHTechHyprsenseNodeBase::GetLandmark131to159);

		const TArray<int32> Source = { 17, 18, 18, 19, 19, 20, 20, 21, 22, 23, 23, 24, 24, 25, 25, 17, 26, 27, 27, 28, 28, 29, 29, 30, 31, 32, 32, 33, 33, 34,
			34, 26, 54, 55, 55, 56, 56, 57, 57, 58, 58, 59, 59, 54, 60, 61, 61, 62, 62, 63, 63, 64, 64, 65, 65, 60 };
		int32 SourceIdx = 0;

		TArray<float> Landmarks159;
		Landmarks159.SetNum(159 * 2);

		for (int32 I = 0; I < 159; ++I)
		{
			if (Index131to159[I] == InvalidMarker)
			{
				Landmarks159[I * 2 + 0] = (InLandmarks131[Source[SourceIdx * 2] * 2 + 0] + InLandmarks131[Source[SourceIdx * 2 + 1] * 2 + 0]) / 2.0f;
				Landmarks159[I * 2 + 1] = (InLandmarks131[Source[SourceIdx * 2] * 2 + 1] + InLandmarks131[Source[SourceIdx * 2 + 1] * 2 + 1]) / 2.0f;
				SourceIdx++;
			}
			else
			{
				Landmarks159[I * 2 + 0] = InLandmarks131[Index131to159[I] * 2 + 0];
				Landmarks159[I * 2 + 1] = InLandmarks131[Index131to159[I] * 2 + 1];
			}
		}
		return Landmarks159;
	}

	TArray<float> FMHTechHyprsenseNodeBase::SelectLandmarksToCrop(const TArray<float>& InLandmarks, const TArray<int32>& InLandmarkIndices,
		const TArray<int32>& LandmarkRangeIdxNormal, const TArray<int32>& InLandmarkIdxRangeExtra, const TArray<int32>& InLandmarkIdxCenter,
		const TArray<int32>& InLandmarkIdxCenterExtra, const TArray<int32>& InLandmarkIdxExtra)
	{
		MHA_CPUPROFILER_EVENT_SCOPE(FMHTechHyprsenseNodeBase::SelectLandmarksToCrop);

		TArray<float> LandmarkSelections;

		for (int32 I = 0; I < InLandmarkIndices.Num(); ++I)
		{
			LandmarkSelections.Add(InLandmarks[InLandmarkIndices[I] * 2 + 0]);
			LandmarkSelections.Add(InLandmarks[InLandmarkIndices[I] * 2 + 1]);
		}

		if (LandmarkRangeIdxNormal.Num() == 2)
		{
			for (int32 I = LandmarkRangeIdxNormal[0]; I < LandmarkRangeIdxNormal[1]; ++I)
			{
				LandmarkSelections.Add(InLandmarks[I * 2 + 0]);
				LandmarkSelections.Add(InLandmarks[I * 2 + 1]);
			}
		}

		if (InLandmarkIdxRangeExtra.Num() == 3)
		{
			for (int32 I = InLandmarkIdxRangeExtra[0]; I < InLandmarkIdxRangeExtra[1]; ++I)
			{
				LandmarkSelections.Add(3 * InLandmarks[I * 2 + 0] - 2 * InLandmarks[(InLandmarkIdxRangeExtra[2] - I) * 2 + 0]);
				LandmarkSelections.Add(3 * InLandmarks[I * 2 + 1] - 2 * InLandmarks[(InLandmarkIdxRangeExtra[2] - I) * 2 + 1]);
			}
		}
		else if (InLandmarkIdxRangeExtra.Num() == 2)
		{
			LandmarkSelections.Add(3 * InLandmarks[InLandmarkIdxRangeExtra[0] * 2 + 0] - 2 * InLandmarks[InLandmarkIdxRangeExtra[1] * 2 + 0]);
			LandmarkSelections.Add(3 * InLandmarks[InLandmarkIdxRangeExtra[0] * 2 + 1] - 2 * InLandmarks[InLandmarkIdxRangeExtra[1] * 2 + 1]);
		}

		if (InLandmarkIdxCenter.Num() == 4)
		{
			LandmarkSelections.Add(0.5f * (InLandmarks[InLandmarkIdxCenter[0] * 2 + 0] + InLandmarks[InLandmarkIdxCenter[1] * 2 + 0]));
			LandmarkSelections.Add(0.5f * (InLandmarks[InLandmarkIdxCenter[0] * 2 + 1] + InLandmarks[InLandmarkIdxCenter[1] * 2 + 1]));
			LandmarkSelections.Add(2.0f * (InLandmarks[InLandmarkIdxCenter[2] * 2 + 0]) - InLandmarks[InLandmarkIdxCenter[3] * 2 + 0]);
			LandmarkSelections.Add(2.0f * (InLandmarks[InLandmarkIdxCenter[2] * 2 + 1]) - InLandmarks[InLandmarkIdxCenter[3] * 2 + 1]);
		}

		if (InLandmarkIdxCenterExtra.Num() > 0)
		{
			for (int32 I = 0; I < InLandmarkIdxCenterExtra.Num(); I += 2)
			{
				LandmarkSelections.Add(2 * InLandmarks[InLandmarkIdxCenterExtra[I] * 2 + 0] - InLandmarks[InLandmarkIdxCenterExtra[I + 1] * 2 + 0]);
				LandmarkSelections.Add(2 * InLandmarks[InLandmarkIdxCenterExtra[I] * 2 + 1] - InLandmarks[InLandmarkIdxCenterExtra[I + 1] * 2 + 1]);
			}
		}

		if (InLandmarkIdxExtra.Num() == 3)
		{
			LandmarkSelections.Add(2.0f * InLandmarks[InLandmarkIdxExtra[0] * 2 + 0]
				- 0.5f * (InLandmarks[InLandmarkIdxExtra[1] * 2 + 0] + InLandmarks[InLandmarkIdxExtra[2] * 2 + 0]));
			LandmarkSelections.Add(2.0f * InLandmarks[InLandmarkIdxExtra[0] * 2 + 1]
				- 0.5f * (InLandmarks[InLandmarkIdxExtra[1] * 2 + 1] + InLandmarks[InLandmarkIdxExtra[2] * 2 + 1]));
		}

		return LandmarkSelections;
	}

	FMHTechHyprsenseNodeBase::Matrix23f FMHTechHyprsenseNodeBase::GetTransformFromLandmarkFacePart(int32 InImageWidth, int32 InImageHeight, int32 InCropBoxSize,
		const TArray<float>& InLandmarks, EFacePart InPartName, float InRotation, bool bFlip, bool bIsRealtime)
	{
		MHA_CPUPROFILER_EVENT_SCOPE(FMHTechHyprsenseNodeBase::GetTransformFromLandmarkFacePart);

		TArray<int32> LandmarkIndices = {};
		TArray<int32> LandmarkIdxRangeNormal = {};
		TArray<int32> LandmarkIdxRangeExtra = {};
		TArray<int32> LandmarkIdxCenter = {};
		TArray<int32> LandmarkIdxCenterExtra = {};
		TArray<int32> LandmarkIdxExtra = {};

		TArray<float> LandmarkSelections = {};

		if (InPartName == EFacePart::LipsNasoNoseTeeth)
		{
			LandmarkIndices = { 12, 53 };
			LandmarkIdxRangeNormal = { 4, 13 };
			LandmarkIdxCenterExtra = { 154, 94, 158, 106 };
		}
		else if (InPartName == EFacePart::LeftEyeBrow)
		{
			if (bIsRealtime)
			{
				LandmarkIndices = { 51, 52 };
				LandmarkIdxRangeExtra = { 35, 43, 85 };
				LandmarkIdxCenter = { 34, 16, 34, 82 };
			}
			else
			{
				LandmarkIdxCenterExtra = { 21, 141, 38, 150, 0, 70, 16, 82, 8, 112 };
				LandmarkIdxRangeExtra = { 62, 51 };
			}
		}
		else if (InPartName == EFacePart::RightEyeBrow)
		{
			if (bIsRealtime)
			{
				LandmarkIndices = { 51, 52 };
				LandmarkIdxRangeExtra = { 18, 26, 51 };
				LandmarkIdxCenter = { 17, 0, 17, 70 };
			}
			else
			{
				LandmarkIdxCenterExtra = { 21, 141, 38, 150, 0, 70, 16, 82, 8, 112 };
				LandmarkIdxRangeExtra = { 62, 51 };
			}
		}
		else if (InPartName == EFacePart::Chin)
		{
			LandmarkIdxCenterExtra = { 21, 141, 38, 150, 0, 70, 16, 82, 8, 112 };
			LandmarkIdxRangeExtra = { 62, 51 };
		}
		else if (InPartName == EFacePart::Teeth)
		{
			LandmarkIndices = { 154, 62, 158, 8 };
		}
		else if (InPartName == EFacePart::Lips || InPartName == EFacePart::Lipzip)
		{
			LandmarkIndices = { 154, 62, 158, 8 };

			LandmarkIdxCenterExtra = { 154, 94, 158, 106 };
			LandmarkIdxExtra = { 112, 94, 106 };
		}
		else if (InPartName == EFacePart::TeethConfidence)
		{
			LandmarkIndices = { 98, 100, 102, 110, 112, 114 };
		}
		else if (InPartName == EFacePart::NasolabialNose)
		{
			LandmarkIndices = { 4, 8, 12, 53, 57, 67 };
		}
		else if (InPartName == EFacePart::LeftEye)
		{
			LandmarkIndices = { 51, 52 };
			LandmarkIdxRangeNormal = { 34, 43 };
		}
		else if (InPartName == EFacePart::RightEye)
		{
			LandmarkIndices = { 51, 52 };
			LandmarkIdxRangeNormal = { 17, 26 };
		}

		LandmarkSelections = SelectLandmarksToCrop(
			InLandmarks, LandmarkIndices, LandmarkIdxRangeNormal, LandmarkIdxRangeExtra, LandmarkIdxCenter, LandmarkIdxCenterExtra, LandmarkIdxExtra);

		return GetTransformFromLandmarkPart(InImageWidth, InImageHeight, InCropBoxSize, LandmarkSelections, InRotation, bFlip, PartType::PartwiseTracker);
	}

	float FMHTechHyprsenseNodeBase::GetRotationToUpright(const TArray<float>& InLandmarks)
	{
		MHA_CPUPROFILER_EVENT_SCOPE(FMHTechHyprsenseNodeBase::GetRotationToUpright);

		const int32 REyesIdx = 70;
		const int32 LEyesIdx = 82;

		const float X1 = InLandmarks[REyesIdx * 2];
		const float Y1 = InLandmarks[REyesIdx * 2 + 1];
		const float X2 = InLandmarks[LEyesIdx * 2];
		const float Y2 = InLandmarks[LEyesIdx * 2 + 1];

		return UKismetMathLibrary::Atan2(Y2 - Y1, X2 - X1);
	}

	FMHTechHyprsenseNodeBase::Matrix23f FMHTechHyprsenseNodeBase::GetTransformFromLandmarkPart(
		int32 InImageWidth, int32 InImageHeight, int32 InCropBoxSize, const TArray<float>& InLandmarks, float InRotation, bool bFlip, PartType InPartType)
	{
		MHA_CPUPROFILER_EVENT_SCOPE(FMHTechHyprsenseNodeBase::GetTransformFromLandmarkPart);

		float MinX = InImageWidth;
		float MinY = InImageHeight;
		float MaxX = 0;
		float MaxY = 0;

		FCriticalSection Mutex;
		const int32 LandmarkSize = InLandmarks.Num() / 2;
		ParallelFor(LandmarkSize,
			[&InLandmarks, &InRotation, &Mutex, &MinX, &MinY, &MaxX, &MaxY](int32 I)
			{
				Matrix33f TransformSrcToDst;
				Eigen::Vector3f LandmarkMatrix;
				Eigen::Vector3f RotatedLandmark;

				LandmarkMatrix << InLandmarks[I * 2 + 0], InLandmarks[I * 2 + 1], 1;
				TransformSrcToDst << std::cos(InRotation), std::sin(InRotation), 0, -std::sin(InRotation), std::cos(InRotation), 0, 0, 0, 1;
				RotatedLandmark = TransformSrcToDst * LandmarkMatrix;

				Mutex.Lock();
				{
					MinX = (MinX > RotatedLandmark[0]) ? RotatedLandmark[0] : MinX;
					MaxX = (MaxX < RotatedLandmark[0]) ? RotatedLandmark[0] : MaxX;
					MinY = (MinY > RotatedLandmark[1]) ? RotatedLandmark[1] : MinY;
					MaxY = (MaxY < RotatedLandmark[1]) ? RotatedLandmark[1] : MaxY;
				}
				Mutex.Unlock();
			});

		Bbox LandmarkBox;
		LandmarkBox.X1 = MinX / InImageWidth;
		LandmarkBox.X2 = MaxX / InImageWidth;
		LandmarkBox.Y1 = MinY / InImageHeight;
		LandmarkBox.Y2 = MaxY / InImageHeight;

		return GetTransformFromBbox(LandmarkBox, InImageWidth, InImageHeight, InCropBoxSize, InRotation, bFlip, InPartType);
	}

	FMHTechHyprsenseNodeBase::Bbox FMHTechHyprsenseNodeBase::GetInversedBbox(Bbox& InBbox, const Matrix23f& InTransform)
	{
		MHA_CPUPROFILER_EVENT_SCOPE(FMHTechHyprsenseNodeBase::GetInversedBbox);

		Eigen::Affine2f Affine(InTransform);

		Eigen::Vector2f CroppedBoxPt1 = Eigen::Vector2f(InBbox.X1, InBbox.Y1);
		Eigen::Vector2f TransformedBoxPt1 = Affine * CroppedBoxPt1;
		InBbox.X1 = TransformedBoxPt1.x();
		InBbox.Y1 = TransformedBoxPt1.y();

		Eigen::Vector2f CroppedBoxPt2 = Eigen::Vector2f(InBbox.X2, InBbox.Y2);
		Eigen::Vector2f TransformedBoxPt2 = Affine * CroppedBoxPt2;
		InBbox.X2 = TransformedBoxPt2.x();
		InBbox.Y2 = TransformedBoxPt2.y();

		return InBbox;
	}

	TArray<float> FMHTechHyprsenseNodeBase::GetInversedPoints(float* InLandmarks, int32 InNum, const Matrix23f& InTransform)
	{
		MHA_CPUPROFILER_EVENT_SCOPE(FMHTechHyprsenseNodeBase::GetInversedPoints);

		TArray<float> InversedLandmarks;
		InversedLandmarks.SetNum(InNum);
		Eigen::Affine2f Affine(InTransform);

		const int32 NumPoints = InNum / 2;
		ParallelFor(NumPoints,
			[&InLandmarks, &Affine, &InversedLandmarks](int32 I)
			{
				Eigen::Vector2f CroppedImgPt = Eigen::Vector2f(InLandmarks[I * 2 + 0], InLandmarks[I * 2 + 1]);
				Eigen::Vector2f OrigImgPt = Affine * CroppedImgPt;
				InversedLandmarks[I * 2 + 0] = OrigImgPt.x();
				InversedLandmarks[I * 2 + 1] = OrigImgPt.y();
			});

		return InversedLandmarks;
	}

	FString FMHTechHyprsenseNodeBase::GetNNEBackend() const
	{
		if (NNEBackend.IsEmpty())
		{
			const IConsoleVariable* ConsoleVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("mh.TechTools.FaceTracker.Backend"));
			if (ConsoleVariable)
			{
				return ConsoleVariable->GetString();
			}

			UE_LOGF(LogMHTechHyprsenseNodeBase, Warning, "Failed to find mh.TechTools.FaceTracker.Backend console variable");
			return TEXT("");
		}
		else
		{
			return NNEBackend;
		}
	}
}

#undef UE_MHTECH_EFFECTIVE_TRACKER
#undef UE_MHTECH_EFFECTIVE_NNE_MODEL
#undef LOCTEXT_NAMESPACE
