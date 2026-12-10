// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Transform.h"
#include "SpatialMath/Vector3.h"
#include "UObject/Object.h"

#include "VerseSpatialMath.generated.h"

class FVerseSpatialMathModule : public IModuleInterface
{
};

/**
 * Native BPVM implementations of synchronous, infallible /Verse.org/SpatialMath functions and operators,
 * registered with VerseNative. Their arithmetic matches the Verse float intrinsics.
 * Operands must be passed by value: P_GET_STRUCT_REF returns a stale address for an operand that is an inline call.
 */
UCLASS()
class UVerseSpatialMathIntrinsics : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION() static FVVector3 Add(FVVector3 Left, FVVector3 Right);
	UFUNCTION() static FVVector3 Subtract(FVVector3 Left, FVVector3 Right);
	UFUNCTION() static FVVector3 Multiply(FVVector3 Left, FVVector3 Right);
	UFUNCTION() static FVVector3 MultiplyVectorFloat(FVVector3 Left, double Right);
	UFUNCTION() static FVVector3 MultiplyFloatVector(double Left, FVVector3 Right);
	UFUNCTION() static FVVector3 DivideVectorFloat(FVVector3 Left, double Right);
	UFUNCTION() static FVVector3 Divide(FVVector3 Left, FVVector3 Right);
	UFUNCTION() static FVVector3 Negate(FVVector3 Operand);
	UFUNCTION() static double DotProduct(FVVector3 Left, FVVector3 Right);
	UFUNCTION() static FVVector3 CrossProduct(FVVector3 Left, FVVector3 Right);
	UFUNCTION() static FVVector3 CrossProductLeftHanded(FVVector3 Left, FVVector3 Right);
	UFUNCTION() static double LengthSquared(FVVector3 Operand);
	UFUNCTION() static double Length(FVVector3 Operand);
	UFUNCTION() static double LengthSquaredForwardLeft(FVVector3 Operand);
	UFUNCTION() static double LengthForwardLeft(FVVector3 Operand);
	UFUNCTION() static double DistanceSquared(FVVector3 Left, FVVector3 Right);
	UFUNCTION() static double Distance(FVVector3 Left, FVVector3 Right);
	UFUNCTION() static double DistanceSquaredForwardLeft(FVVector3 Left, FVVector3 Right);
	UFUNCTION() static double DistanceForwardLeft(FVVector3 Left, FVVector3 Right);
	UFUNCTION() static FVVector3 MakeUnitVector(FVVector3 Operand);
	UFUNCTION() static FVVector3 Lerp(FVVector3 From, FVVector3 To, double Parameter);
	UFUNCTION() static FVVector3 ReflectVector(FVVector3 Direction, FVVector3 SurfaceNormal);
	UFUNCTION() static FVVector3 ForwardAxis();
	UFUNCTION() static FVVector3 BackwardAxis();
	UFUNCTION() static FVVector3 RightAxis();
	UFUNCTION() static FVVector3 LeftAxis();
	UFUNCTION() static FVVector3 UpAxis();
	UFUNCTION() static FVVector3 DownAxis();
	UFUNCTION() static FVVector3 Zero();
	UFUNCTION() static FVVector3 Ones();
	UFUNCTION() static double DegreesToRadians(double Degrees);
	UFUNCTION() static double RadiansToDegrees(double Radians);
	UFUNCTION() static FVRotation MakeRotationRadians(FVVector3 Axis, double AngleRadians);
	UFUNCTION() static FVRotation MakeRotationDegrees(FVVector3 Axis, double AngleDegrees);
	UFUNCTION() static FVRotation MakeRotationFromEulerRadians(double LeftAxisAngle, double UpAxisAngle, double ForwardAxisAngle);
	UFUNCTION() static FVRotation MakeRotationFromEulerDegrees(double LeftAxisAngle, double UpAxisAngle, double ForwardAxisAngle);
	UFUNCTION() static FVRotation MakeRotationFromYawPitchRollDegrees(double YawAngle, double PitchAngle, double RollAngle);
	UFUNCTION() static FVRotation MakeRotationFromYawPitchRollRadians(double YawAngle, double PitchAngle, double RollAngle);
	UFUNCTION() static FVRotation IdentityRotation();
	UFUNCTION() static double RotationDistance(FVRotation Rotation1, FVRotation Rotation2);
	UFUNCTION() static double AngularDistanceRadians(FVRotation Rotation1, FVRotation Rotation2);
	UFUNCTION() static double AngularDistanceDegrees(FVRotation Rotation1, FVRotation Rotation2);
	UFUNCTION() static FVRotation MultiplyRotation(FVRotation PreRotation, FVRotation PostRotation);
	UFUNCTION() static FVVector3 GetAxis(FVRotation Rotation);
	UFUNCTION() static double GetAngleRadians(FVRotation Rotation);
	UFUNCTION() static double GetAngleDegrees(FVRotation Rotation);
	UFUNCTION() static FVRotation MakeShortestRotationBetween(FVVector3 InitialVector, FVVector3 FinalVector);
	UFUNCTION() static FVRotation Slerp(FVRotation InitialRotation, FVRotation FinalRotation, double Ratio);
	UFUNCTION() static FVVector3 MultiplyVectorRotation(FVVector3 InVector, FVRotation InRotation);
	UFUNCTION() static FVRotation InvertRotation(FVRotation Rotation);
	UFUNCTION() static FVVector3 GetForwardAxis(FVRotation Rotation);
	UFUNCTION() static FVVector3 GetLeftAxis(FVRotation Rotation);
	UFUNCTION() static FVVector3 GetUpAxis(FVRotation Rotation);
	UFUNCTION() static FVVector3 MultiplyVectorTransform(FVVector3 InVector, FVTransform InTransform);
};

