// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableGSCantileverScene.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/Deformable/GaussSeidelCorotatedConstraints.h"
#include "Chaos/Deformable/GaussSeidelCorotatedISPC.h"
#include "Chaos/ImplicitQRSVD.h"
#include "Math/RandomStream.h"

#if INTEL_ISPC

namespace ChaosDeformableTests::GSCorotatedISPC
{
	using namespace Chaos;
	using namespace Chaos::Softs;

	const TCHAR* const ISPCCVarName = TEXT("p.Chaos.Deformable.GSCorotated.ISPC");

	using FSolverMatrix33 = Chaos::PMatrix<FSolverReal, 3, 3>;
	using FDoubleMatrix33 = Chaos::PMatrix<double, 3, 3>;

	// Row-major 3x3 in double, the layout of ComputeGSCorotatedSVDISPC
	struct FRowMajor33
	{
		double M[9] = { 0., 0., 0., 0., 0., 0., 0., 0., 0. };

		double& operator()(int32 Row, int32 Col) { return M[3 * Row + Col]; }
		double operator()(int32 Row, int32 Col) const { return M[3 * Row + Col]; }
	};

	FRowMajor33 Multiply(const FRowMajor33& A, const FRowMajor33& B)
	{
		FRowMajor33 Result;
		for (int32 Row = 0; Row < 3; ++Row)
		{
			for (int32 Col = 0; Col < 3; ++Col)
			{
				for (int32 K = 0; K < 3; ++K)
				{
					Result(Row, Col) += A(Row, K) * B(K, Col);
				}
			}
		}
		return Result;
	}

	FRowMajor33 Transpose(const FRowMajor33& A)
	{
		FRowMajor33 Result;
		for (int32 Row = 0; Row < 3; ++Row)
		{
			for (int32 Col = 0; Col < 3; ++Col)
			{
				Result(Row, Col) = A(Col, Row);
			}
		}
		return Result;
	}

	double Determinant(const FRowMajor33& A)
	{
		return A(0, 0) * (A(1, 1) * A(2, 2) - A(1, 2) * A(2, 1)) - A(0, 1) * (A(1, 0) * A(2, 2) - A(1, 2) * A(2, 0)) + A(0, 2) * (A(1, 0) * A(2, 1) - A(1, 1) * A(2, 0));
	}

	double GetMaxAbsDifference(const FRowMajor33& A, const FRowMajor33& B)
	{
		double Result = 0.;
		for (int32 Index = 0; Index < 9; ++Index)
		{
			Result = FMath::Max(Result, FMath::Abs(A.M[Index] - B.M[Index]));
		}
		return Result;
	}

	FRowMajor33 MakeDiagonal(double Sigma0, double Sigma1, double Sigma2)
	{
		FRowMajor33 Result;
		Result(0, 0) = Sigma0;
		Result(1, 1) = Sigma1;
		Result(2, 2) = Sigma2;
		return Result;
	}

	double GetOrthogonalityError(const FRowMajor33& A)
	{
		return GetMaxAbsDifference(Multiply(A, Transpose(A)), MakeDiagonal(1., 1., 1.));
	}

	FRowMajor33 MakeRandomRotation(FRandomStream& Random)
	{
		const FQuat4d Quat = FQuat4d(Random.FRandRange(-1.f, 1.f), Random.FRandRange(-1.f, 1.f), Random.FRandRange(-1.f, 1.f), Random.FRandRange(-1.f, 1.f)).GetNormalized();
		const FVector3d Axes[3] = { Quat.GetAxisX(), Quat.GetAxisY(), Quat.GetAxisZ() };
		FRowMajor33 Result;
		for (int32 Row = 0; Row < 3; ++Row)
		{
			for (int32 Col = 0; Col < 3; ++Col)
			{
				Result(Row, Col) = Axes[Col][Row];
			}
		}
		return Result;
	}

	FRowMajor33 RoundToFloat(const FRowMajor33& A)
	{
		FRowMajor33 Result;
		for (int32 Index = 0; Index < 9; ++Index)
		{
			Result.M[Index] = (double)(float)A.M[Index];
		}
		return Result;
	}

	struct FSVDCase
	{
		const char* Name;
		double Sigma[3];
		// False when the rotation is not unique (repeated singular value magnitudes with det F < 0); only the factor properties are checked
		bool bHasUniqueRotation;
	};

