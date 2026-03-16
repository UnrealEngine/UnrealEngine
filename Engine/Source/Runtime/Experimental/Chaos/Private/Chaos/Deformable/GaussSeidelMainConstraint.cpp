// Copyright Epic Games, Inc. All Rights Reserved.
#include "Chaos/Deformable/GaussSeidelMainConstraint.h"
#include "Chaos/Math/Krylov.h"
#include "ChaosLog.h"

DEFINE_LOG_CATEGORY(LogDeformableGaussSeidelMainConstraint);

namespace Chaos::Softs
{
	int32 MaxItCG = 50;

	FAutoConsoleVariableRef CVarClothMaxItCG(TEXT("p.Chaos.Cloth.MaxItCG"), MaxItCG, TEXT("Max iter for CG [def: 50]"));

	FSolverReal CGTol = 1e-4f;

	FAutoConsoleVariableRef CVarClothCGTol(TEXT("p.Chaos.Cloth.CGTol"), CGTol, TEXT("CG Tolerance [def: 1e-4]"));

	void FGaussSeidelMainConstraints::AddStaticConstraints(const TArray<TArray<int32>>& ExtraConstraints, TArray<TArray<int32>>& ExtraIncidentElements, TArray<TArray<int32>>& ExtraIncidentElementsLocal)
	{	
		if (!IsClean(ExtraConstraints, ExtraIncidentElements, ExtraIncidentElementsLocal))
		{
			ExtraIncidentElements = Chaos::Utilities::ComputeIncidentElements(ExtraConstraints, &ExtraIncidentElementsLocal);
		}

		int32 Offset = StaticConstraints.Num();
		StaticConstraints += ExtraConstraints;
		for (int32 i = 0; i < ExtraIncidentElements.Num(); i++)
		{
			if (ExtraIncidentElements[i].Num() > 0)
			{
				TArray<int32> ExtraIncidentElementsWithOffset = ExtraIncidentElements[i];
				for (int32 j = 0; j < ExtraIncidentElementsWithOffset.Num(); j++)
				{
					ExtraIncidentElementsWithOffset[j] += Offset;
				}
				StaticIncidentElements[i] += ExtraIncidentElementsWithOffset;
				StaticIncidentElementsLocal[i] += ExtraIncidentElementsLocal[i];
			}
		}
		if (StaticIncidentElementsOffsets.Num() > 0)
		{
			StaticIncidentElementsOffsets.RemoveAt(StaticIncidentElementsOffsets.Num() - 1);
		}
		StaticIncidentElementsOffsets.Add(Offset);
		StaticIncidentElementsOffsets.Add(StaticConstraints.Num());
	}

	void FGaussSeidelMainConstraints::AddTransientConstraints(const TArray<TArray<int32>>& ExtraConstraints, TArray<TArray<int32>>& ExtraIncidentElements, TArray<TArray<int32>>& ExtraIncidentElementsLocal, bool CheckIncidentElements)
	{
		if (CheckIncidentElements)
		{
			if (!IsClean(ExtraConstraints, ExtraIncidentElements, ExtraIncidentElementsLocal))
			{
				ExtraIncidentElements = Chaos::Utilities::ComputeIncidentElements(ExtraConstraints, &ExtraIncidentElementsLocal);
			}
		}

		int32 Offset = TransientConstraints.Num();
		TransientConstraints += ExtraConstraints;
		for (int32 i = 0; i < ExtraIncidentElements.Num(); i++)
		{
			if (ExtraIncidentElements[i].Num() > 0)
			{
				TArray<int32> ExtraIncidentElementsWithOffset = ExtraIncidentElements[i];
				for (int32 j = 0; j < ExtraIncidentElementsWithOffset.Num(); j++)
				{
					ExtraIncidentElementsWithOffset[j] += Offset;
				}
				TransientIncidentElements[i] += ExtraIncidentElementsWithOffset;
				TransientIncidentElementsLocal[i] += ExtraIncidentElementsLocal[i];
			}
		}
		if (TransientIncidentElementsOffsets.Num() > 0)
		{
			TransientIncidentElementsOffsets.RemoveAt(TransientIncidentElementsOffsets.Num() - 1);
		}
		TransientIncidentElementsOffsets.Add(Offset);
		TransientIncidentElementsOffsets.Add(TransientConstraints.Num());
	
	}

