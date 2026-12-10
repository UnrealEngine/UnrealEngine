// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EpicGamesTemporary.h"

#include "SpatialMath/Rotation.h"
#include "SpatialMath/Rotation_Deprecated.h"
#include "SpatialMath/Transform.h"
#include "SpatialMath/Transform_Deprecated.h"
#include "SpatialMath/Vector3.h"
#include "SpatialMath/Vector3_Deprecated.h"
#include "UI/Vector2.h"
#include "UI/Vector2i.h"

#include "EpicGamesTemporary.gen.h"
#include "EpicGamesTemporary.SpatialMath.gen.h"
#include "EpicGamesTemporary.SpatialMath.SpatialMathInternal.gen.h"

#include "EpicGamesTemporary.gen.ipp"
#include "EpicGamesTemporary.SpatialMath.gen.ipp"
#include "EpicGamesTemporary.SpatialMath.SpatialMathInternal.gen.ipp"

#include "AutoRTFM.h"

#define LOCTEXT_NAMESPACE "FEpicGamesTemporaryModule"

void FEpicGamesTemporaryModule::StartupModule()
{
	// This code will execute after your module is loaded into memory; the exact timing is specified in the .uplugin file per-module
}

void FEpicGamesTemporaryModule::ShutdownModule()
{
	// This function may be called during shutdown to clean up your module.  For modules that support dynamic reloading,
	// we call this function before unloading the module.
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FEpicGamesTemporaryModule, EpicGamesTemporary)

TArray<FVerseValue> verse::Temporary::SortBy(TArray<FVerseValue> const& Array, TVerseFunction<void(FDecidesContext, FVerseValue const&, FVerseValue const&)> Less)
{
	TArray<FVerseValue> Result = Array;
	bool bRuntimeErred = false;
	Algo::StableSort(Result, [&Less, &bRuntimeErred](const FVerseValue& Left, const FVerseValue& Right)
	{
		if (bRuntimeErred)
		{
			return false;
		}
		TIfNoRuntimeError<TOptional<EVerseTrue>> Result = Less.TransactThenInvoke(verse::FExecutionContext::GetActiveContext(), Left, Right);
		if (!Result)
		{
			bRuntimeErred = true;
			return false;
		}
		return Result->IsSet();
	});
	return Result;
}

namespace verse
{

namespace SpatialMathInternal
{

void FromUnrealEngineVector3(vector3 const& InVector3, FVVector3& OutVector3)
{
	OutVector3.Forward = InVector3.X;
	// Only flipping the sign when the value is != 0 as we do not want to introduce unnecessary -0.0
	OutVector3.Left = InVector3.Y != 0.0 ? -InVector3.Y : 0.0;
	OutVector3.Up = InVector3.Z;
}

void FromScalarUnrealEngineVector3(vector3 const& InVector3, FVVector3& OutVector3)
{
	OutVector3.Forward = InVector3.X;
	OutVector3.Left = InVector3.Y;
	OutVector3.Up = InVector3.Z;
}

void FromUnrealEngineRotation(rotation const& InRotation, FVRotation& OutRotation)
{
	OutRotation.Quaternion = InRotation.Quaternion;
}

void FromUnrealEngineTransform(transform const& InTransform, FVTransform& OutTransform)
{
	FromUnrealEngineVector3(InTransform.Translation, OutTransform.Translation);
	FromUnrealEngineRotation(InTransform.Rotation, OutTransform.Rotation);
	FromScalarUnrealEngineVector3(InTransform.Scale, OutTransform.Scale);
}

void FromVerseVector3(FVVector3 const& InVector3, vector3& OutVector3)
{
	OutVector3.X = InVector3.Forward;
	// Only flipping the sign when the value is != 0 as we do not want to introduce unnecessary -0.0
	OutVector3.Y = InVector3.Left != 0.0 ? -InVector3.Left : 0.0;
	OutVector3.Z = InVector3.Up;
}

void FromScalarVerseVector3(FVVector3 const& InVector3, vector3& OutVector3)
{
	OutVector3.X = InVector3.Forward;
	OutVector3.Y = InVector3.Left;
	OutVector3.Z = InVector3.Up;
}

void FromVerseRotation(FVRotation const& InRotation, rotation& OutRotation)
{
	OutRotation.Quaternion = InRotation.Quaternion;
}

void FromVerseTransform(FVTransform const& InTransform, transform& OutTransform)
{
	FromVerseVector3(InTransform.Translation, OutTransform.Translation);
	FromVerseRotation(InTransform.Rotation, OutTransform.Rotation);
	FromScalarVerseVector3(InTransform.Scale, OutTransform.Scale);
}

} // namespace SpatialMathInternal

} // namespace verse