	// Ra diag(Sigma) Rb; a negative Sigma marks an inverted element
	const FSVDCase SVDCases[] =
	{
		{ "NearRest", { 1.001, 0.9995, 1.0002 }, true },
		{ "NearlyEqualSigma", { 1., 1. + 1.e-5, 1. - 1.e-5 }, true },
		{ "Stretch10x", { 10., 1., 0.8 }, true },
		{ "Sigma3_1e-4", { 1.2, 0.8, 1.e-4 }, true },
		{ "Sigma3_0", { 1.2, 0.8, 0. }, true },
		{ "OneAxisInverted", { 1.2, 0.9, -0.5 }, true },
		{ "AllNegative", { -1.5, -1., -0.6 }, true },
		{ "ExactReflection", { 1., 1., -1. }, false },
	};

	struct FSVDSample
	{
		const char* Name;
		FRowMajor33 F;
		bool bHasUniqueRotation;
	};

	TArray<FSVDSample> MakeSVDSamples(FRandomStream& Random, int32 NumRandom, int32 NumRotationsPerCase)
	{
		TArray<FSVDSample> Samples;
		for (int32 Index = 0; Index < NumRandom; ++Index)
		{
			FRowMajor33 F;
			double SquaredNorm = 0.;
			for (int32 K = 0; K < 9; ++K)
			{
				F.M[K] = Random.FRandRange(-1.f, 1.f);
				SquaredNorm += F.M[K] * F.M[K];
			}
			for (int32 K = 0; K < 9; ++K)
			{
				F.M[K] /= FMath::Sqrt(SquaredNorm);
			}
			Samples.Add({ "RandomUnitFrobenius", RoundToFloat(F), true });
		}
		for (const FSVDCase& Case : SVDCases)
		{
			const FRowMajor33 Sigma = MakeDiagonal(Case.Sigma[0], Case.Sigma[1], Case.Sigma[2]);
			Samples.Add({ Case.Name, RoundToFloat(Sigma), Case.bHasUniqueRotation });
			for (int32 Index = 0; Index < NumRotationsPerCase; ++Index)
			{
				Samples.Add({ Case.Name, RoundToFloat(Multiply(Multiply(MakeRandomRotation(Random), Sigma), MakeRandomRotation(Random))), Case.bHasUniqueRotation });
			}
		}
		return Samples;
	}

	FSolverMatrix33 ToMatrix(const FRowMajor33& RowMajor)
	{
		FSolverMatrix33 Result((FSolverReal)0., (FSolverReal)0., (FSolverReal)0.);
		for (int32 Row = 0; Row < 3; ++Row)
		{
			for (int32 Col = 0; Col < 3; ++Col)
			{
				Result.SetAt(Row, Col, (FSolverReal)RowMajor(Row, Col));
			}
		}
		return Result;
	}

	FSolverReal GetSignedVolume(const FSolverParticlesRange& Particles, const TVec4<int32>& Tet)
	{
		const FSolverVec3 X0 = Particles.GetX(Tet[0]);
		return FSolverVec3::DotProduct(FSolverVec3::CrossProduct(Particles.GetX(Tet[1]) - X0, Particles.GetX(Tet[2]) - X0), Particles.GetX(Tet[3]) - X0) / (FSolverReal)6.;
	}

	struct FInversionRecoveryResult
	{
		TArray<FSolverVec3> Positions;
		FSolverReal MinVolumeRatio = (FSolverReal)0.;
		FSolverReal MaxVolumeRatio = (FSolverReal)0.;
	};

