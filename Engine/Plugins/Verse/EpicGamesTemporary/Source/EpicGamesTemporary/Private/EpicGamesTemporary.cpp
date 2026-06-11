// Copyright Epic Games, Inc. All Rights Reserved.

#include "EpicGamesTemporary.h"

#include "SpatialMath/Rotation.h"
#include "SpatialMath/Rotation_Deprecated.h"
#include "SpatialMath/Transform.h"
#include "SpatialMath/Transform_Deprecated.h"
#include "SpatialMath/Vector2.h"
#include "SpatialMath/Vector2i.h"
#include "SpatialMath/Vector3.h"
#include "SpatialMath/Vector3_Deprecated.h"

#include "EpicGamesTemporary.gen.h"
#include "EpicGamesTemporary.SpatialMath.gen.h"

#include "EpicGamesTemporary.gen.ipp"
#include "EpicGamesTemporary.SpatialMath.gen.ipp"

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

namespace SpatialMath
{

void InternalFromUnrealEngineVector3(vector3 const& InVector3, FVVector3& OutVector3)
{
	OutVector3.Forward = InVector3.X;
	// Only flipping the sign when the value is != 0 as we do not want to introduce unnecessary -0.0
	OutVector3.Left = InVector3.Y != 0.0 ? -InVector3.Y : 0.0;
	OutVector3.Up = InVector3.Z;
}

void InternalFromScalarUnrealEngineVector3(vector3 const& InVector3, FVVector3& OutVector3)
{
	OutVector3.Forward = InVector3.X;
	OutVector3.Left = InVector3.Y;
	OutVector3.Up = InVector3.Z;
}

void InternalFromUnrealEngineRotation(rotation const& InRotation, FVRotation& OutRotation)
{
	OutRotation.Quaternion = InRotation.Quaternion;
}

void InternalFromUnrealEngineTransform(transform const& InTransform, FVTransform& OutTransform)
{
	InternalFromUnrealEngineVector3(InTransform.Translation, OutTransform.Translation);
	InternalFromUnrealEngineRotation(InTransform.Rotation, OutTransform.Rotation);
	InternalFromScalarUnrealEngineVector3(InTransform.Scale, OutTransform.Scale);
}

void InternalFromVerseVector3(FVVector3 const& InVector3, vector3& OutVector3)
{
	OutVector3.X = InVector3.Forward;
	// Only flipping the sign when the value is != 0 as we do not want to introduce unnecessary -0.0
	OutVector3.Y = InVector3.Left != 0.0 ? -InVector3.Left : 0.0;
	OutVector3.Z = InVector3.Up;
}

void InternalFromScalarVerseVector3(FVVector3 const& InVector3, vector3& OutVector3)
{
	OutVector3.X = InVector3.Forward;
	OutVector3.Y = InVector3.Left;
	OutVector3.Z = InVector3.Up;
}

void InternalFromVerseRotation(FVRotation const& InRotation, rotation& OutRotation)
{
	OutRotation.Quaternion = InRotation.Quaternion;
}

void InternalFromVerseTransform(FVTransform const& InTransform, transform& OutTransform)
{
	InternalFromVerseVector3(InTransform.Translation, OutTransform.Translation);
	InternalFromVerseRotation(InTransform.Rotation, OutTransform.Rotation);
	InternalFromScalarVerseVector3(InTransform.Scale, OutTransform.Scale);
}

} // namespace SpatialMath

} // namespace verse
