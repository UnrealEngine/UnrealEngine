// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class FVerseSpatialMathModule : public IModuleInterface
{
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