	// Unit cube flesh body (suite defaults for stiffness, mass and frame rate), mirrored and squashed to half height through its
	// base so every tet starts inverted (det F = -0.5), then simulated without gravity or pins
	FInversionRecoveryResult RunInversionRecovery(bool bEnableISPC, int32 NumFrames)
	{
		const FScopedCVar ISPCCVar(ISPCCVarName, bEnableISPC ? TEXT("1") : TEXT("0"));

		TSharedPtr<FManagedArrayCollection> Collection = CreateZeroDampingCollection();
		FCollectionPropertyMutableFacade PropertyCollection(Collection);
		TUniquePtr<FDeformableEvolution> Evolution = InitDeformableEvolution(PropertyCollection);
		TArray<TVec4<int32>> TetMesh;
		const int32 SoftBodyId = InitCubeSoftBody(TetMesh, *Evolution, DefaultGroupId);
		FSolverParticlesRange Particles = Evolution->GetSoftBodyParticlesRange(SoftBodyId);

		TArray<FSolverReal> RestVolumes;
		for (const TVec4<int32>& Tet : TetMesh)
		{
			RestVolumes.Add(GetSignedVolume(Particles, Tet));
		}

		FGSFleshSetup Setup;
		Setup.GSMainConstraint = MakeShared<FGaussSeidelMainConstraints>(Particles, /*bDoQuasistatics =*/ false, /*bDoSOR =*/ true, /*OmegaSOR =*/ (FSolverReal)1.6);
		AddGSCorotatedToSetup(Setup, Particles, TetMesh, DefaultStiffness);
		AddGSCorotatedBatchToSetup(Setup);
		RegisterGSSetupOnEvolution(*Evolution, SoftBodyId, Setup);

		TArray<FSolverVec3> InvertedPositions = CopySoftBodyParticlePositions(*Evolution, SoftBodyId);
		for (FSolverVec3& Position : InvertedPositions)
		{
			Position.Z *= (FSolverReal)-0.5;
		}
		ResetSoftBody(*Evolution, SoftBodyId, InvertedPositions);
		ResetStartPose(Particles);

		AdvanceTime(*Evolution, PropertyCollection, NumFrames, DefaultNumIterations, DefaultFPS);

		FInversionRecoveryResult Result;
		Result.Positions = CopySoftBodyParticlePositions(*Evolution, SoftBodyId);
		Result.MinVolumeRatio = TNumericLimits<FSolverReal>::Max();
		Result.MaxVolumeRatio = -TNumericLimits<FSolverReal>::Max();
		for (int32 TetIndex = 0; TetIndex < TetMesh.Num(); ++TetIndex)
		{
			const FSolverReal VolumeRatio = GetSignedVolume(Particles, TetMesh[TetIndex]) / RestVolumes[TetIndex];
			Result.MinVolumeRatio = FMath::Min(Result.MinVolumeRatio, VolumeRatio);
			Result.MaxVolumeRatio = FMath::Max(Result.MaxVolumeRatio, VolumeRatio);
		}
		return Result;
	}
}

