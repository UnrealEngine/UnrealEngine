// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Baking/HeadBakeSettings.h"

#include "Baking/CurvatureBakeGPUPrivate.h"
#include "Baking/GraphSteps.h"
#include "Baking/GraphStepsPrivate.h"
#include "Baking/HeadBakeSettingsPrivate.h"

namespace UE::TextureSynthesis::Baking
{
bool FHeadBakeSettings::Validate(FString& OutError) const
{
	const auto Finite = [](double Value) { return FMath::IsFinite(Value); };
	if (SamplesPerAxis < 1 || SamplesPerAxis > 8 || GutterSize < 0 || AORays < 1 || AORays > 1024 || CurvatureSecondaryRays < 1 || CurvatureSecondaryRays > 256)
	{
		OutError = TEXT("The bake needs 1 to 8 samples per axis, 1 to 1024 AO rays, 1 to 256 secondary rays and a gutter that is not negative.");
		return false;
	}
	if (AOResolutionDivisor < 1 || AOResolutionDivisor > 16 || AOSamplesPerAxis < 0 || AOSamplesPerAxis > 8)
	{
		OutError = TEXT("The AO resolution divisor must lie in 1 to 16 and the AO samples per axis in 0 to 8.");
		return false;
	}
	if (CurvatureResolutionDivisor < 1 || CurvatureResolutionDivisor > 16 || CurvatureSamplesPerAxis < 0 || CurvatureSamplesPerAxis > 8)
	{
		OutError = TEXT("The curvature resolution divisor must lie in 1 to 16 and the curvature samples per axis in 0 to 8.");
		return false;
	}
	if (MaskBlurResolutionDivisor < 1 || MaskBlurResolutionDivisor > 16)
	{
		OutError = TEXT("The mask blur resolution divisor must lie in 1 to 16.");
		return false;
	}
	if (!Finite(HeadScale) || HeadScale <= 0.0)
	{
		OutError = TEXT("The head scale must be a positive number.");
		return false;
	}
	if (!Finite(AOHorizonBiasDegrees) || AOHorizonBiasDegrees < 0.0 || AOHorizonBiasDegrees > 90.0 || !Finite(AOFalloffDistanceCm) || AOFalloffDistanceCm < 0.0
		|| !Finite(AOOriginOffsetCm) || AOOriginOffsetCm < 0.0)
	{
		OutError = TEXT("The AO bias must lie in 0 to 90 degrees; the falloff distance and the origin offset must not be negative.");
		return false;
	}
	if (!Finite(CurvatureRingRadiusCm) || CurvatureRingRadiusCm <= 0.0 || !Finite(CurvatureRayOffsetCm) || CurvatureRayOffsetCm < 0.0 || !Finite(CurvatureRayDepthCm)
		|| CurvatureRayDepthCm < 0.0 || CurvatureRayOffsetCm + CurvatureRayDepthCm <= 0.0)
	{
		OutError = TEXT("The curvature ring radius must be positive, the ray offset and depth must not be negative and their sum must be positive.");
		return false;
	}
	if (!Finite(CurvatureConvexBoundPerCm) || CurvatureConvexBoundPerCm <= 0.0 || !Finite(CurvatureConcaveBoundPerCm) || CurvatureConcaveBoundPerCm <= 0.0)
	{
		OutError = TEXT("The curvature bounds must be positive.");
		return false;
	}
	if (!Finite(ReferenceSurfaceAreaCm2) || ReferenceSurfaceAreaCm2 <= 0.0 || !(SizeGuardFail.X <= SizeGuardWarn.X) || !(SizeGuardWarn.X <= SizeGuardWarn.Y)
		|| !(SizeGuardWarn.Y <= SizeGuardFail.Y) || SizeGuardFail.X <= 0.0)
	{
		OutError = TEXT("The size guard needs a positive reference area and the ranges 0 < fail low <= warn low <= warn high <= fail high.");
		return false;
	}
	return true;
}

FHeadSizeMeasures MeasureHeadSize(const FAOBakeMesh& Mesh, const FHeadBakeSettings& Settings)
{
	FHeadSizeMeasures Measures;
	Measures.SurfaceAreaCm2 = ComputeSurfaceArea(Mesh);
	Measures.DiagonalCm = ComputeBoundingBoxDiagonal(Mesh);
	Measures.SizeRatio = FMath::Sqrt(Measures.SurfaceAreaCm2 / Settings.ReferenceSurfaceAreaCm2);
	// The guard reads the size relative to the declared head scale, so that a head of the declared size passes.
	const double Relative = Measures.SizeRatio / Settings.HeadScale;
	if (!FMath::IsFinite(Relative) || Relative < Settings.SizeGuardFail.X || Relative > Settings.SizeGuardFail.Y)
	{
		Measures.Guard = ESizeGuardResult::Fail;
		Measures.GuardMessage = FString::Printf(TEXT("The head size ratio %.6g at head scale %.6g lies outside %.6g to %.6g. A mesh in meters gives about 0.01 and one in millimeters about 10; the bake needs centimeters."),
			Measures.SizeRatio, Settings.HeadScale, Settings.SizeGuardFail.X, Settings.SizeGuardFail.Y);
	}
	else if (Relative < Settings.SizeGuardWarn.X || Relative > Settings.SizeGuardWarn.Y)
	{
		Measures.Guard = ESizeGuardResult::Warn;
		Measures.GuardMessage = FString::Printf(TEXT("The head size ratio %.6g at head scale %.6g lies outside the usual range %.6g to %.6g; the bake lengths stay fixed."),
			Measures.SizeRatio, Settings.HeadScale, Settings.SizeGuardWarn.X, Settings.SizeGuardWarn.Y);
	}
	return Measures;
}

bool ResolveHeadBakeSettings(const FHeadBakeSettings& Settings, FIntPoint AtlasSize, FAOBakeSettings& OutAO, FCurvatureBakeSettings& OutCurvature, FString& OutError)
{
	if (!Settings.Validate(OutError))
	{
		return false;
	}
	if (AtlasSize.X <= 0 || AtlasSize.Y <= 0)
	{
		OutError = TEXT("The bake needs a positive atlas size.");
		return false;
	}
	if (!IsSupportedGPUImageSize(AtlasSize, OutError))
	{
		return false;
	}
	const double Scale = Settings.HeadScale;
	OutAO = FAOBakeSettings();
	OutAO.Width = AtlasSize.X;
	OutAO.Height = AtlasSize.Y;
	OutAO.SamplesPerAxis = Settings.SamplesPerAxis;
	OutAO.NumRays = Settings.AORays;
	OutAO.BiasAngleDegrees = Settings.AOHorizonBiasDegrees;
	// The linear falloff ends every hit at the falloff distance, so the distance limit stays off.
	OutAO.MaxDistance = 0.0f;
	OutAO.AttenuationDistance = static_cast<float>(Settings.AOFalloffDistanceCm * Scale);
	OutAO.OriginOffset = static_cast<float>(Settings.AOOriginOffsetCm * Scale);
	OutAO.GutterSize = Settings.GutterSize;
	OutAO.Seed = Settings.Seed;

	OutCurvature = FCurvatureBakeSettings();
	OutCurvature.Width = AtlasSize.X;
	OutCurvature.Height = AtlasSize.Y;
	OutCurvature.SamplesPerAxis = Settings.SamplesPerAxis;
	OutCurvature.NumSecondaryRays = Settings.CurvatureSecondaryRays;
	OutCurvature.RingRadius = Settings.CurvatureRingRadiusCm * Scale;
	OutCurvature.RayOffset = Settings.CurvatureRayOffsetCm * Scale;
	OutCurvature.RayLength = (Settings.CurvatureRayOffsetCm + Settings.CurvatureRayDepthCm) * Scale;
	// Mean curvature scales with the inverse of the size.
	OutCurvature.ConvexBound = static_cast<float>(Settings.CurvatureConvexBoundPerCm / Scale);
	OutCurvature.ConcaveBound = static_cast<float>(Settings.CurvatureConcaveBoundPerCm / Scale);
	OutCurvature.GutterSize = Settings.GutterSize;
	return true;
}

const TCHAR* LexToString(ESizeGuardResult Result)
{
	switch (Result)
	{
	case ESizeGuardResult::Warn:
		return TEXT("warn");
	case ESizeGuardResult::Fail:
		return TEXT("fail");
	default:
		return TEXT("pass");
	}
}
}
