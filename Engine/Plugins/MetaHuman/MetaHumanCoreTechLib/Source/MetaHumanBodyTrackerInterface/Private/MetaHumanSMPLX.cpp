// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanSMPLX.h"

#include "UObject/Package.h"

#include "SupressWarnings.h"

MH_DISABLE_EIGEN_WARNINGS
#include "Eigen/Dense"
MH_ENABLE_WARNINGS

DEFINE_LOG_CATEGORY_STATIC(LogMetaHumanSMPLX, Log, All);



class FMetaHumanSMPLXImpl
{
public:

	// This class, its variables, and the maths behind it, assumes you are already familiar with the SMPLX model.
	// See https://github.com/vchoutas/smplx for more detail of how the SMPLX model is defined and controlled.

	bool Init(UMetaHumanSMPLXData* InData);

	bool SetShape(const TArray<float>& InShapeData);
	bool SetPose(const TArray<float>& InPoseData);

	TArray<FVector> GetSkinnedVertices();
	const TArray<TTuple<uint32, uint32, uint32>>& GetFaces() const;

private:

	TArray<int32> KinematicTree = { -1, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 9, 9, 12, 13, 14, 16, 17, 18, 19, 15, 15, 15, 20, 25, 26, 20, 28, 29, 20, 31, 32, 20, 34, 35, 20, 37, 38, 21, 40, 41, 21, 43, 44, 21, 46, 47, 21, 49, 50, 21, 52, 53 };
	Eigen::Matrix<float, -1, -1> Verts;
	TArray<TTuple<uint32, uint32, uint32>> Faces;
	Eigen::Matrix<float, -1, -1> JointReg;
	Eigen::Matrix<float, -1, -1> Weights;
	Eigen::Matrix<float, -1, -1> ShapeBlendShapes;
	Eigen::Matrix<float, -1, -1> PoseBlendShapes;

	Eigen::Matrix<float, -1, 1> Shape;
	Eigen::Matrix<float, -1, 1> Pose;

	const int32 NumVerts = 10475;
	const int32 NumFaces = 20908;

	const int32 NumJoints = 55;
	const int32 NumShapes = 400;

	bool bIsInitialized = false;
};

bool FMetaHumanSMPLXImpl::Init(UMetaHumanSMPLXData* InData)
{
	if (!InData)
	{
		UE_LOG(LogMetaHumanSMPLX, Warning, TEXT("No SMPLX data asset"));
		return false;
	}

	if (InData->Verts.Num() == NumVerts * 3 &&
		InData->Faces.Num() == NumFaces * 3 &&
		InData->JointReg.Num() == NumJoints * NumVerts &&
		InData->Weights.Num() == NumVerts * NumJoints &&
		InData->BlendShapes.Num() == NumVerts * 3 * (NumShapes + 9 * (NumJoints - 1)))
	{
		Verts.resize(NumVerts, 3);
		FMemory::Memcpy(Verts.data(), InData->Verts.GetData(), Verts.size() * sizeof(float));

		Eigen::Matrix<uint32, -1, -1> FacesMatrix;
		FacesMatrix.resize(NumFaces, 3);
		FMemory::Memcpy(FacesMatrix.data(), InData->Faces.GetData(), FacesMatrix.size() * sizeof(uint32));

		Faces.SetNumUninitialized(NumFaces);
		for (int32 Face = 0; Face < NumFaces; ++Face)
		{
			Faces[Face] = TTuple<uint32, uint32, uint32>(FacesMatrix(Face, 0), FacesMatrix(Face, 1), FacesMatrix(Face, 2));
		}

		JointReg.resize(NumJoints, NumVerts);
		FMemory::Memcpy(JointReg.data(), InData->JointReg.GetData(), JointReg.size() * sizeof(float));

		Weights.resize(NumVerts, NumJoints);
		FMemory::Memcpy(Weights.data(), InData->Weights.GetData(), Weights.size() * sizeof(float));

		Eigen::Matrix<float, -1, -1> BlendShapes;
		BlendShapes.resize(NumVerts * 3, NumShapes + 9 * (NumJoints - 1));
		FMemory::Memcpy(BlendShapes.data(), InData->BlendShapes.GetData(), BlendShapes.size() * sizeof(float));

		ShapeBlendShapes = BlendShapes.block(0, 0, BlendShapes.rows(), NumShapes);
		PoseBlendShapes = BlendShapes.block(0, NumShapes, BlendShapes.rows(), 9 * (NumJoints - 1));

		Shape.resize(NumShapes, 1);
		Shape.setZero();

		Pose.resize(NumJoints * 3, 1);
		Pose.setZero();

		bIsInitialized = true;
	}
	else
	{
		UE_LOG(LogMetaHumanSMPLX, Warning, TEXT("Incorrect SMPLX data asset content"));
	}

	return bIsInitialized;
}