// Test: The ISPC 3x3 SVD gives proper-rotation factors, and its Sigma and R match ImplicitQRSVD in double
// Setup: 256 random unit-Frobenius matrices, plus Ra diag(Sigma) Rb with 32 random rotation pairs for: near rest, nearly equal Sigma,
//        10x stretch, Sigma3 = 1e-4 and 0, one axis inverted, all three Sigma negative, an exact reflection; all inputs rounded to float
// Verify: det U = det V = det R = 1, orthonormal U, V, R, U diag(Sigma) V^T = F, sign(Sigma3) = sign(det F), and Sigma and R against
//         Chaos::SingularValueDecomposition / PolarDecomposition<double> (R skipped when it is not unique or is ill-conditioned)
TEST_CASE("DeformableGSCorotatedISPCSVD", "[ChaosDeformable][GaussSeidel][ISPC][unit]")
{
	using namespace ChaosDeformableTests::GSCorotatedISPC;

	FRandomStream Random(/*Seed =*/ 1234);
	const TArray<FSVDSample> Samples = MakeSVDSamples(Random, /*NumRandom =*/ 256, /*NumRotationsPerCase =*/ 32);
	const int32 NumSamples = Samples.Num();

	TArray<float> Fs, Us, Sigmas, Vs, Rotations;
	Fs.SetNumUninitialized(9 * NumSamples);
	for (int32 Index = 0; Index < NumSamples; ++Index)
	{
		for (int32 K = 0; K < 9; ++K)
		{
			Fs[9 * Index + K] = (float)Samples[Index].F.M[K];
		}
	}
	Us.SetNumZeroed(9 * NumSamples);
	Sigmas.SetNumZeroed(3 * NumSamples);
	Vs.SetNumZeroed(9 * NumSamples);
	Rotations.SetNumZeroed(9 * NumSamples);
	REQUIRE(ComputeGSCorotatedSVDISPC(Fs, Us, Sigmas, Vs, Rotations));

	constexpr double FactorTolerance = 1.e-4;
	constexpr double ReconstructionTolerance = 1.e-4;
	constexpr double SigmaTolerance = 1.e-4;
	constexpr double RotationTolerance = 1.e-4;
	// The rotation's sensitivity to the input grows as 1 / (sigma_2 + sigma_3); below this sum float inputs no longer pin it down to RotationTolerance
	constexpr double MinRotationConditioning = 1.e-2;

	for (int32 Index = 0; Index < NumSamples; ++Index)
	{
		const FSVDSample& Sample = Samples[Index];
		INFO("Case " << Sample.Name << ", sample " << Index);
		FRowMajor33 U, V, R;
		for (int32 K = 0; K < 9; ++K)
		{
			U.M[K] = Us[9 * Index + K];
			V.M[K] = Vs[9 * Index + K];
			R.M[K] = Rotations[9 * Index + K];
		}
		const double Sigma[3] = { Sigmas[3 * Index], Sigmas[3 * Index + 1], Sigmas[3 * Index + 2] };

		CHECK_THAT(Determinant(U), Catch::Matchers::WithinAbs(1., FactorTolerance));
		CHECK_THAT(Determinant(V), Catch::Matchers::WithinAbs(1., FactorTolerance));
		CHECK_THAT(Determinant(R), Catch::Matchers::WithinAbs(1., FactorTolerance));
		CHECK(GetOrthogonalityError(U) < FactorTolerance);
		CHECK(GetOrthogonalityError(V) < FactorTolerance);
		CHECK(GetOrthogonalityError(R) < FactorTolerance);

		double MaxAbsF = 0.;
		for (int32 K = 0; K < 9; ++K)
		{
			MaxAbsF = FMath::Max(MaxAbsF, FMath::Abs(Sample.F.M[K]));
		}
		const FRowMajor33 Reconstructed = Multiply(Multiply(U, MakeDiagonal(Sigma[0], Sigma[1], Sigma[2])), Transpose(V));
		CHECK(GetMaxAbsDifference(Reconstructed, Sample.F) / MaxAbsF < ReconstructionTolerance);

		const double DetF = Determinant(Sample.F);
		if (FMath::Abs(DetF) > 1.e-6)
		{
			CHECK((Sigma[2] < 0.) == (DetF < 0.));
		}

		FDoubleMatrix33 F64((double)0.);
		for (int32 Row = 0; Row < 3; ++Row)
		{
			for (int32 Col = 0; Col < 3; ++Col)
			{
				F64.SetAt(Row, Col, Sample.F(Row, Col));
			}
		}
		FDoubleMatrix33 ReferenceU((double)0.), ReferenceV((double)0.), ReferenceRotation((double)0.), ReferenceStretch((double)0.);
		Chaos::TVector<double, 3> ReferenceSigma((double)0.);
		Chaos::SingularValueDecomposition(F64, ReferenceU, ReferenceSigma, ReferenceV);
		Chaos::PolarDecomposition(F64, ReferenceRotation, ReferenceStretch);
		for (int32 K = 0; K < 3; ++K)
		{
			INFO("Sigma[" << K << "] = " << Sigma[K] << ", reference " << ReferenceSigma[K]);
			CHECK(FMath::Abs(Sigma[K] - ReferenceSigma[K]) < SigmaTolerance * FMath::Max(FMath::Abs(ReferenceSigma[0]), 1.));
		}

		if (Sample.bHasUniqueRotation && FMath::Abs(ReferenceSigma[1]) + ReferenceSigma[2] > MinRotationConditioning)
		{
			FRowMajor33 ReferenceR;
			for (int32 Row = 0; Row < 3; ++Row)
			{
				for (int32 Col = 0; Col < 3; ++Col)
				{
					ReferenceR(Row, Col) = ReferenceRotation.GetAt(Row, Col);
				}
			}
			const double Difference = GetMaxAbsDifference(R, ReferenceR);
			INFO("Max |R_ispc - R_ImplicitQRSVD| = " << Difference);
			CHECK(Difference < RotationTolerance);
		}
	}
}