// TODO: UHT needs a method of including the forward declarations for module methods.  Until this is available, will leave
// definitions here.
namespace verse::SpatialMath
{
VERSESPATIALMATH_API void MakeRotationRadians(FVVector3 const& Axis, double Angle, FVRotation& Output);
VERSESPATIALMATH_API void MakeRotationFromYawPitchRollDegrees(double YawAngle, double PitchAngle, double RollAngle, FVRotation& Output);
VERSESPATIALMATH_API void MakeRotationFromEulerRadians(double LeftAxisAngle, double UpAxisAngle, double ForwardAxisAngle, FVRotation& Output);
VERSESPATIALMATH_API void IdentityRotation(FVRotation& Output);
VERSESPATIALMATH_API double Distance(FVRotation const& Rotation1, FVRotation const& Rotation2);
VERSESPATIALMATH_API double AngularDistanceRadians(FVRotation const& Rotation1, FVRotation const& Rotation2);
VERSESPATIALMATH_API void operator_U_2a_U(FVRotation const& InitialRotation, FVRotation const& AdditionalRotation, FVRotation& Output);
VERSESPATIALMATH_API tuple<double, double, double> operator_U_2eGetYawPitchRollDegrees_U(FVRotation const& Rotation);
VERSESPATIALMATH_API tuple<double, double, double> operator_U_2eGetEulerRadians_U(FVRotation const& Rotation);
VERSESPATIALMATH_API void operator_U_2eGetAxis_U(FVRotation const& Rotation, FVVector3& Output);
VERSESPATIALMATH_API double operator_U_2eGetAngleRadians_U(FVRotation const& Rotation);
VERSESPATIALMATH_API void MakeShortestRotationBetween(FVVector3 const& InitialVector, FVVector3 const& FinalVector, FVRotation& Output);
VERSESPATIALMATH_API void Slerp(FVRotation const& InitialRotation, FVRotation const& FinalRotation, double Ratio, FVRotation& Output);
VERSESPATIALMATH_API void operator_U_2a_U(FVVector3 const& Vector, FVRotation const& Rotation, FVVector3& Output);
VERSESPATIALMATH_API void operator_U_2eInvert_U(FVRotation const& Rotation, FVRotation& Output);
VERSESPATIALMATH_API void operator_U_2eIsFinite_U(FVRotation const& Rotation, TOptional<FVRotation>& Output);
} // namespace verse::SpatialMath