bool FMetaHumanSMPLXImpl::SetShape(const TArray<float>& InShapeData)
{
	if (!bIsInitialized)
	{
		UE_LOG(LogMetaHumanSMPLX, Warning, TEXT("Not initialized"));
		return false;
	}

	if (InShapeData.Num() > Shape.rows()) // Only specifying a sub-set of the shape is ok
	{
		UE_LOG(LogMetaHumanSMPLX, Warning, TEXT("Too many shape data items, got %i expected at most %i"), InShapeData.Num(), Shape.rows());
		return false;
	}

	Shape.setZero();
	for (int32 Index = 0; Index < InShapeData.Num(); ++Index)
	{
		Shape(Index, 0) = InShapeData[Index];
	}

	return true;
}

bool FMetaHumanSMPLXImpl::SetPose(const TArray<float>& InPoseData)
{
	if (!bIsInitialized)
	{
		UE_LOG(LogMetaHumanSMPLX, Warning, TEXT("Not initialized"));
		return false;
	}

	if (InPoseData.Num() > Pose.rows()) // Only specifying a sub-set of the pose is ok
	{
		UE_LOG(LogMetaHumanSMPLX, Warning, TEXT("Too many pose data items, got %i expected at most %i"), InPoseData.Num(), Pose.rows());
		return false;
	}

	Pose.setZero();
	for (int32 Index = 0; Index < InPoseData.Num(); ++Index)
	{
		Pose(Index, 0) = InPoseData[Index];
	}

	return true;
}

