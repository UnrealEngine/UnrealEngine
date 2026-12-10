// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableGSCantileverScene.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/Deformable/GaussSeidelCorotatedISPC.h"
#include "Chaos/ImplicitQRSVD.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"

#if INTEL_ISPC

namespace ChaosDeformableTests::GSCorotatedISPCPerf
{
	using namespace Chaos;
	using namespace Chaos::Softs;

	constexpr int32 PerfNumIterations = 10;
	constexpr int32 PerfNumRepetitions = 5;
	constexpr int32 PerfNumFramesPerRepetition = 3;

	struct FThreadMode
	{
		const char* Name;
		const TCHAR* DisableParallelFor;
		const TCHAR* MaxNumWorkers;
	};

	const FThreadMode ThreadModes[] =
	{
		{ "SingleThread", TEXT("1"), TEXT("100") },
		{ "16Workers", TEXT("0"), TEXT("16") },
		{ "AllWorkers", TEXT("0"), TEXT("100000") },
	};

	struct FTimingStats
	{
		double Median = 0.;
		double Min = 0.;
		double Max = 0.;
	};

	FTimingStats GetStats(TArray<double> Values)
	{
		Values.Sort();
		return { Values[Values.Num() / 2], Values[0], Values.Last() };
	}
}

// Test: GS corotated cost of one evolution step (GS Apply dominates), scalar vs ISPC rotation and residual/Hessian
// Setup: 10^3 and 20^3-cell cantilevers (6k / 48k tets), x = 0 face pinned, gravity, E = 1e6, 10 GS iterations; single thread, 16 workers
//        and all workers; two warm-up frames, then 5 repetitions of 3 frames, alternating scalar and ISPC
// Verify: Timing only (median [min-max] ms per frame in the output); the ISPC and scalar positions agree after the warm-up
TEST_CASE("DeformablePerfGSCorotatedISPC", "[.][ChaosDeformable][Perf][GaussSeidel][ISPC]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::GSCorotatedISPCPerf;

	const int32 NumCellsPerSide = GENERATE(10, 20);
	const int32 ThreadModeIndex = GENERATE(0, 1, 2);
	const FThreadMode& ThreadMode = ThreadModes[ThreadModeIndex];
	const FScopedCVar SingleThreadCVar(TEXT("p.Chaos.DisablePhysicsParallelFor"), ThreadMode.DisableParallelFor);
	const FScopedCVar MaxNumWorkersCVar(TEXT("p.Chaos.MaxNumWorkers"), ThreadMode.MaxNumWorkers);

	FGSCantileverScene Scenes[2];
	for (int32 ISPCIndex = 0; ISPCIndex < 2; ++ISPCIndex)
	{
		const FScopedCVar ISPCCVar(TEXT("p.Chaos.Deformable.GSCorotated.ISPC"), ISPCIndex ? TEXT("1") : TEXT("0"));
		InitGSCantileverScene(Scenes[ISPCIndex], NumCellsPerSide);
		FCollectionPropertyMutableFacade PropertyCollection(Scenes[ISPCIndex].Collection);
		AdvanceTime(*Scenes[ISPCIndex].Evolution, PropertyCollection, /*NumFrames =*/ 2, PerfNumIterations, DefaultFPS);
	}
	const TArray<FSolverVec3> ScalarPositions = CopySoftBodyParticlePositions(*Scenes[0].Evolution, Scenes[0].SoftBodyId);
	const TArray<FSolverVec3> ISPCPositions = CopySoftBodyParticlePositions(*Scenes[1].Evolution, Scenes[1].SoftBodyId);
	FSolverReal MaxDifference = (FSolverReal)0.;
	for (int32 Index = 0; Index < ScalarPositions.Num(); ++Index)
	{
		MaxDifference = FMath::Max(MaxDifference, (ScalarPositions[Index] - ISPCPositions[Index]).Size());
	}
	INFO("Tets = " << Scenes[0].NumTets << ", max ISPC vs scalar position difference after 2 frames = " << MaxDifference);
	CHECK(MaxDifference < (FSolverReal)1.e-2 * NumCellsPerSide);

	TArray<double> FrameMs[2];
	for (int32 Repetition = 0; Repetition < PerfNumRepetitions; ++Repetition)
	{
		for (int32 ISPCIndex = 0; ISPCIndex < 2; ++ISPCIndex)
		{
			const FScopedCVar ISPCCVar(TEXT("p.Chaos.Deformable.GSCorotated.ISPC"), ISPCIndex ? TEXT("1") : TEXT("0"));
			FCollectionPropertyMutableFacade PropertyCollection(Scenes[ISPCIndex].Collection);
			const double Start = FPlatformTime::Seconds();
			AdvanceTime(*Scenes[ISPCIndex].Evolution, PropertyCollection, PerfNumFramesPerRepetition, PerfNumIterations, DefaultFPS);
			FrameMs[ISPCIndex].Add((FPlatformTime::Seconds() - Start) * 1000. / PerfNumFramesPerRepetition);
		}
	}
	const FTimingStats Scalar = GetStats(FrameMs[0]);
	const FTimingStats Vectorized = GetStats(FrameMs[1]);
	WARN("GSCorotatedCantilever " << NumCellsPerSide << "^3 (" << Scenes[0].NumTets << " tets) " << ThreadMode.Name
		<< ": scalar " << Scalar.Median << " [" << Scalar.Min << "-" << Scalar.Max << "] ms/frame, ISPC " << Vectorized.Median << " [" << Vectorized.Min << "-" << Vectorized.Max
		<< "] ms/frame, speed-up " << Scalar.Median / Vectorized.Median);
}