	void FGaussSeidelMainConstraints::AddDynamicConstraints(const TArray<TArray<int32>>& ExtraConstraints, TArray<TArray<int32>>& ExtraIncidentElements, TArray<TArray<int32>>& ExtraIncidentElementsLocal, bool CheckIncidentElements)
	{
		if (CheckIncidentElements)
		{
			if (!IsClean(ExtraConstraints, ExtraIncidentElements, ExtraIncidentElementsLocal))
			{
				ExtraIncidentElements = Chaos::Utilities::ComputeIncidentElements(ExtraConstraints, &ExtraIncidentElementsLocal);
			}
		}

		int32 Offset = DynamicConstraints.Num();
		DynamicConstraints += ExtraConstraints;
		for (int32 i = 0; i < ExtraIncidentElements.Num(); i++)
		{
			if (ExtraIncidentElements[i].Num() > 0)
			{
				TArray<int32> ExtraIncidentElementsWithOffset = ExtraIncidentElements[i];
				for (int32 j = 0; j < ExtraIncidentElementsWithOffset.Num(); j++)
				{
					ExtraIncidentElementsWithOffset[j] += Offset;
				}
				DynamicIncidentElements[i] += ExtraIncidentElementsWithOffset;
				DynamicIncidentElementsLocal[i] += ExtraIncidentElementsLocal[i];
			}
		}
		if (DynamicIncidentElementsOffsets.Num() > 0)
		{
			DynamicIncidentElementsOffsets.RemoveAt(DynamicIncidentElementsOffsets.Num() - 1);
		}
		DynamicIncidentElementsOffsets.Add(Offset);
		DynamicIncidentElementsOffsets.Add(DynamicConstraints.Num());
	}

	TArray<TVec3<FSolverReal>> FGaussSeidelMainConstraints::ComputeNewtonResiduals(const FSolverParticles& Particles, const FSolverReal Dt, const bool Write2File, TArray<PMatrix<FSolverReal, 3, 3>>* AllParticleHessian)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(STAT_ChaosGaussSeidelComputeNewtonResidual);

		TArray<TVec3<FSolverReal>> NewtonResidual;
		NewtonResidual.Init(TVec3<FSolverReal>((FSolverReal)0.), xtilde.Num());

		if (AllParticleHessian)
		{
			AllParticleHessian->Init(PMatrix<FSolverReal, 3, 3>((FSolverReal)0.), Particles.Size());
		}

		for (int32 k = 0; k < ParticlesPerColor.Num(); k++)
		{
			PhysicsParallelFor(ParticlesPerColor[k].Num(), [this, &AllParticleHessian, Dt, k, &NewtonResidual, &Particles](const int32 j)
				{
					const int32 p = ParticlesPerColor[k][j];

					if (Particles.InvM(p) != (FSolverReal)0.)
					{
						int32 ConstraintIndex = 0;
						Chaos::PMatrix<FSolverReal, 3, 3> ParticleHessian((FSolverReal)0., (FSolverReal)0., (FSolverReal)0.);

						this->ComputeInitialResidualAndHessian(Particles, p, Dt, NewtonResidual[p], ParticleHessian);

						for (int32 i = 0; i < StaticIncidentElements[p].Num(); i++)
						{
							while (StaticIncidentElements[p][i] >= StaticIncidentElementsOffsets[ConstraintIndex + 1] && ConstraintIndex < StaticIncidentElementsOffsets.Num() - 1)
							{
								ConstraintIndex += 1;
							}

							this->AddStaticConstraintResidualAndHessian[ConstraintIndex](Particles, StaticIncidentElements[p][i] - StaticIncidentElementsOffsets[ConstraintIndex], StaticIncidentElementsLocal[p][i], Dt, NewtonResidual[p], ParticleHessian);
						}

						ConstraintIndex = 0;

						for (int32 i = 0; i < TransientIncidentElements[p].Num(); i++)
						{
							while (TransientIncidentElements[p][i] >= TransientIncidentElementsOffsets[ConstraintIndex + 1] && ConstraintIndex < TransientIncidentElementsOffsets.Num() - 1)
							{
								ConstraintIndex += 1;
							}

							this->AddTransientConstraintResidualAndHessian[ConstraintIndex](Particles, TransientIncidentElements[p][i] - TransientIncidentElementsOffsets[ConstraintIndex], TransientIncidentElementsLocal[p][i], Dt, NewtonResidual[p], ParticleHessian);
						}

						if (AllParticleHessian)
						{
							(*AllParticleHessian)[p] = ParticleHessian;
						}
					}
			}, ParticlesPerColor[k].Num() < 1000);
		}