TArray<FVector> FMetaHumanSMPLXImpl::GetSkinnedVertices()
{
	if (!bIsInitialized)
	{
		UE_LOG(LogMetaHumanSMPLX, Warning, TEXT("Not initialized"));
		return TArray<FVector>();
	}

	// Shaped vertices
	Eigen::Matrix<float, -1, -1> VertDeltas = ShapeBlendShapes * Shape; // ((NumVerts * 3) x 1) col vector 
	const Eigen::Map<Eigen::Matrix<float, -1, 3, Eigen::RowMajor>> VertDeltasReshaped(VertDeltas.data(), Verts.rows(), Verts.cols()); // (NumVerts x 3)
	Eigen::Matrix<float, -1, -1> ShapedVerts = Verts + VertDeltasReshaped;

	// Joint regression
	const Eigen::Matrix<float, -1, -1> Joints = JointReg * ShapedVerts;

	// Forward Kinematics

	// - Local Transforms
	TArray<Eigen::Matrix<float, 4, 4>> LocalTransforms;
	LocalTransforms.SetNumUninitialized(NumJoints);

	Eigen::Matrix<float, -1, 1> PoseBasisWeights;
	PoseBasisWeights.resize(9 * (NumJoints - 1), 1);
	int32 PoseBasisWeightsRow = 0;

	for (int32 Joint = 0; Joint < NumJoints; ++Joint)
	{
		Eigen::Vector3f Axis(Pose(Joint * 3), Pose(Joint * 3 + 1), Pose(Joint * 3 + 2));
		const float Angle = Axis.norm();

		Eigen::Matrix<float, 3, 3> R;

		if (Angle > 1e-4)
		{
			Axis.normalize();

			const Eigen::AngleAxisf AxisAngle(Angle, Axis);

			R = AxisAngle.toRotationMatrix();
		}
		else
		{
			R.setIdentity();
		}

		if (Joint > 0)
		{
			Eigen::Matrix<float, 3, 3> RMinusI = R - Eigen::Matrix<float, 3, 3>::Identity();

			for (int32 Row = 0; Row < 3; ++Row)
			{
				for (int32 Col = 0; Col < 3; ++Col)
				{
					PoseBasisWeights(PoseBasisWeightsRow++, 0) = RMinusI(Row, Col);
				}
			}
		}

		Eigen::Matrix<float, 4, 4> T;
		T.setIdentity();

		T.block<3, 3>(0, 0) = R;

		if (KinematicTree[Joint] == -1)
		{
			T(0, 3) = Joints(Joint, 0);
			T(1, 3) = Joints(Joint, 1);
			T(2, 3) = Joints(Joint, 2);
		}
		else
		{
			const int32 Parent = KinematicTree[Joint];
			T(0, 3) = Joints(Joint, 0) - Joints(Parent, 0);
			T(1, 3) = Joints(Joint, 1) - Joints(Parent, 1);
			T(2, 3) = Joints(Joint, 2) - Joints(Parent, 2);
		}

		LocalTransforms[Joint] = T;
	}

	// - World Transforms
	TArray<Eigen::Matrix<float, 4, 4>> WorldTransforms;
	WorldTransforms.SetNumUninitialized(NumJoints);

	for (int32 Joint = 0; Joint < NumJoints; ++Joint)
	{
		const int32 Parent = KinematicTree[Joint];

		if (Parent == -1)
		{
			WorldTransforms[Joint] = LocalTransforms[Joint];
		}
		else
		{
			WorldTransforms[Joint] = WorldTransforms[Parent] * LocalTransforms[Joint];
		}
	}

	// - For skinning, we need transformations relative to rest pose
	TArray<Eigen::Matrix<float, 4, 4>> SkinningMatrix;
	SkinningMatrix.SetNumUninitialized(NumJoints);

	const Eigen::Matrix<float, -1, -1> RestJoints = JointReg * ShapedVerts;

	for (int32 Joint = 0; Joint < NumJoints; ++Joint)
	{
		Eigen::Matrix<float, 4, 4> RestTransformInv;
		RestTransformInv.setIdentity();

		RestTransformInv(0, 3) = -RestJoints(Joint, 0);
		RestTransformInv(1, 3) = -RestJoints(Joint, 1);
		RestTransformInv(2, 3) = -RestJoints(Joint, 2);

		SkinningMatrix[Joint] = WorldTransforms[Joint] * RestTransformInv;
	}

	Eigen::Matrix<float, -1, -1> PoseDeltas = PoseBlendShapes * PoseBasisWeights;
	const Eigen::Map<Eigen::Matrix<float, -1, -1, Eigen::RowMajor>> PoseDeltasReshaped(PoseDeltas.data(), NumVerts, 3);
	ShapedVerts += PoseDeltasReshaped;

	// Skinned verts
	TArray<FVector> SkinnedVerts;
	SkinnedVerts.SetNumUninitialized(NumVerts);

	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		const Eigen::Vector4f InitialVertPos(ShapedVerts(Vert, 0), ShapedVerts(Vert, 1), ShapedVerts(Vert, 2), 1.0);
		Eigen::Vector4f FinalVertPos(0, 0, 0, 0);

		for (int32 Joint = 0; Joint < NumJoints; ++Joint)
		{
			const float Weight = Weights(Vert, Joint);
			if (Weight > 0)
			{
				FinalVertPos += Weight * (SkinningMatrix[Joint] * InitialVertPos);
			}
		}

		SkinnedVerts[Vert] = FVector(FinalVertPos(0), FinalVertPos(1), FinalVertPos(2));
	}

	return SkinnedVerts;
}

const TArray<TTuple<uint32, uint32, uint32>>& FMetaHumanSMPLXImpl::GetFaces() const
{
	if (!bIsInitialized)
	{
		UE_LOG(LogMetaHumanSMPLX, Warning, TEXT("Not initialized"));
	}

	return Faces;
}



FMetaHumanSMPLX::FMetaHumanSMPLX()
{
	Impl = MakeUnique<FMetaHumanSMPLXImpl>();
}

FMetaHumanSMPLX::~FMetaHumanSMPLX()
{
	Impl.Reset();
}

bool FMetaHumanSMPLX::Init(UMetaHumanSMPLXData* InData)
{
	if (!InData)
	{
		InData = LoadObject<UMetaHumanSMPLXData>(GetTransientPackage(), TEXT("/MetaHumanBodyTracker/SMPLX_NEUTRAL.SMPLX_NEUTRAL"));
	}

	return Impl->Init(InData);
}

bool FMetaHumanSMPLX::SetShape(const TArray<float>& InShapeData)
{
	return Impl->SetShape(InShapeData);
}

bool FMetaHumanSMPLX::SetPose(const TArray<float>& InPoseData)
{
	return Impl->SetPose(InPoseData);
}

TArray<FVector> FMetaHumanSMPLX::GetSkinnedVertices()
{
	return Impl->GetSkinnedVertices();
}

const TArray<TTuple<uint32, uint32, uint32>>& FMetaHumanSMPLX::GetFaces() const
{
	return Impl->GetFaces();
}