// Test: The ISPC residual and Hessian of a tet match the scalar AddHyperelasticResidualAndHessian for every local vertex
// Setup: One rest-unit tet (suite default stiffness and Poisson ratio) deformed by each uniquely defined F of the SVD test cases (4 rotation pairs each), Dt = 1/24
// Verify: Residual difference over the unit strain residual and relative Hessian difference stay below 1e-4
TEST_CASE("DeformableGSCorotatedISPCResidualParity", "[ChaosDeformable][GaussSeidel][ISPC][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::GSCorotatedISPC;

	const FSolverVec3 RestPositions[4] = { FSolverVec3(0.f, 0.f, 0.f), FSolverVec3(1.f, 0.f, 0.f), FSolverVec3(0.f, 1.f, 0.f), FSolverVec3(0.f, 0.f, 1.f) };
	FSolverParticles SolverParticles;
	SolverParticles.AddParticles(4);
	for (int32 Index = 0; Index < 4; ++Index)
	{
		SolverParticles.SetX(Index, RestPositions[Index]);
		SolverParticles.P(Index) = RestPositions[Index];
		SolverParticles.M(Index) = (FSolverReal)1.;
		SolverParticles.InvM(Index) = (FSolverReal)1.;
	}
	const TArray<TVec4<int32>> TetMesh = { TVec4<int32>(0, 1, 2, 3) };
	TArray<TArray<int32>> IncidentElements, IncidentElementsLocal;
	ComputeIncidentElements(TetMesh, 4, IncidentElements, IncidentElementsLocal);
	TArray<FSolverReal> TetStiffness = { DefaultStiffness };
	TArray<FSolverReal> TetNu = { DefaultPoissonRatio };
	TArray<FSolverReal> AlphaJ = { DefaultAlphaJ };
	FGaussSeidelCorotatedTetrahedralConstraints Constraints(SolverParticles, TetMesh, TetStiffness, TetNu, MoveTemp(AlphaJ),
		MoveTemp(IncidentElements), MoveTemp(IncidentElementsLocal), 0, 4);

	const FSolverReal Dt = (FSolverReal)1. / DefaultFPS;
	const FSolverReal Mu = DefaultStiffness / ((FSolverReal)2. * ((FSolverReal)1. + DefaultPoissonRatio));
	const FSolverReal UnitStrainResidual = Dt * Dt * ((FSolverReal)1. / (FSolverReal)6.) * (FSolverReal)2. * Mu;
	constexpr FSolverReal StrainTolerance = (FSolverReal)1.e-4;
	constexpr FSolverReal HessianTolerance = (FSolverReal)1.e-4;

	FRandomStream Random(/*Seed =*/ 5678);
	const TArray<FSVDSample> Samples = MakeSVDSamples(Random, /*NumRandom =*/ 0, /*NumRotationsPerCase =*/ 4);
	const FSolverParticlesRange Particles(SolverParticles);
	const int32 ElementIndex = 0;
	for (int32 SampleIndex = 0; SampleIndex < Samples.Num(); ++SampleIndex)
	{
		if (!Samples[SampleIndex].bHasUniqueRotation)
		{
			continue;
		}
		const FSolverMatrix33 F = ToMatrix(Samples[SampleIndex].F);
		for (int32 Index = 0; Index < 4; ++Index)
		{
			FSolverVec3 Deformed((FSolverReal)0.);
			for (int32 Row = 0; Row < 3; ++Row)
			{
				Deformed[Row] = F.GetAt(Row, 0) * RestPositions[Index][0] + F.GetAt(Row, 1) * RestPositions[Index][1] + F.GetAt(Row, 2) * RestPositions[Index][2];
			}
			SolverParticles.P(Index) = Deformed;
		}

		for (int32 LocalIndex = 0; LocalIndex < 4; ++LocalIndex)
		{
			INFO("Case " << Samples[SampleIndex].Name << ", sample " << SampleIndex << ", local vertex " << LocalIndex);
			const int32 ElementIndexLocal = LocalIndex;
			TVec3<FSolverReal> ScalarResidual((FSolverReal)0.), ISPCResidual((FSolverReal)0.);
			FSolverMatrix33 ScalarHessian((FSolverReal)0., (FSolverReal)0., (FSolverReal)0.), ISPCHessian((FSolverReal)0., (FSolverReal)0., (FSolverReal)0.);
			{
				const FScopedCVar ISPCCVar(ISPCCVarName, TEXT("0"));
				Constraints.AddHyperelasticResidualAndHessianBatch(Particles, MakeArrayView(&ElementIndex, 1), MakeArrayView(&ElementIndexLocal, 1), 0, Dt, ScalarResidual, ScalarHessian);
			}
			{
				const FScopedCVar ISPCCVar(ISPCCVarName, TEXT("1"));
				REQUIRE(ISPCCVar.IsValid());
				Constraints.AddHyperelasticResidualAndHessianBatch(Particles, MakeArrayView(&ElementIndex, 1), MakeArrayView(&ElementIndexLocal, 1), 0, Dt, ISPCResidual, ISPCHessian);
			}

			FSolverReal MaxResidualError = (FSolverReal)0.;
			FSolverReal MaxHessian = (FSolverReal)0.;
			FSolverReal MaxHessianError = (FSolverReal)0.;
			for (int32 Row = 0; Row < 3; ++Row)
			{
				MaxResidualError = FMath::Max(MaxResidualError, FMath::Abs(ScalarResidual[Row] - ISPCResidual[Row]));
				for (int32 Col = 0; Col < 3; ++Col)
				{
					MaxHessian = FMath::Max(MaxHessian, FMath::Abs(ScalarHessian.GetAt(Row, Col)));
					MaxHessianError = FMath::Max(MaxHessianError, FMath::Abs(ScalarHessian.GetAt(Row, Col) - ISPCHessian.GetAt(Row, Col)));
				}
			}
			INFO("Strain error = " << MaxResidualError / UnitStrainResidual);
			CHECK(MaxResidualError / UnitStrainResidual < StrainTolerance);
			CHECK(MaxHessianError / FMath::Max(MaxHessian, (FSolverReal)UE_SMALL_NUMBER) < HessianTolerance);
		}
	}
}