// Test: Cost of the 3x3 polar rotation alone, scalar ImplicitQRSVD vs the ISPC SVD
// Setup: 1M random unit-Frobenius float matrices, single thread, 5 repetitions alternating scalar and ISPC
// Verify: Timing only (ns per matrix in the output); both paths return finite rotations
TEST_CASE("DeformablePerfGSCorotatedSVD", "[.][ChaosDeformable][Perf][GaussSeidel][ISPC]")
{
	using namespace Chaos;
	using namespace Chaos::Softs;

	constexpr int32 NumMatrices = 1 << 20;
	constexpr int32 NumRepetitions = 5;

	FRandomStream Random(/*Seed =*/ 7);
	TArray<float> RowMajorFs;
	RowMajorFs.SetNumUninitialized(9 * NumMatrices);
	TArray<PMatrix<FSolverReal, 3, 3>> Fs;
	Fs.Reserve(NumMatrices);
	for (int32 Index = 0; Index < NumMatrices; ++Index)
	{
		float SquaredNorm = 0.f;
		for (int32 K = 0; K < 9; ++K)
		{
			RowMajorFs[9 * Index + K] = Random.FRandRange(-1.f, 1.f);
			SquaredNorm += RowMajorFs[9 * Index + K] * RowMajorFs[9 * Index + K];
		}
		PMatrix<FSolverReal, 3, 3>& F = Fs.Emplace_GetRef((FSolverReal)0., (FSolverReal)0., (FSolverReal)0.);
		for (int32 K = 0; K < 9; ++K)
		{
			RowMajorFs[9 * Index + K] /= FMath::Sqrt(SquaredNorm);
			F.SetAt(K / 3, K % 3, RowMajorFs[9 * Index + K]);
		}
	}

	TArray<PMatrix<FSolverReal, 3, 3>> ScalarRotations;
	ScalarRotations.Init(PMatrix<FSolverReal, 3, 3>((FSolverReal)0., (FSolverReal)0., (FSolverReal)0.), NumMatrices);
	TArray<float> ISPCRotations;
	ISPCRotations.SetNumZeroed(9 * NumMatrices);
	for (int32 Repetition = 0; Repetition < NumRepetitions; ++Repetition)
	{
		const double ScalarStart = FPlatformTime::Seconds();
		for (int32 Index = 0; Index < NumMatrices; ++Index)
		{
			PMatrix<FSolverReal, 3, 3> Stretch((FSolverReal)0.);
			Chaos::PolarDecomposition(Fs[Index], ScalarRotations[Index], Stretch);
		}
		const double ScalarNs = (FPlatformTime::Seconds() - ScalarStart) * 1.e9 / NumMatrices;

		const double ISPCStart = FPlatformTime::Seconds();
		REQUIRE(ComputeGSCorotatedSVDISPC(RowMajorFs, {}, {}, {}, ISPCRotations));
		const double ISPCNs = (FPlatformTime::Seconds() - ISPCStart) * 1.e9 / NumMatrices;

		WARN("Repetition " << Repetition << ": ImplicitQRSVD polar " << ScalarNs << " ns/matrix, ISPC SVD + rotation " << ISPCNs << " ns/matrix, speed-up " << ScalarNs / ISPCNs);
	}

	bool bAllFinite = true;
	for (int32 Index = 0; Index < NumMatrices; ++Index)
	{
		for (int32 K = 0; K < 9; ++K)
		{
			bAllFinite &= FMath::IsFinite(ISPCRotations[9 * Index + K]) && FMath::IsFinite(ScalarRotations[Index].GetAt(K / 3, K % 3));
		}
	}
	CHECK(bAllFinite);
}

#endif // INTEL_ISPC
