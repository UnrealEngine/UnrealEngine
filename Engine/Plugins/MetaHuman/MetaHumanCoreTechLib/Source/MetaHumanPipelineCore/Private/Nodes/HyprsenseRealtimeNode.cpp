// Copyright Epic Games, Inc. All Rights Reserved.

#include "Nodes/HyprsenseRealtimeNode.h"

#include "Pipeline/Log.h"

#include "UObject/Package.h"
#include "Math/TransformCalculus2D.h"

#include "NNE.h"
#include "NNETypes.h"
#include "NNEModelData.h"
#include "NNERuntimeGPU.h"
#include "NNERuntimeCPU.h"

#include "GuiToRawControlsUtils.h"
#include "OpenCVHelperLocal.h"

#ifdef USE_OPENCV
#include "PreOpenCVHeaders.h"
#include "OpenCVHelper.h"
#include "ThirdParty/OpenCV/include/opencv2/imgproc.hpp"
#include "PostOpenCVHeaders.h"
#endif

//#define PRINT_RESULTS

namespace UE::MetaHuman::Pipeline
{

static const TArray<FString> SolverControlNames = { "CTRL_L_brow_down.ty", "CTRL_R_brow_down.ty", "CTRL_L_brow_lateral.ty", "CTRL_R_brow_lateral.ty", "CTRL_L_brow_raiseIn.ty", "CTRL_R_brow_raiseIn.ty", "CTRL_L_brow_raiseOut.ty", "CTRL_R_brow_raiseOut.ty", "CTRL_L_ear_up.ty", "CTRL_R_ear_up.ty", "CTRL_L_eye_blink.ty", "CTRL_R_eye_blink.ty", "CTRL_L_eye_lidPress.ty", "CTRL_R_eye_lidPress.ty", "CTRL_L_eye_squintInner.ty", "CTRL_R_eye_squintInner.ty", "CTRL_L_eye_cheekRaise.ty", "CTRL_R_eye_cheekRaise.ty", "CTRL_L_eye_faceScrunch.ty", "CTRL_R_eye_faceScrunch.ty", "CTRL_L_eye_eyelidU.ty", "CTRL_R_eye_eyelidU.ty", "CTRL_L_eye_eyelidD.ty", "CTRL_R_eye_eyelidD.ty", "CTRL_L_eye.ty", "CTRL_R_eye.ty", "CTRL_L_eye.tx", "CTRL_R_eye.tx", "CTRL_L_eye_pupil.ty", "CTRL_R_eye_pupil.ty", "CTRL_C_eye_parallelLook.ty", "CTRL_L_eyelashes_tweakerIn.ty", "CTRL_R_eyelashes_tweakerIn.ty", "CTRL_L_eyelashes_tweakerOut.ty", "CTRL_R_eyelashes_tweakerOut.ty", "CTRL_L_nose.ty", "CTRL_R_nose.ty", "CTRL_L_nose.tx", "CTRL_R_nose.tx", "CTRL_L_nose_wrinkleUpper.ty", "CTRL_R_nose_wrinkleUpper.ty", "CTRL_L_nose_nasolabialDeepen.ty", "CTRL_R_nose_nasolabialDeepen.ty", "CTRL_L_mouth_suckBlow.ty", "CTRL_R_mouth_suckBlow.ty", "CTRL_L_mouth_lipsBlow.ty", "CTRL_R_mouth_lipsBlow.ty", "CTRL_C_mouth.ty", "CTRL_C_mouth.tx", "CTRL_L_mouth_upperLipRaise.ty", "CTRL_R_mouth_upperLipRaise.ty", "CTRL_L_mouth_lowerLipDepress.ty", "CTRL_R_mouth_lowerLipDepress.ty", "CTRL_L_mouth_cornerPull.ty", "CTRL_R_mouth_cornerPull.ty", "CTRL_L_mouth_stretch.ty", "CTRL_R_mouth_stretch.ty", "CTRL_L_mouth_stretchLipsClose.ty", "CTRL_R_mouth_stretchLipsClose.ty", "CTRL_L_mouth_dimple.ty", "CTRL_R_mouth_dimple.ty", "CTRL_L_mouth_cornerDepress.ty", "CTRL_R_mouth_cornerDepress.ty", "CTRL_L_mouth_pressU.ty", "CTRL_R_mouth_pressU.ty", "CTRL_L_mouth_pressD.ty", "CTRL_R_mouth_pressD.ty", "CTRL_L_mouth_purseU.ty", "CTRL_R_mouth_purseU.ty", "CTRL_L_mouth_purseD.ty", "CTRL_R_mouth_purseD.ty", "CTRL_L_mouth_towardsU.ty", "CTRL_R_mouth_towardsU.ty", "CTRL_L_mouth_towardsD.ty", "CTRL_R_mouth_towardsD.ty", "CTRL_L_mouth_funnelU.ty", "CTRL_R_mouth_funnelU.ty", "CTRL_L_mouth_funnelD.ty", "CTRL_R_mouth_funnelD.ty", "CTRL_L_mouth_lipsTogetherU.ty", "CTRL_R_mouth_lipsTogetherU.ty", "CTRL_L_mouth_lipsTogetherD.ty", "CTRL_R_mouth_lipsTogetherD.ty", "CTRL_L_mouth_lipBiteU.ty", "CTRL_R_mouth_lipBiteU.ty", "CTRL_L_mouth_lipBiteD.ty", "CTRL_R_mouth_lipBiteD.ty", "CTRL_L_mouth_tightenU.ty", "CTRL_R_mouth_tightenU.ty", "CTRL_L_mouth_tightenD.ty", "CTRL_R_mouth_tightenD.ty", "CTRL_L_mouth_lipsPressU.ty", "CTRL_R_mouth_lipsPressU.ty", "CTRL_L_mouth_sharpCornerPull.ty", "CTRL_R_mouth_sharpCornerPull.ty", "CTRL_C_mouth_stickyU.ty", "CTRL_L_mouth_stickyInnerU.ty", "CTRL_R_mouth_stickyInnerU.ty", "CTRL_L_mouth_stickyOuterU.ty", "CTRL_R_mouth_stickyOuterU.ty", "CTRL_C_mouth_stickyD.ty", "CTRL_L_mouth_stickyInnerD.ty", "CTRL_R_mouth_stickyInnerD.ty", "CTRL_L_mouth_stickyOuterD.ty", "CTRL_R_mouth_stickyOuterD.ty", "CTRL_L_mouth_lipSticky.ty", "CTRL_R_mouth_lipSticky.ty", "CTRL_L_mouth_pushPullU.ty", "CTRL_R_mouth_pushPullU.ty", "CTRL_L_mouth_pushPullD.ty", "CTRL_R_mouth_pushPullD.ty", "CTRL_L_mouth_thicknessU.ty", "CTRL_R_mouth_thicknessU.ty", "CTRL_L_mouth_thicknessD.ty", "CTRL_R_mouth_thicknessD.ty", "CTRL_L_mouth_thicknessInwardU.ty", "CTRL_R_mouth_thicknessInwardU.ty", "CTRL_L_mouth_thicknessInwardD.ty", "CTRL_R_mouth_thicknessInwardD.ty", "CTRL_L_mouth_cornerSharpnessU.ty", "CTRL_R_mouth_cornerSharpnessU.ty", "CTRL_L_mouth_cornerSharpnessD.ty", "CTRL_R_mouth_cornerSharpnessD.ty", "CTRL_L_mouth_lipsTowardsTeethU.ty", "CTRL_R_mouth_lipsTowardsTeethU.ty", "CTRL_L_mouth_lipsTowardsTeethD.ty", "CTRL_R_mouth_lipsTowardsTeethD.ty", "CTRL_C_mouth_lipShiftU.ty", "CTRL_C_mouth_lipShiftD.ty", "CTRL_L_mouth_lipsRollU.ty", "CTRL_R_mouth_lipsRollU.ty", "CTRL_L_mouth_lipsRollD.ty", "CTRL_R_mouth_lipsRollD.ty", "CTRL_L_mouth_corner.ty", "CTRL_L_mouth_corner.tx", "CTRL_R_mouth_corner.ty", "CTRL_R_mouth_corner.tx", "CTRL_C_tongue_inOut.ty", "CTRL_C_tongue_move.ty", "CTRL_C_tongue_move.tx", "CTRL_C_tongue_press.ty", "CTRL_C_tongue_wideNarrow.ty", "CTRL_C_tongue_bendTwist.ty", "CTRL_C_tongue_bendTwist.tx", "CTRL_C_tongue_roll.ty", "CTRL_C_tongue_tipMove.ty", "CTRL_C_tongue_tipMove.tx", "CTRL_C_tongue_thickThin.ty", "CTRL_C_jaw.ty", "CTRL_C_jaw.tx", "CTRL_C_jaw_fwdBack.ty", "CTRL_L_jaw_clench.ty", "CTRL_R_jaw_clench.ty", "CTRL_L_jaw_ChinRaiseU.ty", "CTRL_R_jaw_ChinRaiseU.ty", "CTRL_L_jaw_ChinRaiseD.ty", "CTRL_R_jaw_ChinRaiseD.ty", "CTRL_L_jaw_chinCompress.ty", "CTRL_R_jaw_chinCompress.ty", "CTRL_C_jaw_openExtreme.ty", "CTRL_L_neck_stretch.ty", "CTRL_R_neck_stretch.ty", "CTRL_C_neck_swallow.ty", "CTRL_L_neck_mastoidContract.ty", "CTRL_R_neck_mastoidContract.ty", "CTRL_neck_throatUpDown.ty", "CTRL_neck_digastricUpDown.ty", "CTRL_neck_throatExhaleInhale.ty", "CTRL_C_teethU.ty", "CTRL_C_teethU.tx", "CTRL_C_teeth_fwdBackU.ty", "CTRL_C_teethD.ty", "CTRL_C_teethD.tx", "CTRL_C_teeth_fwdBackD.ty" };

static TArray<float> UEImageToHSImage(int32 InWidth, int32 InHeight, const uint8* InData, bool bInNorm)
{
	TArray<float> Output;
	Output.SetNumUninitialized(InWidth * InHeight * 3);

	const int32 FullSize = InHeight * InWidth;
	const int32 TwiceFullSize = 2 * FullSize;
	int32 OutputIndex = 0;
	const float Sqrt2 = FMath::Sqrt(2.f);
	const float ImageMean = 127.0f;
	const float ImageStd = 128.0f;

	for (int32 Y = 0; Y < InHeight; ++Y)
	{
		for (int32 X = 0; X < InWidth; ++X, ++OutputIndex, InData += 4)
		{
			const float Blue = InData[0];
			const float Green = InData[1];
			const float Red = InData[2];

			if (bInNorm)
			{
				Output[OutputIndex] = (((Red / 255.f) - 0.5) * Sqrt2);
				Output[OutputIndex + FullSize] = (((Green / 255.f) - 0.5) * Sqrt2);
				Output[OutputIndex + TwiceFullSize] = (((Blue / 255.f) - 0.5) * Sqrt2);
			}
			else
			{
				Output[OutputIndex] = (Red - ImageMean) / ImageStd;
				Output[OutputIndex + FullSize] = (Green - ImageMean) / ImageStd;
				Output[OutputIndex + TwiceFullSize] = (Blue - ImageMean) / ImageStd;
			}
		}
	}

	return Output;
}

static TArray<uint8> HSImageToUEImage(int32 InWidth, int32 InHeight, const TArray<float>& InData, bool bInNorm)
{
	TArray<uint8> Output;
	Output.SetNumUninitialized(InWidth * InHeight * 4);

	const int32 FullSize = InHeight * InWidth;
	const int32 TwiceFullSize = 2 * FullSize;
	int32 InputIndex = 0;
	int32 OutputIndex = 0;
	const float Sqrt2 = FMath::Sqrt(2.f);

	for (int32 Y = 0; Y < InHeight; ++Y)
	{
		for (int32 X = 0; X < InWidth; ++X, OutputIndex += 4, ++InputIndex)
		{
			if (bInNorm)
			{
				Output[OutputIndex] = ((InData[InputIndex + TwiceFullSize] / Sqrt2) + 0.5) * 255;
				Output[OutputIndex + 1] = ((InData[InputIndex + FullSize] / Sqrt2) + 0.5) * 255;
				Output[OutputIndex + 2] = ((InData[InputIndex] / Sqrt2) + 0.5) * 255;
			}
			else
			{
				Output[OutputIndex] = (InData[InputIndex + TwiceFullSize] * 128) + 127;
				Output[OutputIndex + 1] = (InData[InputIndex + FullSize] * 128) + 127;
				Output[OutputIndex + 2] = (InData[InputIndex] * 128) + 127;
			}

			Output[OutputIndex + 3] = 255;
		}
	}

	return Output;
}

#ifdef USE_OPENCV
static cv::Mat EigenToCV(const Eigen::Matrix<float, 2, 3>& InMatrix)
{
	cv::Mat Matrix(2, 3, CV_64FC1);

	for (int32 Row = 0; Row < 2; ++Row)
	{
		for (int32 Col = 0; Col < 3; ++Col)
		{
			Matrix.at<double>(Row, Col) = InMatrix(Row, Col);
		}
	}

	return Matrix;
}
#endif



FHyprsenseRealtimeNode::FHyprsenseRealtimeNode(const FString& InName) : FNode("HyprsenseRealtimeNode", InName)
{
	check(SolverControlNames.Num() == 174);

	Pins.Add(FPin("UE Image In", EPinDirection::Input, EPinType::UE_Image));
	Pins.Add(FPin("Animation Out", EPinDirection::Output, EPinType::Animation));
	Pins.Add(FPin("Confidence Out", EPinDirection::Output, EPinType::Float));
	Pins.Add(FPin("Debug UE Image Out", EPinDirection::Output, EPinType::UE_Image));
	Pins.Add(FPin("State Out", EPinDirection::Output, EPinType::Int));
}

void FHyprsenseRealtimeNode::SetDebugImage(EHyprsenseRealtimeNodeDebugImage InDebugImage)
{
	FScopeLock Lock(&DebugImageMutex);

	DebugImage = InDebugImage;
}

EHyprsenseRealtimeNodeDebugImage FHyprsenseRealtimeNode::GetDebugImage()
{
	FScopeLock Lock(&DebugImageMutex);

	return DebugImage;
}

static UNNEModelData* LoadModel(const FString& InPath)
{
	UNNEModelData* ModelData = nullptr;

	for (const FString Plugin : { "/MetaHumanModelData/", "/MetaHumanLiveLink/"})
	{
		ModelData = LoadObject<UNNEModelData>(GetTransientPackage(), *(Plugin + InPath));

		if (ModelData)
		{
			break;
		}
	}

	return ModelData;
}

bool FHyprsenseRealtimeNode::LoadModels()
{
	using namespace UE::NNE;

	// Where should the NNE model live! For now search in a number of plugins to find it.
	UNNEModelData* FaceDetectorModelData = LoadModel("GenericTracker/FaceDetector.FaceDetector");
	if (!FaceDetectorModelData)
	{
		UE_LOG(LogMetaHumanPipeline, Warning, TEXT("Failed to load face detector model"));
		return false;
	}
	
	UNNEModelData* HeadposeModelData = LoadModel("RealtimeMono/landmark_tracker_v0_5.landmark_tracker_v0_5");
	if (!HeadposeModelData) // Temp measure to load old model if new one is not available so we dont have to sent new models constantly to HMC partners
	{
		HeadposeModelData = LoadModel("RealtimeMono/landmark_v3_no_iris_head_pose_rigid_with_joints_256_20241001_fp16_keep_io.landmark_v3_no_iris_head_pose_rigid_with_joints_256_20241001_fp16_keep_io");
	}
	if (!HeadposeModelData)
	{
		UE_LOG(LogMetaHumanPipeline, Warning, TEXT("Failed to load headpose model"));
		return false;
	}

	UNNEModelData* SolverModelData = LoadModel("RealtimeMono/generic_rig_solver_v0_5_pt_onnx_fp16.generic_rig_solver_v0_5_pt_onnx_fp16");
	if (!SolverModelData) // Temp measure to load old model if new one is not available so we dont have to sent new models constantly to HMC partners
	{
		SolverModelData = LoadModel("RealtimeMono/generic_rig_solver_v0_3_pt_2_onnx_fp16.generic_rig_solver_v0_3_pt_2_onnx_fp16");
	}
	if (!SolverModelData)
	{
		UE_LOG(LogMetaHumanPipeline, Warning, TEXT("Failed to load solver model"));
		return false;
	}

	TWeakInterfacePtr<INNERuntimeGPU> Runtime = GetRuntime<INNERuntimeGPU>("NNERuntimeORTDml");
	if (!Runtime.IsValid())
	{
		UE_LOG(LogMetaHumanPipeline, Warning, TEXT("Failed to get runtime"));
		return false;
	}

	FaceDetector = Runtime->CreateModelGPU(FaceDetectorModelData)->CreateModelInstanceGPU();
	if (!FaceDetector)
	{
		UE_LOG(LogMetaHumanPipeline, Warning, TEXT("Failed to create face detector"));
		return false;
	}

	Headpose = Runtime->CreateModelGPU(HeadposeModelData)->CreateModelInstanceGPU();
	if (!Headpose)
	{
		UE_LOG(LogMetaHumanPipeline, Warning, TEXT("Failed to create head pose"));
		return false;
	}

	Solver = Runtime->CreateModelGPU(SolverModelData)->CreateModelInstanceGPU();
	if (!Solver)
	{
		UE_LOG(LogMetaHumanPipeline, Warning, TEXT("Failed to create solver"));
		return false;
	}

	FTensorShape TensorShape = FTensorShape::Make({ 1, 3, DetectorInputSizeY, DetectorInputSizeX });
	if (FaceDetector->SetInputTensorShapes({ TensorShape }) != UE::NNE::EResultStatus::Ok)
	{
		UE_LOG(LogMetaHumanPipeline, Warning, TEXT("Failed to set face detector input"));
		return false;
	}

	TensorShape = FTensorShape::Make({ 1, 3, HeadposeInputSizeY, HeadposeInputSizeX });
	if (Headpose->SetInputTensorShapes({ TensorShape }) != UE::NNE::EResultStatus::Ok)
	{
		UE_LOG(LogMetaHumanPipeline, Warning, TEXT("Failed to set headpose input"));
		return false;
	}

	TensorShape = FTensorShape::Make({ 1, 3, SolverInputSizeY, SolverInputSizeX });
	if (Solver->SetInputTensorShapes({ TensorShape }) != UE::NNE::EResultStatus::Ok)
	{
		UE_LOG(LogMetaHumanPipeline, Warning, TEXT("Failed to set solver input"));
		return false;
	}

	return true;
}

bool FHyprsenseRealtimeNode::Start(const TSharedPtr<FPipelineData>& InPipelineData)
{
	if (!FaceDetector || !Headpose || !Solver)
	{
		InPipelineData->SetErrorNodeCode(ErrorCode::FailedToInitialize);
		InPipelineData->SetErrorNodeMessage(TEXT("Failed to initialize"));
		return false;
	}

	bFaceDetected = false;

	return true;
}

bool FHyprsenseRealtimeNode::Process(const TSharedPtr<FPipelineData>& InPipelineData)
{
	const FUEImageDataType& Input = InPipelineData->GetData<FUEImageDataType>(Pins[0]);
	FFrameAnimationData AnimOut;
	FUEImageDataType DebugImageOut;
	EHyprsenseRealtimeNodeState State = EHyprsenseRealtimeNodeState::Unknown;
	TArray<UE::NNE::FTensorBindingCPU> Inputs, Outputs;
	bool bHaveFace = false;
	float FaceScore = 0;
	Matrix23f HeadposeTransform;
#ifdef USE_OPENCV
	cv::Mat HeadposeTransformCV, HeadposeTransformInvCV;
#endif

	const EHyprsenseRealtimeNodeDebugImage DebugImageCopy = GetDebugImage();

	if (DebugImageCopy == EHyprsenseRealtimeNodeDebugImage::Input)
	{
		DebugImageOut = Input;
	}

	if (bFaceDetected)
	{
		Matrix23f HeadposeTransformInv;
		HeadposeTransform = GetTransformFromPoints(TrackingPoints, FVector2D(HeadposeInputSizeX, HeadposeInputSizeY), false, HeadposeTransformInv);
		bHaveFace = true;

		if (DebugImageCopy == EHyprsenseRealtimeNodeDebugImage::FaceDetect)
		{
			DebugImageOut.Width = DetectorInputSizeX;
			DebugImageOut.Height = DetectorInputSizeY;
			DebugImageOut.Data.SetNumZeroed(DebugImageOut.Width * DebugImageOut.Height * 4);
		}

#ifdef USE_OPENCV
		HeadposeTransformCV = EigenToCV(HeadposeTransform);
		HeadposeTransformInvCV = EigenToCV(HeadposeTransformInv);
#endif
	}
	else
	{
		// Prepare image for face detector
		const Bbox DetectorBox = { 0, 0, 1.f, 1.f };
		const Matrix23f DetectorTransform = GetTransformFromBbox(DetectorBox, Input.Width, Input.Height, DetectorInputSizeX, 0.0f, false, PartType::FaceDetector);
		TArray<float> DetectorInputArray = WarpAffineBilinear(Input.Data.GetData(), Input.Width, Input.Height, DetectorTransform, DetectorInputSizeX, DetectorInputSizeY, true);

#ifdef USE_OPENCV
		const cv::Mat InputCV(Input.Height, Input.Width, CV_8UC4, (uchar*)Input.Data.GetData());
		cv::Mat DetectorInputCV;
		cv::resize(InputCV, DetectorInputCV, cv::Size(DetectorInputSizeX, DetectorInputSizeY));
		DetectorInputArray = UEImageToHSImage(DetectorInputSizeX, DetectorInputSizeY, DetectorInputCV.data, false);
#endif

		if (DebugImageCopy == EHyprsenseRealtimeNodeDebugImage::FaceDetect)
		{
			DebugImageOut.Width = DetectorInputSizeX;
			DebugImageOut.Height = DetectorInputSizeY;
			DebugImageOut.Data = HSImageToUEImage(DebugImageOut.Width, DebugImageOut.Height, DetectorInputArray, false);
		}

		// Prepare output of face detector
		const int32 DetectorOutSize = 4212;
		TArray<float> Scores, Boxes;
		Scores.SetNumUninitialized(1 * DetectorOutSize * 2);
		Boxes.SetNumUninitialized(1 * DetectorOutSize * 4);

		// Run face detector
		Inputs = { {(void*)DetectorInputArray.GetData(), DetectorInputArray.Num() * sizeof(float)} };
		Outputs = { {(void*)Scores.GetData(), Scores.Num() * sizeof(float)}, {(void*)Boxes.GetData(), Boxes.Num() * sizeof(float)} };

		if (FaceDetector->RunSync(Inputs, Outputs) != UE::NNE::IModelInstanceGPU::ERunSyncStatus::Ok)
		{
			InPipelineData->SetErrorNodeCode(ErrorCode::FailedToDetect);
			InPipelineData->SetErrorNodeMessage(TEXT("Failed to face detect"));
			return false;
		}

		const float IouThreshold = 0.45f;
		const float ProbThreshold = 0.3f;
		const int32 TopK = 10;

		// Calculate the most accurate face by score
		const TArray<Bbox> ResultBoxes = HardNMS(Scores, Boxes, IouThreshold, ProbThreshold, DetectorOutSize, TopK);
		if (ResultBoxes.IsEmpty())
		{
			UE_LOG(LogMetaHumanPipeline, Verbose, TEXT("No face detected"));
			State = EHyprsenseRealtimeNodeState::NoFace;
		}
		else
		{
			Bbox Face = ResultBoxes[0];

			bFaceDetected = true;
			bHaveFace = true;

			// Calculate image transform for headpose stage
			HeadposeTransform = GetTransformFromBbox(Face, Input.Width, Input.Height, HeadposeInputSizeX, 0.0f, false, PartType::SparseTracker);

			Face.X1 *= Input.Width;
			Face.X2 *= Input.Width;
			Face.Y1 *= Input.Height;
			Face.Y2 *= Input.Height;

#ifdef PRINT_RESULTS
			UE_LOG(LogTemp, Warning, TEXT("JGC FACE1 %f"), Face.X1);
			UE_LOG(LogTemp, Warning, TEXT("JGC FACE2 %f"), Face.Y1);
			UE_LOG(LogTemp, Warning, TEXT("JGC FACE3 %f"), Face.X2 - Face.X1);
			UE_LOG(LogTemp, Warning, TEXT("JGC FACE4 %f"), Face.Y2 - Face.Y1);
#endif

#ifdef USE_OPENCV
			HeadposeTransformInvCV = cv::Mat::eye(3, 3, CV_64FC1);

			const double W = Face.X2 - Face.X1;
			const double H = Face.Y2 - Face.Y1;
			const double CX = Face.X1 + 0.5 * W;
			const double CY = Face.Y1 + 0.5 * H;
			const double Size = FMath::Sqrt(double(W * W + H * H)) * 256.l / 192.l;
			const double Scale = HeadposeInputSizeX / Size;

			HeadposeTransformInvCV.at<double>(0, 0) = Scale;
			HeadposeTransformInvCV.at<double>(0, 2) = HeadposeInputSizeX / 2 - Scale * CX;
			HeadposeTransformInvCV.at<double>(1, 1) = Scale;
			HeadposeTransformInvCV.at<double>(1, 2) = HeadposeInputSizeY / 2 - Scale * CY;

			HeadposeTransformCV = HeadposeTransformInvCV.inv();
			HeadposeTransformInvCV = HeadposeTransformInvCV(cv::Rect(0, 0, 3, 2));
#endif
		}
	}

	if (bHaveFace)
	{
		// Prepare image for headpose
		TArray<float> HeadposeInputArray = WarpAffineBilinear(Input.Data.GetData(), Input.Width, Input.Height, HeadposeTransform, HeadposeInputSizeX, HeadposeInputSizeY, false);

#ifdef USE_OPENCV
		const cv::Mat InputCV(Input.Height, Input.Width, CV_8UC4, (uchar*)Input.Data.GetData());
		cv::Mat HeadposeInputCV;

		cv::warpAffine(InputCV, HeadposeInputCV, HeadposeTransformInvCV, cv::Size(HeadposeInputSizeX, HeadposeInputSizeY), cv::INTER_LANCZOS4);

		HeadposeInputArray = UEImageToHSImage(HeadposeInputSizeX, HeadposeInputSizeY, HeadposeInputCV.data, true);
#endif

		// Prepare output of headpose
		TArray<float> Points, Pose, Rigid;
		Points.SetNumUninitialized(1573 * 2);
		Pose.SetNumUninitialized(9);
		Rigid.SetNumUninitialized(268 * 2);

		Inputs = { {(void*)HeadposeInputArray.GetData(), HeadposeInputArray.Num() * sizeof(float)} };
		Outputs = { {(void*)Points.GetData(), Points.Num() * sizeof(float)}, {(void*)&FaceScore, sizeof(float)}, {(void*)Pose.GetData(), Pose.Num() * sizeof(float)}, {(void*)Rigid.GetData(), Rigid.Num() * sizeof(float)} };

		// Run head pose
		if (Headpose->RunSync(Inputs, Outputs) != UE::NNE::EResultStatus::Ok)
		{
			InPipelineData->SetErrorNodeCode(ErrorCode::FailedToTrack);
			InPipelineData->SetErrorNodeMessage(TEXT("Failed to track"));
			return false;
		}

		if (FaceScore <= FaceScoreThreshold)
		{
			bFaceDetected = false;
			UE_LOG(LogMetaHumanPipeline, Verbose, TEXT("No face detected"));
			State = EHyprsenseRealtimeNodeState::NoFace;
		}
		else
		{
#ifdef PRINT_RESULTS
			UE_LOG(LogTemp, Warning, TEXT("JGC LANDMARKS1 %f"), Points[0]);
			UE_LOG(LogTemp, Warning, TEXT("JGC LANDMARKS2 %f"), Points[1]);
#endif

			// Tracking points in headpose image coords
			TrackingPoints.Reset();
			for (int32 Point = 0; Point < Points.Num(); Point += 2)
			{
				TrackingPoints.Add(FVector2D((Points[Point] + 0.5) * HeadposeInputSizeX, (Points[Point + 1] + 0.5) * HeadposeInputSizeY));
			}

#ifdef PRINT_RESULTS
			UE_LOG(LogTemp, Warning, TEXT("JGC LANDMARKS3 %f"), TrackingPoints[0].X);
			UE_LOG(LogTemp, Warning, TEXT("JGC LANDMARKS4 %f"), TrackingPoints[0].Y);
#endif

			if (DebugImageCopy == EHyprsenseRealtimeNodeDebugImage::Headpose)
			{
				DebugImageOut.Width = HeadposeInputSizeX;
				DebugImageOut.Height = HeadposeInputSizeY;
				DebugImageOut.Data = HSImageToUEImage(DebugImageOut.Width, DebugImageOut.Height, HeadposeInputArray, true);

				for (const FVector2D& TrackingPoint : TrackingPoints)
				{
					const int32 X = TrackingPoint.X;
					const int32 Y = TrackingPoint.Y;

					if (X >= 0 && X < DebugImageOut.Width && Y >= 0 && Y < DebugImageOut.Height)
					{
						const int32 PixelIndex = ((Y * DebugImageOut.Width) + X) * 4;
						DebugImageOut.Data[PixelIndex + 0] = 0;
						DebugImageOut.Data[PixelIndex + 1] = 0;
						DebugImageOut.Data[PixelIndex + 2] = 0;
					}
				}
			}

			// Tracking points in input image coords
			for (FVector2D& TrackingPoint : TrackingPoints)
			{
#ifdef USE_OPENCV
				cv::Mat Point(1, 1, CV_64FC3);
				Point.at<cv::Vec3d>(0, 0)[0] = TrackingPoint.X;
				Point.at<cv::Vec3d>(0, 0)[1] = TrackingPoint.Y;
				Point.at<cv::Vec3d>(0, 0)[2] = 1;

				cv::Mat Transformed;
				cv::transform(Point, Transformed, HeadposeTransformCV);

				TrackingPoint.X = Transformed.at<cv::Vec3d>(0, 0)[0];
				TrackingPoint.Y = Transformed.at<cv::Vec3d>(0, 0)[1];
#else
				const Eigen::Vector3f Point(TrackingPoint.X, TrackingPoint.Y, 1.0f);
				const Eigen::Vector2f Transformed = HeadposeTransform * Point;

				TrackingPoint.X = Transformed[0];
				TrackingPoint.Y = Transformed[1];
#endif
			}

#ifdef PRINT_RESULTS
			UE_LOG(LogTemp, Warning, TEXT("JGC LANDMARKS8 %f"), TrackingPoints[0].X);
			UE_LOG(LogTemp, Warning, TEXT("JGC LANDMARKS9 %f"), TrackingPoints[0].Y);
#endif

			if (DebugImageCopy == EHyprsenseRealtimeNodeDebugImage::Trackers)
			{
				DebugImageOut.Width = Input.Width;
				DebugImageOut.Height = Input.Height;
				DebugImageOut.Data = Input.Data;

				for (const FVector2D& TrackingPoint : TrackingPoints)
				{
					const int32 X = TrackingPoint.X;
					const int32 Y = TrackingPoint.Y;

					if (X >= 0 && X < DebugImageOut.Width && Y >= 0 && Y < DebugImageOut.Height)
					{
						const int32 PixelIndex = ((Y * DebugImageOut.Width) + X) * 4;
						DebugImageOut.Data[PixelIndex + 0] = 0;
						DebugImageOut.Data[PixelIndex + 1] = 0;
						DebugImageOut.Data[PixelIndex + 2] = 0;
					}
				}
			}

			// Prepare image for solver
			Matrix23f SolverTransformInv;
			const Matrix23f SolverTransform = GetTransformFromPoints(TrackingPoints, FVector2D(SolverInputSizeX, SolverInputSizeY), true, SolverTransformInv);

			TArray<float> SolverInputArray = WarpAffineBilinear(Input.Data.GetData(), Input.Width, Input.Height, SolverTransform, SolverInputSizeX, SolverInputSizeY, false);

#ifdef USE_OPENCV
			cv::Mat SolverInputCV;
			const cv::Mat SolverTransformInvCV = EigenToCV(SolverTransformInv);

			cv::warpAffine(InputCV, SolverInputCV, SolverTransformInvCV, cv::Size(SolverInputSizeX, SolverInputSizeY), cv::INTER_LANCZOS4);

			SolverInputArray = UEImageToHSImage(SolverInputSizeX, SolverInputSizeY, SolverInputCV.data, true);
#endif

			if (DebugImageCopy == EHyprsenseRealtimeNodeDebugImage::Solver)
			{
				DebugImageOut.Width = SolverInputSizeX;
				DebugImageOut.Height = SolverInputSizeY;
				DebugImageOut.Data = HSImageToUEImage(DebugImageOut.Width, DebugImageOut.Height, SolverInputArray, true);
			}

			// Prepare output of solver
			TArray<float> Controls;
			Controls.SetNumUninitialized(174);

			Inputs = { {(void*)SolverInputArray.GetData(), SolverInputArray.Num() * sizeof(float)} };
			Outputs = { {(void*)Controls.GetData(), Controls.Num() * sizeof(float)} };

			// Run solver
			if (Solver->RunSync(Inputs, Outputs) != UE::NNE::EResultStatus::Ok)
			{
				InPipelineData->SetErrorNodeCode(ErrorCode::FailedToSolve);
				InPipelineData->SetErrorNodeMessage(TEXT("Failed to solve"));
				return false;
			}

#ifdef PRINT_RESULTS
			UE_LOG(LogTemp, Warning, TEXT("JGC CONTROL1 %f"), Controls[0]);
			UE_LOG(LogTemp, Warning, TEXT("JGC CONTROL2 %f"), Controls[10]);
			UE_LOG(LogTemp, Warning, TEXT("JGC CONTROL3 %f"), Controls[30]);
#endif

			// Convert solver controls to raw controls
			TMap<FString, float> SolverControlMap;
			for (int32 Index = 0; Index < SolverControlNames.Num(); ++Index)
			{
				SolverControlMap.Add(SolverControlNames[Index], Controls[Index]);
			}

			// Fill in pipeline animation structure

			// The code below is largely a copy of that in FMetaHumanFaceTracker::GetTrackingState
			// The low-level mesh tracking produces a pose matrix in a similar manner to realtime, ie
			// OpenCV coordinate system and is based on the geometry of the DNA. 

			// The original rig is in Maya, ie Y up, X right, right-handed
			// By default this gets converted on import into UE, which is Z up, Y right, left-handed, such that it is the right way up and looking along 
			// the positive y axis .
			// So the first thing we need to do is to transform the rig in UE so that it looks the same orientation as the solver code sees it ie 
			// upside down, looking along the negative x axis (in UE). 
			// We do this using an initial offset transform, below, which is applied to the rig before the pose transform
			const FTransform Offset = FTransform(FRotator(0, 90, 180));

			// get the rotation and translation in OpenCV coordinate system
			FMatrix RotationOpenCV = FRotationMatrix::MakeFromXY(FVector(Pose[0], Pose[1], Pose[2]),
				FVector(Pose[3], Pose[4], Pose[5]));
			FVector TranslationOpenCV = FVector(0, 0, 0);

			// convert to UE coordinate system
			FRotator RotatorUE;
			FVector TranslationUE;
			FOpenCVHelperLocal::ConvertOpenCVToUnreal(RotationOpenCV, TranslationOpenCV, RotatorUE, TranslationUE);

			// Account for image having been rotated so it is upright when passed to headpose model.
			const FVector2d AnchorPt1 = TrackingPoints[838 + 56];
			const FVector2d AnchorPt2 = TrackingPoints[838 + 86];
			const double Angle = FMath::Atan2(AnchorPt2.Y - AnchorPt1.Y, AnchorPt2.X - AnchorPt1.X);
			const FTransform RotMat(FQuat(FVector(1, 0, 0), -Angle));
			FTransform RotatorUETransform(RotatorUE);
			RotatorUETransform *= RotMat;
			RotatorUE = RotatorUETransform.Rotator();

			// apply the offset transform then the transform from the solver
			AnimOut.Pose = Offset * FTransform(RotatorUE, TranslationUE);

			// End of code above copied from FMetaHumanFaceTracker::GetTrackingState

			AnimOut.AnimationData = GuiToRawControlsUtils::ConvertGuiToRawControls(SolverControlMap);
			AnimOut.AnimationQuality = EFrameAnimationQuality::PostFiltered;
			check(AnimOut.AnimationData.Num() == 269);

			// An arbitrary indicator of subject being too far away is if head occupies <10% of image
			const double AnchorDist = FVector2D::Distance(AnchorPt1, AnchorPt2);
			State = AnchorDist / Input.Width > 0.1 ? EHyprsenseRealtimeNodeState::OK : EHyprsenseRealtimeNodeState::SubjectTooFar;
		}
	}

	InPipelineData->SetData<FFrameAnimationData>(Pins[1], MoveTemp(AnimOut));
	InPipelineData->SetData<float>(Pins[2], FaceScore);
	InPipelineData->SetData<FUEImageDataType>(Pins[3], MoveTemp(DebugImageOut));
	InPipelineData->SetData<int32>(Pins[4], static_cast<int32>(State));

	return true;
}

FHyprsenseRealtimeNode::Matrix23f FHyprsenseRealtimeNode::GetTransformFromPoints(const TArray<FVector2D>& InPoints, const FVector2D& InSize, bool bInIsStableBox, Matrix23f& OutTransformInv) const
{
	const FVector2d AnchorPt1 = InPoints[838 + 56];
	const FVector2d AnchorPt2 = InPoints[838 + 86];
	const double Angle = FMath::Atan2(AnchorPt2.Y - AnchorPt1.Y, AnchorPt2.X - AnchorPt1.X);

	const FTransform2d RotMat(FQuat2d(-Angle), FVector2D::ZeroVector);

	TArray<FVector2D> RotatedPoints;
	for (const FVector2D& Point : InPoints)
	{
		RotatedPoints.Add(RotMat.TransformPoint(Point));
	}

	double CX, CY, Scale;
	Matrix23f Transform;

	if (bInIsStableBox)
	{
#ifdef PRINT_RESULTS
		UE_LOG(LogTemp, Warning, TEXT("JGC ROT1 %f"), RotatedPoints[0].X);
		UE_LOG(LogTemp, Warning, TEXT("JGC ROT2 %f"), RotatedPoints[0].Y);
#endif

		const int32 AnchorIndex1 = 835;
		const int32 AnchorIndex2 = 837;
		const double PivotY = (RotatedPoints[AnchorIndex2].Y + RotatedPoints[AnchorIndex1].Y) * 0.5;
		const double LE = RotatedPoints[AnchorIndex1].X;
		const double RE = RotatedPoints[AnchorIndex2].X;
		const double Dist = RE - LE;
		const double XOffset = 0.08;
		const double YOffset = 0.83;
		double Height = 1.65;

		double XOff = int32(XOffset * Dist);
		double YOff = int32(YOffset * Dist);
		Height = int32(Height * Dist);

		const double MinX = LE - XOff;
		const double MinY = PivotY - YOff;
		const double MaxX = RE + XOff;
		const double MaxY = PivotY + Height;

		CX = (MinX + MaxX) * 0.5;
		CY = (MinY + MaxY) * 0.5;

		const double Width = MaxX - MinX;
		Height = MaxY - MinY;

		Scale = InSize.X / Width;

#ifdef PRINT_RESULTS
		UE_LOG(LogTemp, Warning, TEXT("JGC SCALE %f"), Scale);
#endif
	}
	else
	{
		double MinX = 0, MaxX = 0, MinY = 0, MaxY = 0;
		bool bIsFirstPoint = true;

		for (const FVector2D& RotatedPoint : RotatedPoints)
		{
			if (bIsFirstPoint || RotatedPoint.X < MinX)
			{
				MinX = RotatedPoint.X;
			}

			if (bIsFirstPoint || RotatedPoint.X > MaxX)
			{
				MaxX = RotatedPoint.X;
			}

			if (bIsFirstPoint || RotatedPoint.Y < MinY)
			{
				MinY = RotatedPoint.Y;
			}

			if (bIsFirstPoint || RotatedPoint.Y > MaxY)
			{
				MaxY = RotatedPoint.Y;
			}

			bIsFirstPoint = false;
		}

		CX = (MinX + MaxX) * 0.5;
		CY = (MinY + MaxY) * 0.5;

		const double Width = MaxX - MinX;
		const double Height = MaxY - MinY;

		const double OriginalImageSize = FMath::Sqrt(Width * Width + Height * Height) * 256.0l / 192.0l;

		Scale = InSize.X / OriginalImageSize;
	}

	const FTransform2d PosMat(Scale, FVector2D(InSize.X / 2 - Scale * CX, InSize.Y / 2 - Scale * CY));

	const FTransform2d TransformInvUE = RotMat.Concatenate(PosMat);
	const FMatrix44d TransformInvUE3D = TransformInvUE.To3DMatrix();
	const FMatrix44d TransformUE3D = TransformInvUE3D.Inverse();

	for (int32 I = 0; I < 2; ++I)
	{
		for (int32 J = 0; J < 2; ++J)
		{
			Transform(I, J) = TransformUE3D.M[J][I];
			OutTransformInv(I, J) = TransformInvUE3D.M[J][I];
		}
	}
	Transform(0, 2) = TransformUE3D.M[3][0];
	Transform(1, 2) = TransformUE3D.M[3][1];
	OutTransformInv(0, 2) = TransformInvUE3D.M[3][0];
	OutTransformInv(1, 2) = TransformInvUE3D.M[3][1];

	return Transform;
}

}