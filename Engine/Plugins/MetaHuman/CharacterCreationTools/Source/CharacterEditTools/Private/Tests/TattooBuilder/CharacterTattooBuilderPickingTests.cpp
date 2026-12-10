// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Reverse.h"
#include "CharacterTattooBuilderTestUtils.h"
#include "Components/SkinnedMeshComponent.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderCPUPicker.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderPosedPositions.h"
#include "Tools/TattooBuilder/Picking/ICharacterTattooBuilderPicker.h"

/**
 * The picker contract and the CPU backend on synthetic surfaces. Reproduces the prototype's SkinPicking
 * (NearestRegion, MissAndRelease, SeamTie; NonSkinOccludes is the ITF visibility gate) and PickingIndexParity. The GPU backend
 * is compared against this one in Picking.CpuVsGpu (CharacterTattooBuilderPickingBenchmarkTests.cpp).
 */
namespace UE::CharacterEditTools::Tattoo::PickingTests
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;

	/** Transient surface data over explicit triangles (normals +Z, UVs given or (0,0)). */
	UCharacterTattooBuilderSurfaceData* MakeTriangleData(const TArray<FVector3f>& InPositions, const TArray<int32>& InIndices, const TArray<FVector2f>& InUVs = {})
	{
		UCharacterTattooBuilderSurfaceData* Data = NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage(), NAME_None, RF_Transient);
		Data->Positions = InPositions;
		Data->Normals.Init(FVector3f(0.f, 0.f, 1.f), InPositions.Num());
		Data->UV0s = InUVs.Num() == InPositions.Num() ? InUVs : TArray<FVector2f>();
		if (Data->UV0s.IsEmpty())
		{
			Data->UV0s.Init(FVector2f::ZeroVector, InPositions.Num());
		}
		Data->Indices = InIndices;
		Data->Revision = TEXT("test-pick");
		Data->TopologyRevision = TEXT("test-pick-topology");
		Data->GeometryRevision = TEXT("test-pick-geometry");
		FinalizeTestGeometry(Data);
		return Data;
	}

	/** Prototype SkinPlane: one triangle (0,0,z) (2,0,z) (0,2,z), UVs (0,0) (1,0) (0,1). */
	UCharacterTattooBuilderSurfaceData* MakeSkinPlane(float InZ)
	{
		return MakeTriangleData({ FVector3f(0.f, 0.f, InZ), FVector3f(2.f, 0.f, InZ), FVector3f(0.f, 2.f, InZ) }, { 0, 1, 2 },
			{ FVector2f(0.f, 0.f), FVector2f(1.f, 0.f), FVector2f(0.f, 1.f) });
	}

	FCharacterTattooBuilderPickSurface MakeSurface(FName InName, const UCharacterTattooBuilderSurfaceData* InData, USkinnedMeshComponent* InComponent = nullptr)
	{
		FCharacterTattooBuilderPickSurface Surface;
		Surface.Surface = InName;
		Surface.Data = TStrongObjectPtr<const UCharacterTattooBuilderSurfaceData>(InData);
		Surface.Component = InComponent;
		return Surface;
	}

	FRay MakeRay(const FVector& InOrigin, const FVector& InDirection)
	{
		return FRay(InOrigin, InDirection.GetSafeNormal(), /*bDirectionIsNormalized*/ true);
	}

	/** Random rays at a W x H plane around the origin (from above, below and obliquely). */
	TArray<FRay> MakeRandomRays(int32 InCount, double InHalfExtent, int32 InSeed)
	{
		FRandomStream Random(InSeed);
		TArray<FRay> Rays;
		for (int32 Index = 0; Index < InCount; ++Index)
		{
			const FVector Target(Random.FRandRange(-InHalfExtent * 1.1, InHalfExtent * 1.1), Random.FRandRange(-InHalfExtent * 1.1, InHalfExtent * 1.1),
				Random.FRandRange(-2.0, 2.0));
			const FVector Origin = Target + FVector(Random.FRandRange(-30.0, 30.0), Random.FRandRange(-30.0, 30.0), (Index % 4 == 3 ? -1.0 : 1.0) * Random.FRandRange(10.0, 60.0));
			Rays.Add(MakeRay(Origin, Target - Origin));
		}
		return Rays;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderPickingContractTest, "CharacterCreationTools.TattooBuilder.Picking.Contract",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderPickingContractTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::PickingTests;

	// Triangle test: front and back faces hit, |det| < 1e-10 (parallel), t <= 1e-6 and outside rejected.
	{
		const FVector3d A(0.0, 0.0, 0.0);
		const FVector3d B(2.0, 0.0, 0.0);
		const FVector3d C(0.0, 2.0, 0.0);
		double Distance = 0.0;
		FVector3d Barycentric;
		TestTrue(TEXT("Front-face hit"), FCharacterTattooBuilderCPUPicker::IntersectTriangle(FVector3d(0.5, 0.5, 3.0), FVector3d(0, 0, -1), A, B, C, Distance, Barycentric));
		TestEqual(TEXT("Front-face distance"), Distance, 3.0, 1e-12);
		TestTrue(TEXT("Barycentric (1-u-v, u, v)"), Barycentric.Equals(FVector3d(0.5, 0.25, 0.25), 1e-12));
		TestTrue(TEXT("Back-face hit (no culling)"), FCharacterTattooBuilderCPUPicker::IntersectTriangle(FVector3d(0.5, 0.5, -3.0), FVector3d(0, 0, 1), A, B, C, Distance, Barycentric));
		TestFalse(TEXT("Parallel ray rejected (|det| < 1e-10)"), FCharacterTattooBuilderCPUPicker::IntersectTriangle(FVector3d(-1.0, 0.5, 0.0), FVector3d(1, 0, 0), A, B, C, Distance, Barycentric));
		TestFalse(TEXT("Hit behind the origin rejected"), FCharacterTattooBuilderCPUPicker::IntersectTriangle(FVector3d(0.5, 0.5, 3.0), FVector3d(0, 0, 1), A, B, C, Distance, Barycentric));
		TestFalse(TEXT("t <= 1e-6 rejected"), FCharacterTattooBuilderCPUPicker::IntersectTriangle(FVector3d(0.5, 0.5, 5e-7), FVector3d(0, 0, -1), A, B, C, Distance, Barycentric));
		TestTrue(TEXT("t > 1e-6 accepted"), FCharacterTattooBuilderCPUPicker::IntersectTriangle(FVector3d(0.5, 0.5, 2e-6), FVector3d(0, 0, -1), A, B, C, Distance, Barycentric));
		TestFalse(TEXT("Outside the triangle rejected"), FCharacterTattooBuilderCPUPicker::IntersectTriangle(FVector3d(1.5, 1.5, 3.0), FVector3d(0, 0, -1), A, B, C, Distance, Barycentric));
		TestFalse(TEXT("Degenerate triangle rejected"), FCharacterTattooBuilderCPUPicker::IntersectTriangle(FVector3d(0.5, 0.0, 3.0), FVector3d(0, 0, -1), A, B, FVector3d(1.0, 0.0, 0.0), Distance, Barycentric));
	}

	// SkinPicking.NearestRegion: body at z = 0, face at z = 1; the nearest surface wins from either side.
	{
		const TSharedRef<ICharacterTattooBuilderPicker> Picker = MakeTattooBuilderPicker(ECharacterTattooBuilderBackend::CPU);
		TestEqual(TEXT("CPU backend"), Picker->GetBackend(), ECharacterTattooBuilderBackend::CPU);
		Picker->SetSurfaces({ MakeSurface(TEXT("Body"), MakeSkinPlane(0.f)), MakeSurface(TEXT("Face"), MakeSkinPlane(1.f)) });
		FCharacterTattooBuilderSurfaceHit Hit = Picker->PickNow(MakeRay(FVector(0.5, 0.5, 3.0), FVector(0, 0, -1)));
		TestTrue(TEXT("Front ray hits"), Hit.bHit);
		TestEqual(TEXT("Front ray selects the face"), Hit.Surface, FName(TEXT("Face")));
		TestEqual(TEXT("Surface-data triangle"), Hit.Triangle, 0);
		TestEqual(TEXT("Distance"), Hit.Distance, 2.0, 1e-6);
		TestTrue(TEXT("World position"), Hit.WorldPosition.Equals(FVector(0.5, 0.5, 1.0), 1e-6));
		TestTrue(TEXT("Normal faces the ray"), Hit.WorldNormal.Equals(FVector(0, 0, 1), 1e-6));
		TestTrue(TEXT("UV0 at the barycentric"), Hit.UV.Equals(FVector2D(0.25, 0.25), 1e-6));
		TestFalse(TEXT("No host component: reference pose"), Hit.bPosed);
		TestFalse(TEXT("The picker leaves LayerId to the tool"), Hit.LayerId.IsValid());
		Hit = Picker->PickNow(MakeRay(FVector(0.5, 0.5, -3.0), FVector(0, 0, 1)));
		TestEqual(TEXT("Back ray selects the body"), Hit.Surface, FName(TEXT("Body")));
		TestTrue(TEXT("Back ray normal faces the ray"), Hit.WorldNormal.Equals(FVector(0, 0, -1), 1e-6));

		// SkinPicking.MissAndRelease: a miss clears every field.
		Hit = Picker->PickNow(MakeRay(FVector(4.0, 4.0, 3.0), FVector(0, 0, -1)));
		TestFalse(TEXT("Miss"), Hit.bHit);
		TestEqual(TEXT("Miss clears the triangle"), Hit.Triangle, int32(INDEX_NONE));
		TestTrue(TEXT("Miss clears the surface"), Hit.Surface.IsNone());

		// Latest-result query: synchronous on the CPU, the result carries the request id.
		uint64 ResultId = 0;
		TestTrue(TEXT("Pick answers"), Picker->Pick(7, MakeRay(FVector(0.5, 0.5, 3.0), FVector(0, 0, -1)), Hit, ResultId));
		TestEqual(TEXT("Pick result id"), ResultId, uint64(7));
		TestEqual(TEXT("Pick hit"), Hit.Surface, FName(TEXT("Face")));
		TestEqual(TEXT("Reference pose key"), Picker->GetPoseKey(), uint64(0));

		ICharacterTattooBuilderPicker::FPosedPoint PosedPoint;
		TestTrue(TEXT("GetPosedPoint"), Picker->GetPosedPoint({ TEXT("Face"), 0, FVector(0.5, 0.25, 0.25) }, PosedPoint));
		TestTrue(TEXT("GetPosedPoint position"), PosedPoint.Position.Equals(FVector(0.5, 0.5, 1.0), 1e-6));
		TestTrue(TEXT("GetPosedPoint normal (area-weighted vertex normal)"), PosedPoint.Normal.Equals(FVector(0, 0, 1), 1e-6));
		TStaticArray<FVector, 3> Corners;
		TestTrue(TEXT("GetPosedTriangle"), Picker->GetPosedTriangle(TEXT("Body"), 0, Corners));
		TestTrue(TEXT("GetPosedTriangle corner"), Corners[1].Equals(FVector(2.0, 0.0, 0.0), 1e-6));
		TestFalse(TEXT("GetPosedTriangle out of range"), Picker->GetPosedTriangle(TEXT("Body"), 1, Corners));
		TestFalse(TEXT("GetPosedPoint unknown surface"), Picker->GetPosedPoint({ TEXT("Hands"), 0, FVector(1, 0, 0) }, PosedPoint));
	}

	// Outward normals: a surface wound the other way round (UE render meshes) still gets GetPosedPoint normals along its reference
	// (outward) normals, the side PickNow reports when picked from outside (the reference body has inward-wound triangles).
	{
		const TSharedRef<ICharacterTattooBuilderPicker> Picker = MakeTattooBuilderPicker(ECharacterTattooBuilderBackend::CPU);
		Picker->SetSurfaces({ MakeSurface(TEXT("Body"), MakeTriangleData({ FVector3f(0.f, 0.f, 0.f), FVector3f(0.f, 2.f, 0.f), FVector3f(2.f, 0.f, 0.f) }, { 0, 1, 2 })) });
		const FCharacterTattooBuilderSurfaceHit Hit = Picker->PickNow(MakeRay(FVector(0.5, 0.5, 3.0), FVector(0, 0, -1)));
		ICharacterTattooBuilderPicker::FPosedPoint PosedPoint;
		TestTrue(TEXT("Clockwise surface: GetPosedPoint"), Picker->GetPosedPoint({ TEXT("Body"), 0, FVector(0.5, 0.25, 0.25) }, PosedPoint));
		TestTrue(FString::Printf(TEXT("Clockwise surface: GetPosedPoint normal is outward (%s)"), *PosedPoint.Normal.ToString()), PosedPoint.Normal.Equals(FVector(0, 0, 1), 1e-6));
		TestTrue(TEXT("Clockwise surface: GetPosedPoint agrees with PickNow from outside"), Hit.bHit && FVector::DotProduct(PosedPoint.Normal, Hit.WorldNormal) > 0.99);
	}

	// SkinPicking.SeamTie: coincident surfaces -> the earlier one (config order, body before face).
	{
		const TSharedRef<ICharacterTattooBuilderPicker> Picker = MakeTattooBuilderPicker(ECharacterTattooBuilderBackend::CPU);
		Picker->SetSurfaces({ MakeSurface(TEXT("Body"), MakeSkinPlane(0.f)), MakeSurface(TEXT("Face"), MakeSkinPlane(0.f)) });
		TestEqual(TEXT("A tie prefers the earlier surface"), Picker->PickNow(MakeRay(FVector(0.5, 0.5, 3.0), FVector(0, 0, -1))).Surface, FName(TEXT("Body")));
		Picker->SetSurfaces({ MakeSurface(TEXT("Face"), MakeSkinPlane(0.f)), MakeSurface(TEXT("Body"), MakeSkinPlane(0.f)) });
		TestEqual(TEXT("The order decides, not the name"), Picker->PickNow(MakeRay(FVector(0.5, 0.5, 3.0), FVector(0, 0, -1))).Surface, FName(TEXT("Face")));
		Picker->SetSurfaces({});
		TestFalse(TEXT("No surfaces: miss"), Picker->PickNow(MakeRay(FVector(0.5, 0.5, 3.0), FVector(0, 0, -1))).bHit);
	}

	// PickingIndexParity: 2 x 12 x 12 separate triangles + an exact duplicate of triangle 0; BVH = brute force, bit for bit.
	{
		TArray<FVector3f> Positions;
		TArray<FVector2f> UVs;
		TArray<int32> Indices;
		for (int32 Z = 0; Z < 2; ++Z)
		{
			for (int32 X = 0; X < 12; ++X)
			{
				for (int32 Y = 0; Y < 12; ++Y)
				{
					const int32 Start = Positions.Num();
					Positions.Append({ FVector3f(X, Y, Z), FVector3f(X + 1, Y, Z), FVector3f(X, Y + 1, Z) });
					UVs.Append({ FVector2f(0, 0), FVector2f(1, 0), FVector2f(0, 1) });
					Indices.Append({ Start, Start + 1, Start + 2 });
				}
			}
		}
		Indices.Append({ 0, 1, 2 });
		FCharacterTattooBuilderCPUPicker Picker;
		Picker.SetSurfaces({ MakeSurface(TEXT("Body"), MakeTriangleData(Positions, Indices, UVs)) });
		int32 NumHits = 0;
		int32 NumMismatches = 0;
		for (int32 X = -1; X <= 13; ++X)
		{
			for (int32 Y = -1; Y <= 13; ++Y)
			{
				for (const FVector& Direction : { FVector(0, 0, -1), FVector(.01, .01, -1), FVector(0, 0, 1) })
				{
					const FRay Ray = MakeRay(FVector(X + .25, Y + .25, 3), Direction);
					const FCharacterTattooBuilderSurfaceHit Indexed = Picker.PickNow(Ray);
					const FCharacterTattooBuilderSurfaceHit Linear = Picker.PickBruteForce(Ray);
					NumHits += Indexed.bHit ? 1 : 0;
					if (Indexed.bHit != Linear.bHit || Indexed.Triangle != Linear.Triangle || Indexed.Barycentric != Linear.Barycentric || Indexed.Distance != Linear.Distance)
					{
						++NumMismatches;
					}
				}
			}
		}
		TestTrue(FString::Printf(TEXT("Rays hit the grid (%d)"), NumHits), NumHits >= 288);
		TestEqual(TEXT("Indexed = linear (availability, original triangle order, exact barycentric and distance)"), NumMismatches, 0);
		TestEqual(TEXT("The nearer layer wins (z = 1 from above)"), Picker.PickNow(MakeRay(FVector(.25, .25, 3), FVector(0, 0, -1))).Triangle, 144);
		TestEqual(TEXT("The nearer layer distance"), Picker.PickNow(MakeRay(FVector(.25, .25, 3), FVector(0, 0, -1))).Distance, 2.0, 1e-9);
		TestEqual(TEXT("An exact overlap keeps the first triangle (z = 0 from below: 0, not its duplicate 288)"),
			Picker.PickNow(MakeRay(FVector(.25, .25, -3), FVector(0, 0, 1))).Triangle, 0);

		FCharacterTattooBuilderCPUPicker Empty;
		Empty.SetSurfaces({});
		TestFalse(TEXT("Empty index misses"), Empty.PickNow(MakeRay(FVector(0, 0, 3), FVector(0, 0, -1))).bHit);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderPickingCpuMatchesBruteForceTest, "CharacterCreationTools.TattooBuilder.Picking.CpuMatchesBruteForce",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderPickingCpuMatchesBruteForceTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::PickingTests;

	// The BVH query hits the same triangle as a brute-force search on 1 000 random rays (reference pose and posed).
	auto Compare = [this](FCharacterTattooBuilderCPUPicker& InPicker, const TArray<FRay>& InRays, const TCHAR* InLabel)
	{
		int32 NumSame = 0;
		int32 NumHits = 0;
		for (const FRay& Ray : InRays)
		{
			const FCharacterTattooBuilderSurfaceHit Indexed = InPicker.PickNow(Ray);
			const FCharacterTattooBuilderSurfaceHit Brute = InPicker.PickBruteForce(Ray);
			NumHits += Brute.bHit ? 1 : 0;
			NumSame += (Indexed.bHit == Brute.bHit && Indexed.Surface == Brute.Surface && Indexed.Triangle == Brute.Triangle) ? 1 : 0;
		}
		TestTrue(FString::Printf(TEXT("%s: rays hit the surface (%d / %d)"), InLabel, NumHits, InRays.Num()), NumHits > InRays.Num() / 3);
		TestEqual(FString::Printf(TEXT("%s: BVH = brute force on every ray"), InLabel), NumSame, InRays.Num());
	};

	{
		FCharacterTattooBuilderCPUPicker Picker;
		Picker.SetSurfaces({ MakeSurface(TEXT("Body"), MakeGridSurfaceData(48, 48, 0.5f, true, TEXT("pick-grid"))),
			MakeSurface(TEXT("Face"), MakeGridSurfaceData(16, 16, 0.75f, false, TEXT("pick-face"))) });
		Compare(Picker, MakeRandomRays(1000, 12.0, 4242), TEXT("Reference pose"));
	}

#if WITH_EDITOR
	{
		FTestWorldWrapper WorldWrapper;
		if (!TestTrue(TEXT("Test world"), WorldWrapper.CreateTestWorld(EWorldType::Editor)))
		{
			return false;
		}
		FPosedGrid Grid;
		FString Error;
		if (!TestTrue(FString::Printf(TEXT("MakePosedGridComponent (%s)"), *Error), MakePosedGridComponent(WorldWrapper.GetTestWorld(), Grid, Error, 24, 24, 0.8f)))
		{
			return false;
		}
		SetPosedGridBend(Grid, FRotator(35.0, 0.0, 10.0));
		FCharacterTattooBuilderCPUPicker Picker;
		Picker.SetSurfaces({ MakeSurface(TEXT("Body"), Grid.SurfaceData, Grid.Component) });
		Compare(Picker, MakeRandomRays(1000, 9.6, 777), TEXT("Posed grid"));
		TestTrue(TEXT("Posed hits are posed"), Picker.PickNow(MakeRay(FVector(-3.0, 0.3, 10.0), FVector(0, 0, -1))).bPosed);
		Grid.Component->UnregisterComponent();
	}
#endif
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderPickingPosedTransformsTest, "CharacterCreationTools.TattooBuilder.Picking.PosedTransforms",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderPickingPosedTransformsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::PickingTests;

	FTestWorldWrapper WorldWrapper;
	if (!TestTrue(TEXT("Test world"), WorldWrapper.CreateTestWorld(EWorldType::Editor)))
	{
		return false;
	}
	FPosedGrid Grid;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("MakePosedGridComponent (%s)"), *Error), MakePosedGridComponent(WorldWrapper.GetTestWorld(), Grid, Error)))
	{
		return false;
	}
	FText Reason;
	TestTrue(FString::Printf(TEXT("The posed grid can be CPU-skinned (%s)"), *Reason.ToString()), FCharacterTattooBuilderPosedPositions::CanSkinOnCPU(Grid.Component, Reason));

	const TSharedRef<ICharacterTattooBuilderPicker> Picker = MakeTattooBuilderPicker(ECharacterTattooBuilderBackend::CPU);
	Picker->SetSurfaces({ MakeSurface(TEXT("Body"), Grid.SurfaceData, Grid.Component) });

	// Reference pose (bones at identity): the posed grid equals the surface data.
	const FRay Down = MakeRay(FVector(5.0 + 1.25, 1.25, 20.0), FVector(0, 0, -1));
	const FCharacterTattooBuilderSurfaceHit Rest = Picker->PickNow(Down);
	TestTrue(TEXT("Rest: hit"), Rest.bHit);
	TestTrue(TEXT("Rest: posed (host component)"), Rest.bPosed);
	TestTrue(TEXT("Rest: on the plane"), Rest.WorldPosition.Equals(FVector(6.25, 1.25, 0.0), 1e-3));
	{
		ICharacterTattooBuilderPicker::FPosedPoint RestPoint;
		TestTrue(TEXT("Rest: GetPosedPoint"), Picker->GetPosedPoint({ TEXT("Body"), Rest.Triangle, Rest.Barycentric }, RestPoint));
		TestTrue(FString::Printf(TEXT("Rest: GetPosedPoint normal is the outward reference normal (%s)"), *RestPoint.Normal.ToString()), RestPoint.Normal.Equals(FVector(0, 0, 1), 1e-3));
	}
	const uint64 RestKey = Picker->GetPoseKey();
	TestNotEqual(TEXT("Posed key is not the reference key"), RestKey, uint64(0));

	// Bend the right half up by 45 degrees around the Y axis through the origin: the same surface point moves to (x cos, y, x sin).
	SetPosedGridBend(Grid, FRotator(45.0, 0.0, 0.0));
	const FCharacterTattooBuilderSurfaceHit BentMiss = Picker->PickNow(Down);
	const uint64 BentKey = Picker->GetPoseKey();
	TestNotEqual(TEXT("The pose key changes with the bone pose"), BentKey, RestKey);
	const double Cos = FMath::Cos(FMath::DegreesToRadians(45.0));
	const double Sin = FMath::Sin(FMath::DegreesToRadians(45.0));
	const FVector Moved(6.25 * Cos, 1.25, 6.25 * Sin * (BentMiss.bHit && BentMiss.WorldPosition.Z < 0.0 ? -1.0 : 1.0));
	// Shoot at the moved point along the plane normal of the bent half.
	TStaticArray<FVector, 3> Corners;
	if (!TestTrue(TEXT("GetPosedTriangle of the rest hit"), Picker->GetPosedTriangle(TEXT("Body"), Rest.Triangle, Corners)))
	{
		return false;
	}
	const FVector BentNormal = FVector::CrossProduct(Corners[1] - Corners[0], Corners[2] - Corners[0]).GetSafeNormal();
	const FVector BentPoint = Corners[0] * Rest.Barycentric.X + Corners[1] * Rest.Barycentric.Y + Corners[2] * Rest.Barycentric.Z;
	TestTrue(FString::Printf(TEXT("The bent point moved with the bone (%s, expected %s or mirrored)"), *BentPoint.ToString(), *Moved.ToString()),
		FMath::IsNearlyEqual(BentPoint.X, 6.25 * Cos, 1e-2) && FMath::IsNearlyEqual(FMath::Abs(BentPoint.Z), 6.25 * Sin, 1e-2));
	const FCharacterTattooBuilderSurfaceHit Bent = Picker->PickNow(MakeRay(BentPoint + BentNormal * 15.0, -BentNormal));
	TestTrue(TEXT("Bent: hit"), Bent.bHit);
	TestEqual(TEXT("Bent: the same surface triangle"), Bent.Triangle, Rest.Triangle);
	TestTrue(TEXT("Bent: the same barycentric"), Bent.Barycentric.Equals(Rest.Barycentric, 1e-3));
	TestTrue(TEXT("Bent: posed world position"), Bent.WorldPosition.Equals(BentPoint, 1e-3));
	TestTrue(TEXT("Bent: the authoring UV0 does not move"), Bent.UV.Equals(Rest.UV, 1e-5));
	ICharacterTattooBuilderPicker::FPosedPoint PosedPoint;
	TestTrue(TEXT("GetPosedPoint"), Picker->GetPosedPoint({ TEXT("Body"), Rest.Triangle, Rest.Barycentric }, PosedPoint));
	TestTrue(TEXT("GetPosedPoint = bent point"), PosedPoint.Position.Equals(BentPoint, 1e-3));
	TestTrue(TEXT("GetPosedPoint normal follows the bend"), FVector::DotProduct(PosedPoint.Normal, BentNormal) > 0.99);

	// The left half (Root bone) does not move.
	const FCharacterTattooBuilderSurfaceHit Left = Picker->PickNow(MakeRay(FVector(-6.25, -1.25, 20.0), FVector(0, 0, -1)));
	TestTrue(TEXT("Left half stays on the plane"), Left.bHit && FMath::IsNearlyZero(Left.WorldPosition.Z, 1e-3));

	// Latest wins: a tick launches the rebuild; Pick keeps answering (on the previous or the new pose), and after a flush the newest pose is used.
	SetPosedGridBend(Grid, FRotator(-30.0, 0.0, 0.0));
	Picker->Tick();
	FCharacterTattooBuilderSurfaceHit Interim;
	uint64 ResultId = 0;
	TestTrue(TEXT("Pick answers while the new pose is being built"), Picker->Pick(1, Down, Interim, ResultId));
	SetPosedGridBend(Grid, FRotator(20.0, 0.0, 0.0));
	Picker->Tick();
	Picker->PickNow(Down);
	TStaticArray<FVector, 3> Latest;
	Picker->GetPosedTriangle(TEXT("Body"), Rest.Triangle, Latest);
	const FVector LatestPoint = Latest[0] * Rest.Barycentric.X + Latest[1] * Rest.Barycentric.Y + Latest[2] * Rest.Barycentric.Z;
	TestTrue(FString::Printf(TEXT("After a flush the newest pose is published (%s)"), *LatestPoint.ToString()),
		FMath::IsNearlyEqual(LatestPoint.X, 6.25 * FMath::Cos(FMath::DegreesToRadians(20.0)), 1e-2));
	const uint64 LatestKey = Picker->GetPoseKey();
	TestNotEqual(TEXT("The newest pose has its own key"), LatestKey, BentKey);

	// The component transform is part of the pose key and moves the hits.
	Grid.Component->SetWorldLocation(FVector(0.0, 0.0, 10.0));
	const FCharacterTattooBuilderSurfaceHit Lifted = Picker->PickNow(MakeRay(FVector(-6.25, -1.25, 30.0), FVector(0, 0, -1)));
	TestTrue(TEXT("Component transform moves the hit"), Lifted.bHit && FMath::IsNearlyEqual(Lifted.WorldPosition.Z, 10.0, 1e-3));
	TestNotEqual(TEXT("Component transform changes the pose key"), Picker->GetPoseKey(), LatestKey);
	TestEqual(TEXT("Same pose, same key"), FCharacterTattooBuilderPosedPositions::ComputePoseKey(Grid.Component),
		FCharacterTattooBuilderPosedPositions::ComputePoseKey(Grid.Component));

	// A reflected component transform reverses triangle winding; outward posed-point normals must retain the reference orientation.
	SetPosedGridBend(Grid, FRotator::ZeroRotator);
	Grid.Component->SetWorldScale3D(FVector(-1.0, 1.0, 1.0));
	Picker->PickNow(MakeRay(FVector(-6.25, -1.25, 30.0), FVector(0, 0, -1)));
	TestTrue(TEXT("Reflected component: GetPosedPoint"), Picker->GetPosedPoint({ TEXT("Body"), Rest.Triangle, Rest.Barycentric }, PosedPoint));
	TestTrue(FString::Printf(TEXT("Reflected component: outward normal (%s)"), *PosedPoint.Normal.ToString()), PosedPoint.Normal.Equals(FVector(0, 0, 1), 1e-3));
	Grid.Component->SetWorldScale3D(FVector::OneVector);
	Picker->PickNow(MakeRay(FVector(6.25, -1.25, 30.0), FVector(0, 0, -1)));

	// Surface data stored in another DDC producer's render order (same content) is bound by UV0 + topology at runtime and
	// picks exactly like the data in this mesh's order.
	{
		UCharacterTattooBuilderSurfaceData* Reordered = DuplicateObject<UCharacterTattooBuilderSurfaceData>(Grid.SurfaceData, GetTransientPackage());
		Algo::Reverse(Reordered->RenderVertexIndices);
		Algo::Reverse(Reordered->TriangleIds);
		const TSharedRef<ICharacterTattooBuilderPicker> ReorderedPicker = MakeTattooBuilderPicker(ECharacterTattooBuilderBackend::CPU);
		ReorderedPicker->SetSurfaces({ MakeSurface(TEXT("Body"), Reordered, Grid.Component) });
		const FRay Probe = MakeRay(FVector(-6.25, -1.25, 30.0), FVector(0, 0, -1));
		const FCharacterTattooBuilderSurfaceHit Expected = Picker->PickNow(Probe);
		const FCharacterTattooBuilderSurfaceHit Got = ReorderedPicker->PickNow(Probe);
		TestTrue(TEXT("Reordered data: posed hit"), Got.bHit && Got.bPosed);
		TestTrue(FString::Printf(TEXT("Reordered data: the same hit (%s vs %s)"), *Got.WorldPosition.ToString(), *Expected.WorldPosition.ToString()),
			Got.Triangle == Expected.Triangle && Got.WorldPosition.Equals(Expected.WorldPosition, 1e-4));
		TStaticArray<FVector, 3> Corners0;
		TStaticArray<FVector, 3> Corners1;
		const bool bGotCorners = Picker->GetPosedTriangle(TEXT("Body"), Rest.Triangle, Corners0)
			&& ReorderedPicker->GetPosedTriangle(TEXT("Body"), Rest.Triangle, Corners1);
		if (!TestTrue(TEXT("Reordered data: both posed triangles are available"), bGotCorners))
		{
			return false;
		}
		TestTrue(TEXT("Reordered data: the same posed triangle"), Corners0[0].Equals(Corners1[0], 1e-4)
			&& Corners0[1].Equals(Corners1[1], 1e-4) && Corners0[2].Equals(Corners1[2], 1e-4));
	}

	// Without a component the reference pose is used in reference space (identity), bPosed = false.
	Picker->SetSurfaces({ MakeSurface(TEXT("Body"), Grid.SurfaceData) });
	const FCharacterTattooBuilderSurfaceHit Reference = Picker->PickNow(Down);
	TestTrue(TEXT("Reference: hit on the data plane"), Reference.bHit && FMath::IsNearlyZero(Reference.WorldPosition.Z, 1e-4));
	TestFalse(TEXT("Reference: not posed"), Reference.bPosed);
	Grid.Component->UnregisterComponent();
	return true;
}
#endif // WITH_EDITOR

#endif // WITH_DEV_AUTOMATION_TESTS