namespace ChaosDeformableTests::GSCorotatedISPC
{
	FSolverReal GetMaxDistance(const TArray<FSolverVec3>& A, const TArray<FSolverVec3>& B)
	{
		check(A.Num() == B.Num());
		FSolverReal Result = (FSolverReal)0.;
		for (int32 Index = 0; Index < A.Num(); ++Index)
		{
			Result = FMath::Max(Result, (A[Index] - B[Index]).Size());
		}
		return Result;
	}

	// Positions of a 4^3-cell cantilever after each of NumFrames frames, with the ISPC path on or off
	TArray<TArray<FSolverVec3>> RunCantilever(bool bEnableISPC, bool bQuasistatic, int32 NumFrames)
	{
		const FScopedCVar ISPCCVar(ISPCCVarName, bEnableISPC ? TEXT("1") : TEXT("0"));
		FGSCantileverScene Scene;
		InitGSCantileverScene(Scene, /*NumCellsPerSide =*/ 4, bQuasistatic);
		FCollectionPropertyMutableFacade PropertyCollection(Scene.Collection);
		TArray<TArray<FSolverVec3>> Frames;
		Frames.Add(CopySoftBodyParticlePositions(*Scene.Evolution, Scene.SoftBodyId));
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			AdvanceTime(*Scene.Evolution, PropertyCollection, /*NumFrames =*/ 1, DefaultNumIterations, DefaultFPS);
			Frames.Add(CopySoftBodyParticlePositions(*Scene.Evolution, Scene.SoftBodyId));
		}
		return Frames;
	}
}

// Test: The quasistatic equilibrium of a GS corotated cantilever is the same with ISPC as with the scalar path
// Setup: 4^3-cell cantilever (384 tets, E = 1e6, unit cells, unit masses), x = 0 face pinned, gravity, quasistatic GS, 24 frames of 10 iterations
// Verify: The cantilever sags (tip displacement > 0) and the ISPC and scalar end positions agree within 1e-3 of the sag
TEST_CASE("DeformableGSCorotatedISPCEquilibrium", "[ChaosDeformable][Evolution][Flesh][GaussSeidel][ISPC]")
{
	using namespace ChaosDeformableTests::GSCorotatedISPC;

	constexpr int32 NumFrames = 24;
	const TArray<TArray<FSolverVec3>> Scalar = RunCantilever(/*bEnableISPC =*/ false, /*bQuasistatic =*/ true, NumFrames);
	const TArray<TArray<FSolverVec3>> Vectorized = RunCantilever(/*bEnableISPC =*/ true, /*bQuasistatic =*/ true, NumFrames);

	const FSolverReal Sag = GetMaxDistance(Scalar[0], Scalar.Last());
	const FSolverReal Difference = GetMaxDistance(Scalar.Last(), Vectorized.Last());
	INFO("Max sag = " << Sag << ", max ISPC vs scalar difference = " << Difference);
	CHECK(Sag > (FSolverReal)UE_KINDA_SMALL_NUMBER);
	CHECK(Difference < (FSolverReal)1.e-3 * Sag);
}