		FSolverReal NewtonNorm = (FSolverReal)0.;
		for (int32 p = 0; p < NewtonResidual.Num(); p++)
		{
			NewtonNorm += NewtonResidual[p].SizeSquared();
		}

		NewtonNorm = FMath::Sqrt(NewtonNorm);

		UE_LOG(LogChaos, Display, TEXT("Current Iteration: %d"), CurrentIt);

		UE_LOG(LogChaos, Display, TEXT("Newton Residual is %f"), NewtonNorm);

		PassedIters++;


#if WITH_EDITOR
		if (Write2File)
		{
			FString File = FPaths::ProjectDir();
			File.Append(TEXT("/DebugOutput/NewtonResidual.txt"));
			if (PassedIters == 0)
			{
				FFileHelper::SaveStringToFile(FString("Newton Norm\r\n"), *File);
			}
			FFileHelper::SaveStringToFile((FString::SanitizeFloat(NewtonNorm) + FString(",\r\n")), *File, FFileHelper::EEncodingOptions::AutoDetect, &IFileManager::Get(), EFileWrite::FILEWRITE_Append);
		}
#endif

		return NewtonResidual;

	}

	void FGaussSeidelMainConstraints::ApplyCG(FSolverParticles& Particles, const FSolverReal Dt)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(STAT_ChaosGaussSeidelApplyCG);
		TFunction<void(TArray<FSolverVec3>&)> ProjectBCs = [&Particles](TArray<FSolverVec3>& y)
		{
			for (int32 i = 0; i < y.Num(); i++)
			{
				if (Particles.InvM(i) == 0.f)
				{
					y[i] = FSolverVec3(0.f);
				}
			}
		};

		int32 MaxNewtonIt = 1;

		for (int32 It = 0; It < MaxNewtonIt; It++)
		{
			const TArray<FSolverVec3> Residual = ComputeNewtonResiduals(Particles, Dt, false, nullptr);

			auto multiply = [this, &ProjectBCs, &Dt, &Particles](TArray<FSolverVec3>& y, const TArray<FSolverVec3>& x)
			{
				TArray<FSolverVec3> XProj = x;
				ProjectBCs(XProj);

				y.Init(FSolverVec3((FSolverReal)0.), XProj.Num());

				for (int32 i = 0; i < this->AddInternalForceDifferentials.Num(); i++)
				{
					this->AddInternalForceDifferentials[i](Particles, XProj, y);
				}

				PhysicsParallelFor(y.Num(),
					[&y, &Particles, &XProj, Dt](const int32 i)
					{
						y[i] = Particles.M(i) * XProj[i] + Dt * Dt * y[i];
					});

				ProjectBCs(y);
			};

			TArray<FSolverVec3> Deltax;
			Deltax.Init(FSolverVec3(0.f), Particles.Size());

			Chaos::LanczosCG<FSolverReal>(multiply, Deltax, Residual, MaxItCG, CGTol, use_list.Get());

			PhysicsParallelFor(Particles.Size(), [&Particles, &Deltax](const int32 i)
				{
					Particles.P(i) -= Deltax[i];
				});
		}
	}

	// -------------------------------------------------------------------
	// Methods moved from header
	// -------------------------------------------------------------------

	FGaussSeidelMainConstraints::FGaussSeidelMainConstraints(
		const FSolverParticles& InParticles,
		const bool bDoQuasistaticsIn,
		const bool bDoSORIn,
		const FSolverReal InOmegaSOR,
		const int32 ParallelMaxIn,
		const FSolverReal MaxDxRatioIn,
		const FDeformableXPBDCorotatedParams& InParams)
		: bDoQuasistatics(bDoQuasistaticsIn)
		, bDoAcceleration(bDoSORIn)
		, OmegaSOR(InOmegaSOR)
		, ParallelMax(ParallelMaxIn)
		, CorotatedParams(InParams)
	{
		Resize((int32)InParticles.Size());

		InitializeLambdas();

		TVec3<FSolverReal> MaxCoord((FSolverReal)100.), MinCoord((FSolverReal)-100.);
		for (int32 i = 0; i < (int32)InParticles.Size(); i++)
		{
			for (int32 j = 0; j < 3; j++)
			{
				if (InParticles.X(i)[j] < MinCoord[j])
				{
					MinCoord[j] = InParticles.X(i)[j];
				}
				if (InParticles.X(i)[j] > MaxCoord[j])
				{
					MaxCoord[j] = InParticles.X(i)[j];
				}
			}
		}
		MaxDxSize = (MaxCoord - MinCoord).Size() * MaxDxRatioIn;
	}

	FGaussSeidelMainConstraints::FGaussSeidelMainConstraints(const FSolverParticles& InParticles, const FCollectionPropertyConstFacade& Property, const FSolverReal MaxDxRatioIn)
		: bDoQuasistatics(GetDoQuasistatics(Property, false))
		, bDoAcceleration(GetAccelerateSolverUsingSOR(Property, true))
		, OmegaSOR(GetOmegaSOR(Property, (FSolverReal)1.6))
		, ParallelMax(1000)
		, CorotatedParams(FDeformableXPBDCorotatedParams())
	{
		Resize(InParticles.Size());
		InitializeLambdas();
		TVec3<FSolverReal> MaxCoord((FSolverReal)100.), MinCoord((FSolverReal)-100.);
		for (int32 Vdx = 0; Vdx < (int32)InParticles.Size(); ++Vdx)
		{
			MaxCoord.ComponentwiseMax(InParticles.X(Vdx));
			MinCoord.ComponentwiseMin(InParticles.X(Vdx));
		}
		MaxDxSize = (MaxCoord - MinCoord).Size() * MaxDxRatioIn;
	}

	void FGaussSeidelMainConstraints::Resize(const int32 NewSize)
	{
		xtilde.SetNum(NewSize);
		StaticIncidentElements.SetNum(NewSize);
		StaticIncidentElementsLocal.SetNum(NewSize);
		DynamicIncidentElements.SetNum(NewSize);
		DynamicIncidentElementsLocal.SetNum(NewSize);
		TransientIncidentElements.SetNum(NewSize);
		TransientIncidentElementsLocal.SetNum(NewSize);
		X_k_1.Init(TVector<FSolverReal, 3>(FSolverReal(0.)), NewSize);
		X_k.Init(TVector<FSolverReal, 3>(FSolverReal(0.)), NewSize);
	}

	int32 FGaussSeidelMainConstraints::AddStaticConstraintResidualAndHessianRange(int32 NumConstraints)
	{
		int32 CurrentSize = AddStaticConstraintResidualAndHessian.Num();
		AddStaticConstraintResidualAndHessian.AddDefaulted(NumConstraints);
		return CurrentSize;
	}

	int32 FGaussSeidelMainConstraints::AddTransientConstraintResidualAndHessianRange(int32 NumConstraints)
	{
		int32 CurrentSize = AddTransientConstraintResidualAndHessian.Num();
		AddTransientConstraintResidualAndHessian.AddDefaulted(NumConstraints);
		return CurrentSize;
	}

	int32 FGaussSeidelMainConstraints::AddDynamicConstraintResidualAndHessianRange(int32 NumConstraints)
	{
		int32 CurrentSize = AddDynamicConstraintResidualAndHessian.Num();
		AddDynamicConstraintResidualAndHessian.AddDefaulted(NumConstraints);
		return CurrentSize;
	}

	int32 FGaussSeidelMainConstraints::AddCrossBodyStaticConstraintResidualAndHessianRange(int32 NumConstraints)
	{
		int32 CurrentSize = AddCrossBodyStaticConstraintResidualAndHessian.Num();
		AddCrossBodyStaticConstraintResidualAndHessian.AddDefaulted(NumConstraints);
		return CurrentSize;
	}

	int32 FGaussSeidelMainConstraints::AddCrossBodyTransientConstraintResidualAndHessianRange(int32 NumConstraints)
	{
		int32 CurrentSize = AddCrossBodyTransientConstraintResidualAndHessian.Num();
		AddCrossBodyTransientConstraintResidualAndHessian.AddDefaulted(NumConstraints);
		return CurrentSize;
	}

	int32 FGaussSeidelMainConstraints::AddPerNodeHessianRange(int32 NumConstraints)
	{
		int32 CurrentSize = AddPerNodeHessian.Num();
		AddPerNodeHessian.AddDefaulted(NumConstraints);
		return CurrentSize;
	}

	int32 FGaussSeidelMainConstraints::AddTransientPerNodeHessianRange(int32 NumConstraints)
	{
		int32 CurrentSize = AddTransientPerNodeHessian.Num();
		AddTransientPerNodeHessian.AddDefaulted(NumConstraints);
		return CurrentSize;
	}

	int32 FGaussSeidelMainConstraints::AddAddInternalForceDifferentialsRange(int32 NumConstraints)
	{
		int32 CurrentSize = AddInternalForceDifferentials.Num();
		AddInternalForceDifferentials.AddDefaulted(NumConstraints);
		return CurrentSize;
	}

	void FGaussSeidelMainConstraints::ResetDynamicConstraints()
	{
		DynamicConstraints = {};
		for (int32 ParticleIdx = 0; ParticleIdx < DynamicIncidentElements.Num(); ParticleIdx++)
		{
			DynamicIncidentElements[ParticleIdx].SetNum(0);
			DynamicIncidentElementsLocal[ParticleIdx].SetNum(0);
		}
		DynamicIncidentElementsOffsets = {};
	}

	void FGaussSeidelMainConstraints::ResetTransientConstraints()
	{
		TransientConstraints = {};
		for (int32 ParticleIdx = 0; ParticleIdx < TransientIncidentElements.Num(); ParticleIdx++)
		{
			TransientIncidentElements[ParticleIdx].SetNum(0);
			TransientIncidentElementsLocal[ParticleIdx].SetNum(0);
		}
		TransientIncidentElementsOffsets = {};
	}

	void FGaussSeidelMainConstraints::ResetTransientConstraintsAndRules()
	{
		ResetTransientConstraints();
		AddTransientConstraintResidualAndHessian.Empty();
		AddTransientPerNodeHessian.Empty();
	}

	void FGaussSeidelMainConstraints::Apply(FSolverParticles& Particles, const FSolverReal Dt, const int32 MaxWriteIters, const bool Write2File, const TPBDActiveView<FSolverParticles>* InParticleActiveView)
	{
		PERF_SCOPE(STAT_ChaosGSMainConstraint_Apply);

		if (DebugResidual && PassedIters < MaxWriteIters)
		{
			ComputeNewtonResiduals(Particles, Dt, Write2File);
		}

		std::atomic<int32> ParticleFailureCounter(0);

		for (int32 i = 0; i < ParticlesPerColor.Num(); i++)
		{
			int32 NumBatch = ParticlesPerColor[i].Num() / CorotatedParams.XPBDCorotatedBatchSize;
			if (ParticlesPerColor[i].Num() % CorotatedParams.XPBDCorotatedBatchSize != 0)
			{
				NumBatch ++;
			}

			PhysicsParallelFor(NumBatch, [&](const int32 BatchIndex)
				{
					for (int32 BatchSubIndex = 0; BatchSubIndex < CorotatedParams.XPBDCorotatedBatchSize; BatchSubIndex++) {
						int32 TaskIndex = CorotatedParams.XPBDCorotatedBatchSize * BatchIndex + BatchSubIndex;
						if (TaskIndex < ParticlesPerColor[i].Num())
						{
							if (Particles.InvM(ParticlesPerColor[i][TaskIndex]) != FSolverReal(0))
							{
								int32 ParticleIndex = ParticlesPerColor[i][TaskIndex];
								if (!ApplySingleParticle(ParticleIndex, Dt, Particles))
								{
									ParticleFailureCounter.fetch_add(1, std::memory_order_relaxed);
								}
							}
						}
					}
				}, NumBatch < CorotatedParams.XPBDCorotatedBatchThreshold);

		}


		if (bDoAcceleration)
		{
			PERF_SCOPE(STAT_ChaosGSMainConstraint_Acceleration);
			if (InParticleActiveView)
			{
				InParticleActiveView->ParallelFor(AccelerationTechniquePerParticle, CorotatedParams.XPBDCorotatedBatchSize);
			}
			else
			{
				PhysicsParallelFor(Particles.Size(), [this, &Particles](const int32 ParticleIndex)
					{
						this->AccelerationTechniquePerParticle(Particles, ParticleIndex);
					}, Particles.Size() < 1000);
			}
		}

		CurrentIt ++;

		if (ParticleFailureCounter.load(std::memory_order_relaxed) > 0)
		{
			UE_LOG(LogDeformableGaussSeidelMainConstraint, Warning, TEXT("%d Particle(s) are skipped because of too large dx size"), ParticleFailureCounter.load(std::memory_order_relaxed));
		}
	}

	void FGaussSeidelMainConstraints::InitStaticColor(const FSolverParticles& Particles, const TPBDActiveView<FSolverParticles>* InParticleActiveView)
	{
		StaticParticlesPerColor = ComputeNodalColoring(StaticConstraints, Particles, 0, Particles.Size(), StaticIncidentElements, StaticIncidentElementsLocal, InParticleActiveView,  &StaticParticleColors);
		ParticleColors = StaticParticleColors;
		ParticlesPerColor = StaticParticlesPerColor;
	}

	void FGaussSeidelMainConstraints::InitTransientColor(const FSolverParticles& Particles)
	{
		PERF_SCOPE(STAT_ChaosGSMainConstraint_InitTransientColor);
		ParticleColors = StaticParticleColors;
		ParticlesPerColor = StaticParticlesPerColor;
		Chaos::ComputeExtraNodalColoring(StaticConstraints, DynamicConstraints, TransientConstraints, Particles, StaticIncidentElements, DynamicIncidentElements, TransientIncidentElements, ParticleColors, ParticlesPerColor);
	}

	void FGaussSeidelMainConstraints::InitDynamicColor(const FSolverParticles& Particles)
	{
		PERF_SCOPE(STAT_ChaosGSMainConstraint_InitDynamicColor);
		ParticleColors = StaticParticleColors;
		ParticlesPerColor = StaticParticlesPerColor;
		Chaos::ComputeExtraNodalColoring(StaticConstraints, DynamicConstraints, Particles, StaticIncidentElements, TransientIncidentElements, ParticleColors, ParticlesPerColor);
	}

	void FGaussSeidelMainConstraints::Init(const FSolverReal Dt, const FSolverParticles& Particles)
	{
		Resize((int32)Particles.Size());

		PERF_SCOPE(STAT_ChaosGSMainConstraint_Init);
		if (!bDoQuasistatics)
		{
			for (int32 i = 0; i < xtilde.Num(); i++)
			{
				xtilde[i] = Particles.P(i); // Here P = xn + dt*(vn + dt*an) after evolution initial guess
			}
		}
		CurrentIt = 0;
	}

	bool FGaussSeidelMainConstraints::IsClean(const TArray<TArray<int32>>& ConstraintsIn, const TArray<TArray<int32>>& IncidentElementsIn, const TArray<TArray<int32>>& IncidentElementsLocalIn)
	{
		if (IncidentElementsIn.Num() == IncidentElementsLocalIn.Num())
		{
			int32 TotalEntries = 0;
			for (int32 i = 0; i < IncidentElementsIn.Num(); i++)
			{
				TotalEntries += IncidentElementsIn[i].Num();
				if (IncidentElementsIn[i].Num() != IncidentElementsLocalIn[i].Num())
				{
					return false;
				}
				for (int32 j = 0; j < IncidentElementsIn[i].Num(); j++)
				{
					if (IncidentElementsIn[i][j] >= ConstraintsIn.Num() || IncidentElementsLocalIn[i][j] >= ConstraintsIn[IncidentElementsIn[i][j]].Num())
					{
						return false;
					}
				}
			}
			if (TotalEntries > 0)
			{
				return true;
			}
		}
		return false;
	}

	bool FGaussSeidelMainConstraints::ApplySingleParticle(const int32 ParticleIdx, const FSolverReal Dt, FSolverParticles& Particles)
	{
		int32 ConstraintIndex = 0;
		Chaos::TVector<FSolverReal, 3> ParticleResidual((FSolverReal)0.);
		Chaos::PMatrix<FSolverReal, 3, 3> ParticleHessian((FSolverReal)0., (FSolverReal)0., (FSolverReal)0.);

		ComputeInitialResidualAndHessian(Particles, ParticleIdx, Dt, ParticleResidual, ParticleHessian);

		for (int32 i = 0; i < StaticIncidentElements[ParticleIdx].Num(); i++)
		{
			while (StaticIncidentElements[ParticleIdx][i] >= StaticIncidentElementsOffsets[ConstraintIndex + 1] && ConstraintIndex < StaticIncidentElementsOffsets.Num() - 1)
			{
				ConstraintIndex ++;
			}

			AddStaticConstraintResidualAndHessian[ConstraintIndex](Particles, StaticIncidentElements[ParticleIdx][i] - StaticIncidentElementsOffsets[ConstraintIndex], StaticIncidentElementsLocal[ParticleIdx][i], Dt, ParticleResidual, ParticleHessian);
		}

		ConstraintIndex = 0;

		for (int32 i = 0; i < DynamicIncidentElements[ParticleIdx].Num(); i++)
		{
			while (DynamicIncidentElements[ParticleIdx][i] >= DynamicIncidentElementsOffsets[ConstraintIndex + 1] && ConstraintIndex < DynamicIncidentElementsOffsets.Num() - 1)
			{
				ConstraintIndex ++;
			}

			AddDynamicConstraintResidualAndHessian[ConstraintIndex](Particles, DynamicIncidentElements[ParticleIdx][i] - DynamicIncidentElementsOffsets[ConstraintIndex], DynamicIncidentElementsLocal[ParticleIdx][i], Dt, ParticleResidual, ParticleHessian);
		}

		ConstraintIndex = 0;

		for (int32 i = 0; i < TransientIncidentElements[ParticleIdx].Num(); i++)
		{
			while (TransientIncidentElements[ParticleIdx][i] >= TransientIncidentElementsOffsets[ConstraintIndex + 1] && ConstraintIndex < TransientIncidentElementsOffsets.Num() - 1)
			{
				ConstraintIndex ++;
			}

			AddTransientConstraintResidualAndHessian[ConstraintIndex](Particles, TransientIncidentElements[ParticleIdx][i] - TransientIncidentElementsOffsets[ConstraintIndex], TransientIncidentElementsLocal[ParticleIdx][i], Dt, ParticleResidual, ParticleHessian);
		}

		for (int32 i = 0; i < AddPerNodeHessian.Num(); i++)
		{
			AddPerNodeHessian[i](ParticleIdx, Dt, ParticleHessian);
		}
		for (int32 i = 0; i < AddTransientPerNodeHessian.Num(); i++)
		{
			AddTransientPerNodeHessian[i](ParticleIdx, Dt, ParticleHessian);
		}
		FSolverReal HessianScale = (FSolverReal)1.;
		FSolverReal HessianDet = ParticleHessian.Determinant();
		auto IsIllConditioned = [](FSolverReal HessianDet)
		{
			return FMath::Abs(HessianDet) < TMathUtilConstants<FSolverReal>::Epsilon ||
				FMath::Abs(HessianDet) > TMathUtilConstants<FSolverReal>::MaxReal;
		};
		if (IsIllConditioned(HessianDet))
		{
			// scale the hessian so that the determinant (~HessianScale^3) falls into the normal range.
			HessianScale = (FSolverReal)0.;
			for (int32 RowIdx = 0; RowIdx < 3; ++RowIdx)
			{
				for (int32 ColIdx = 0; ColIdx < 3; ++ColIdx)
				{
					HessianScale = FMath::Max(FMath::Abs(ParticleHessian.GetAt(RowIdx, ColIdx)), HessianScale);
				}
			}
			if (IsIllConditioned(HessianScale))
			{
				return false;
			}
			else
			{
				ParticleHessian *= 1 / HessianScale;
				HessianDet = ParticleHessian.Determinant();
				if (IsIllConditioned(HessianDet))
				{
					return false;
				}
			}
		}

		Chaos::PMatrix<FSolverReal, 3, 3> HessianInv = ParticleHessian.SymmetricCofactorMatrix();
		HessianInv *= FSolverReal(1) / HessianDet;
		Chaos::TVector<FSolverReal, 3> Dx = HessianInv.GetTransposed() * (-ParticleResidual) / HessianScale; // add back HessianScale

		if (Dx.Size() < MaxDxSize)
		{
			Particles.P(ParticleIdx) += Dx;
		}
		else
		{
			return false;
		}
		return true;
	}

	void FGaussSeidelMainConstraints::InitializeLambdas()
	{
		ComputeInitialResidualAndHessian = [this](const FSolverParticles& Particles, const int32 ParticleIdx, const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
		{
			if (!this->bDoQuasistatics) {
				for (int32 Alpha = 0; Alpha < 3; Alpha++) {
					ParticleResidual[Alpha] = Particles.M(ParticleIdx) * (Particles.P(ParticleIdx)[Alpha] - this->xtilde[ParticleIdx][Alpha]);
				}
				for (int32 Alpha = 0; Alpha < 3; Alpha++) {
					ParticleHessian.SetAt(Alpha, Alpha, Particles.M(ParticleIdx));
				}
			}
			else
			{
				for (int32 Alpha = 0; Alpha < 3; Alpha++) {
					ParticleResidual[Alpha] = -Dt * Dt * ExternalAcceleration[Alpha] * Particles.M(ParticleIdx);
				}
			}
		};

		AccelerationTechniquePerParticle = [this](FSolverParticles& Particles, int32 ParticleIndex)
		{
			if (Particles.InvM(ParticleIndex) != FSolverReal(0) && CurrentIt > SORStart)
			{
				Particles.P(ParticleIndex) = OmegaSOR * (Particles.P(ParticleIndex) - this->X_k_1[ParticleIndex]) + this->X_k_1[ParticleIndex];
			}
			if (Particles.InvM(ParticleIndex) != FSolverReal(0))
			{
				this->X_k_1[ParticleIndex] = this->X_k[ParticleIndex];
				this->X_k[ParticleIndex] = Particles.P(ParticleIndex);
			}
		};
	}

}