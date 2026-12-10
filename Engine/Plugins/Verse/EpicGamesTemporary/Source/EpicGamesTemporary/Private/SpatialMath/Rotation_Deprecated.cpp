// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SpatialMath/Rotation_Deprecated.h"

#include "Math/Quat.h"
#include "SpatialMath/Vector3_Deprecated.h"
#include "VerseVM/VVMRuntimeError.h"
#include "EpicGamesTemporary.SpatialMath.gen.h"
#include "Temporary.SpatialMath.rotation.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Rotation_Deprecated)

namespace verse 
{

namespace SpatialMath
{

void MakeRotation(vector3 const& Axis, double AngleRadians, FVerseRotation_Deprecated& Output)
{
	FVector3d NormalizedAxis = ToDVector(Axis);
	if (!NormalizedAxis.Normalize())
	{
		Output.Quaternion = FQuat4d::Identity;
	}
	else
	{
		Output.Quaternion = FQuat4d(NormalizedAxis, AngleRadians);
	}
}

void MakeRotationFromYawPitchRollDegrees(double YawRightDegrees, double PitchUpDegrees, double RollClockwiseDegrees, FVerseRotation_Deprecated& Output)
{
	FRotator Rotator(PitchUpDegrees, YawRightDegrees, RollClockwiseDegrees);
	FQuat4d Quaternion(Rotator);
	Output.Quaternion = Quaternion;
}

void IdentityRotation(FVerseRotation_Deprecated& Output)
{
	Output.Quaternion = FQuat4d::Identity;
}

double Distance(FVerseRotation_Deprecated const& Rotation1, FVerseRotation_Deprecated const& Rotation2)
{
	return 1 - FMath::Abs(Rotation1.Quaternion | Rotation2.Quaternion);
}

double AngularDistance(FVerseRotation_Deprecated const& Rotation1, FVerseRotation_Deprecated const& Rotation2)
{
	FVerseRotation_Deprecated Shortest;
	MakeShortestRotationBetween(Rotation1, Rotation2, Shortest);
	return Shortest.Quaternion.GetAngle();
}

void operator_U_2eApplyPitch_U(FVerseRotation_Deprecated const& InitialRotation, double PitchUpRadians, FVerseRotation_Deprecated& Output)
{
	FQuat4d PitchRotation(FVector3d::RightVector, -PitchUpRadians);

	Output.Quaternion = InitialRotation.Quaternion * PitchRotation;
	Output.Quaternion.Normalize();
}

void operator_U_2eApplyRoll_U(FVerseRotation_Deprecated const& InitialRotation, double RollClockwiseRadians, FVerseRotation_Deprecated& Output)
{
	FQuat4d RollRotation(FVector3d::ForwardVector, -RollClockwiseRadians);

	Output.Quaternion = InitialRotation.Quaternion * RollRotation;
	Output.Quaternion.Normalize();
}

void operator_U_2eApplyYaw_U(FVerseRotation_Deprecated const& InitialRotation, double YawRightRadians, FVerseRotation_Deprecated& Output)
{
	FQuat4d YawRotation(FVector3d::UpVector, YawRightRadians);

	Output.Quaternion = InitialRotation.Quaternion * YawRotation;
	Output.Quaternion.Normalize();
}

void operator_U_2eApplyWorldRotationX_U(FVerseRotation_Deprecated const& InitialRotation, double AngleRadians, FVerseRotation_Deprecated& Output)
{
	FQuat4d DeltaRotation(FVector3d::XAxisVector, AngleRadians);

	Output.Quaternion = DeltaRotation * InitialRotation.Quaternion;
	Output.Quaternion.Normalize();
}

void operator_U_2eApplyWorldRotationY_U(FVerseRotation_Deprecated const& InitialRotation, double AngleRadians, FVerseRotation_Deprecated& Output)
{
	FQuat4d DeltaRotation(FVector3d::YAxisVector, AngleRadians);

	Output.Quaternion = DeltaRotation * InitialRotation.Quaternion;
	Output.Quaternion.Normalize();
}

void operator_U_2eApplyWorldRotationZ_U(FVerseRotation_Deprecated const& InitialRotation, double AngleRadians, FVerseRotation_Deprecated& Output)
{
	FQuat4d DeltaRotation(FVector3d::ZAxisVector, AngleRadians);

	Output.Quaternion = DeltaRotation * InitialRotation.Quaternion;
	Output.Quaternion.Normalize();
}

void operator_U_2eRotateBy_U(FVerseRotation_Deprecated const& InitialRotation, FVerseRotation_Deprecated const& AdditionalRotation, FVerseRotation_Deprecated& Output)
{
	Output.Quaternion = AdditionalRotation.Quaternion * InitialRotation.Quaternion;
	Output.Quaternion.Normalize();
}

void operator_U_2eUnrotateBy_U(FVerseRotation_Deprecated const& InitialRotation, FVerseRotation_Deprecated const& RotationToRemove, FVerseRotation_Deprecated& Output)
{
	FQuat4d InverseRotation = RotationToRemove.Quaternion.Inverse();

	Output.Quaternion = InverseRotation * InitialRotation.Quaternion;
	Output.Quaternion.Normalize();
}

TArray<double> operator_U_2eGetYawPitchRollDegrees_U(FVerseRotation_Deprecated const& Rotation)
{
	FRotator rotator(Rotation.Quaternion);
	return { rotator.Yaw, rotator.Pitch, rotator.Roll };
}

void operator_U_2eGetAxis_U(FVerseRotation_Deprecated const& Rotation, vector3& Output)
{
	Output = FromDVector(Rotation.Quaternion.GetRotationAxis());
}

double operator_U_2eGetAngle_U(FVerseRotation_Deprecated const& Rotation)
{
	return Rotation.Quaternion.GetAngle();
}

void MakeShortestRotationBetween(FVerseRotation_Deprecated const& InitialRotation, FVerseRotation_Deprecated const& FinalRotation, FVerseRotation_Deprecated& Output)
{
	FQuat4d ModifiedFinalRotation = FinalRotation.Quaternion;
	ModifiedFinalRotation.EnforceShortestArcWith(InitialRotation.Quaternion);
			
	FVerseRotation_Deprecated Result;
	Result.Quaternion = InitialRotation.Quaternion.Inverse() * ModifiedFinalRotation;
	Result.Quaternion.Normalize();
	Output = Result;
}

void MakeShortestRotationBetween(vector3 const& InitialVector, vector3 const& FinalVector, FVerseRotation_Deprecated& Output)
{
	FVerseRotation_Deprecated Result;
	Result.Quaternion = FQuat4d::FindBetween(ToDVector(InitialVector), ToDVector(FinalVector));
	Result.Quaternion.Normalize();
	Output = Result;
}

void MakeComponentWiseDeltaRotation(FVerseRotation_Deprecated const& RotationA, FVerseRotation_Deprecated const& RotationB, FVerseRotation_Deprecated& Output)
{
	FRotator Delta = FRotator(RotationA.Quaternion) - FRotator(RotationB.Quaternion);
	Delta.Normalize();
	Output.Quaternion = FQuat4d(Delta);
}

void Slerp(FVerseRotation_Deprecated const& InitialRotation, FVerseRotation_Deprecated const& FinalRotation, double Parameter, TOptional<FVerseRotation_Deprecated>& Output)
{
	if (Parameter >= 0.0f && Parameter <= 1.0f)
	{
		FVerseRotation_Deprecated Result;
		Result.Quaternion = FQuat4d::Slerp(InitialRotation.Quaternion, FinalRotation.Quaternion, Parameter);
		Output = Result;
	}
}

void operator_U_2eRotateVector_U(FVerseRotation_Deprecated const& Rotation, vector3 const& Vector, vector3& Output)
{
	Output = FromDVector(Rotation.Quaternion.RotateVector(ToDVector(Vector)));
}

void operator_U_2eUnrotateVector_U(FVerseRotation_Deprecated const& Rotation, vector3 const& Vector, vector3& Output)
{
	Output = FromDVector(Rotation.Quaternion.UnrotateVector(ToDVector(Vector)));
}

void operator_U_2eInvert_U(FVerseRotation_Deprecated const& Rotation, FVerseRotation_Deprecated& Output)
{
	Output.Quaternion = Rotation.Quaternion.Inverse();
}

void operator_U_2eIsFinite_U(FVerseRotation_Deprecated const& Rotation, TOptional<FVerseRotation_Deprecated>& Output)
{
	if (FMath::IsFinite(Rotation.Quaternion.X) && FMath::IsFinite(Rotation.Quaternion.Y) && FMath::IsFinite(Rotation.Quaternion.Z) && FMath::IsFinite(Rotation.Quaternion.W))
	{
		Output = Rotation;
	}
}
	
} // namespace Math

}