// Test: The dynamic trajectory of a GS corotated cantilever follows the scalar one frame by frame with ISPC
// Setup: 4^3-cell cantilever (384 tets, E = 1e6), x = 0 face pinned, gravity, implicit GS dynamics, 10 frames at 24 fps, 10 iterations
// Verify: At every frame the ISPC and scalar positions agree within 1e-3 of the largest displacement over the run
TEST_CASE("DeformableGSCorotatedISPCTrajectory", "[ChaosDeformable][Evolution][Flesh][GaussSeidel][ISPC]")
{
	using namespace ChaosDeformableTests::GSCorotatedISPC;

	constexpr int32 NumFrames = 10;
	const TArray<TArray<FSolverVec3>> Scalar = RunCantilever(/*bEnableISPC =*/ false, /*bQuasistatic =*/ false, NumFrames);
	const TArray<TArray<FSolverVec3>> Vectorized = RunCantilever(/*bEnableISPC =*/ true, /*bQuasistatic =*/ false, NumFrames);

	FSolverReal MaxDisplacement = (FSolverReal)0.;
	for (int32 Frame = 1; Frame <= NumFrames; ++Frame)
	{
		MaxDisplacement = FMath::Max(MaxDisplacement, GetMaxDistance(Scalar[0], Scalar[Frame]));
	}
	REQUIRE(MaxDisplacement > (FSolverReal)UE_KINDA_SMALL_NUMBER);
	for (int32 Frame = 1; Frame <= NumFrames; ++Frame)
	{
		const FSolverReal Difference = GetMaxDistance(Scalar[Frame], Vectorized[Frame]);
		INFO("Frame " << Frame << ": max ISPC vs scalar difference = " << Difference << " (max displacement " << MaxDisplacement << ")");
		CHECK(Difference < (FSolverReal)1.e-3 * MaxDisplacement);
	}
}

// Test: A fully inverted GS corotated cube recovers to a non-inverted shape with ISPC, as with the scalar path
// Setup: Unit cube (5 tets) mirrored and squashed to half height through its base (det F = -0.5 everywhere), no gravity, no pins,
//        48 frames at 24 fps with 10 GS iterations; run with p.Chaos.Deformable.GSCorotated.ISPC off then on
// Verify: Every tet ends with a positive volume near rest in both runs, and the ISPC and scalar positions agree
TEST_CASE("DeformableGSCorotatedISPCInversionRecovery", "[ChaosDeformable][Evolution][Flesh][GaussSeidel][ISPC]")
{
	using namespace ChaosDeformableTests::GSCorotatedISPC;

	constexpr int32 NumFrames = 48;
	constexpr FSolverReal VolumeRatioTolerance = (FSolverReal)0.5;
	constexpr FSolverReal PositionTolerance = (FSolverReal)1.e-2;

	const FInversionRecoveryResult Scalar = RunInversionRecovery(/*bEnableISPC =*/ false, NumFrames);
	const FInversionRecoveryResult Vectorized = RunInversionRecovery(/*bEnableISPC =*/ true, NumFrames);

	INFO("Scalar volume ratio range = [" << Scalar.MinVolumeRatio << ", " << Scalar.MaxVolumeRatio << "]");
	INFO("ISPC volume ratio range = [" << Vectorized.MinVolumeRatio << ", " << Vectorized.MaxVolumeRatio << "]");
	CHECK(Scalar.MinVolumeRatio > (FSolverReal)0.);
	CHECK(Vectorized.MinVolumeRatio > (FSolverReal)0.);
	CHECK(FMath::Abs(Vectorized.MinVolumeRatio - (FSolverReal)1.) < VolumeRatioTolerance);
	CHECK(FMath::Abs(Vectorized.MaxVolumeRatio - (FSolverReal)1.) < VolumeRatioTolerance);

	REQUIRE(Scalar.Positions.Num() == Vectorized.Positions.Num());
	FSolverReal MaxDifference = (FSolverReal)0.;
	for (int32 Index = 0; Index < Scalar.Positions.Num(); ++Index)
	{
		MaxDifference = FMath::Max(MaxDifference, (Scalar.Positions[Index] - Vectorized.Positions[Index]).Size());
	}
	INFO("Max ISPC vs scalar position difference = " << MaxDifference);
	CHECK(MaxDifference < PositionTolerance);
}

#endif // INTEL_ISPC
