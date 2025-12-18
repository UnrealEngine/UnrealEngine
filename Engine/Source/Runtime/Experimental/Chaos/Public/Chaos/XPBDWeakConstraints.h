// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Chaos/PBDSpringConstraintsBase.h"
#include "ChaosStats.h"
#include "Chaos/ImplicitQRSVD.h"
#include "Chaos/GraphColoring.h"
#include "Chaos/MPMTransfer.h"
#include "Chaos/Framework/Parallel.h"
#include "Misc/FileHelper.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "Chaos/GraphColoring.h"
#include "Chaos/DebugDrawQueue.h"

//DECLARE_CYCLE_STAT(TEXT("Chaos XPBD Corotated Constraint"), STAT_ChaosXPBDCorotated, STATGROUP_Chaos);
//DECLARE_CYCLE_STAT(TEXT("Chaos XPBD Corotated Constraint Polar Compute"), STAT_ChaosXPBDCorotatedPolar, STATGROUP_Chaos);
//DECLARE_CYCLE_STAT(TEXT("Chaos XPBD Corotated Constraint Det Compute"), STAT_ChaosXPBDCorotatedDet, STATGROUP_Chaos);

namespace Chaos::Softs
{

	struct FDeformableXPBDWeightedSpringConstraintParams
	{
		float DebugLineWidth = 5.f;
		float DebugParticleWidth = 20.f;
		bool bVisualizeBindings = false;
	};

	using Chaos::TVec3;

	// Builds weighted spring constraints between two arbitrary groups of vertices
	class FXPBDWeightedSpringConstraints
	{

	public:
		// Used for spring constraints without self targets (against a fixed constraint target instead of deformable vertices)
		FXPBDWeightedSpringConstraints(
			const FSolverParticles& InParticles,
			const TArray<TArray<int32>>& InIndices,
			const TArray<TArray<FSolverReal>>& InWeights,
			const TArray<FSolverReal>& InStiffness
		)
			: Indices(InIndices), Weights(InWeights), Stiffness(InStiffness)
		{
			InitColor(InParticles);
			LambdaArray.Init((FSolverReal)0., Indices.Num() * 3);
		}

		FXPBDWeightedSpringConstraints(
			const FSolverParticles& InParticles,
			const TArray<TArray<int32>>& InIndices,
			const TArray<TArray<FSolverReal>>& InWeights,
			const TArray<FSolverReal>& InStiffness,
			const TArray<TArray<int32>>& InSecondIndices,
			const TArray<TArray<FSolverReal>>& InSecondWeights,
			const FDeformableXPBDWeightedSpringConstraintParams& InParams
		)
			: Indices(InIndices), Weights(InWeights), SecondIndices(InSecondIndices), SecondWeights(InSecondWeights), Stiffness(InStiffness), DebugDrawParams(InParams)
		{
			ensureMsgf(Indices.Num() == SecondIndices.Num(), TEXT("Input Double Bindings have wrong size"));
			
			for (int32 i = 0; i < Indices.Num(); i++)
			{
				TSet<int32> IndicesSet = TSet<int32>(Indices[i]);
				for (int32 j = 0; j < SecondIndices[i].Num(); j++)
				{
					ensureMsgf(!IndicesSet.Contains(SecondIndices[i][j]), TEXT("Indices and Second Indices overlaps. Currently not supported"));
				}
			}
			InitColor(InParticles);
			LambdaArray.Init((FSolverReal)0., Indices.Num() * 3);
		}

		FXPBDWeightedSpringConstraints(
			const FSolverParticles& InParticles,
			const FSolverParticles& InSecondParticles,
			const TArray<TArray<int32>>& InIndices,
			const TArray<TArray<FSolverReal>>& InWeights,
			const TArray<FSolverReal>& InStiffness,
			const TArray<TArray<int32>>& InSecondIndices,
			const TArray<TArray<FSolverReal>>& InSecondWeights,
			const FDeformableXPBDWeightedSpringConstraintParams& InParams
		)
			: Indices(InIndices), Weights(InWeights), SecondIndices(InSecondIndices), SecondWeights(InSecondWeights), Stiffness(InStiffness), DebugDrawParams(InParams)
		{
			ensureMsgf(Indices.Num() == SecondIndices.Num(), TEXT("Input Double Bindings have wrong size"));

			//TODO: write InitColor for both sides of particles
			//InitColor(InParticles);
			LambdaArray.Init((FSolverReal)0., Indices.Num() * 3);
		}

		virtual ~FXPBDWeightedSpringConstraints() = default;

		void ApplyInParallel(FSolverParticlesRange& Particles, const FSolverReal Dt) const
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(STAT_ChaosXPBDWeakConstraintApply);

			if ((ConstraintsPerColor.Num() > 0))
			{
				if (SecondIndices.Num() == 0)
				{
					for (int32 Color = 0; Color < ConstraintsPerColor.Num(); Color++)
					{
						PhysicsParallelFor(ConstraintsPerColor[Color].Num(), [&](const int32 Index)
							{
								const int32 ConstraintIndex = ConstraintsPerColor[Color][Index];
								ApplySingleConstraintWithoutSelfTarget(Particles, Dt, ConstraintIndex);
							});
					}
				}
				else 
				{
					for (int32 Color = 0; Color < ConstraintsPerColor.Num(); Color++)
					{
						PhysicsParallelFor(ConstraintsPerColor[Color].Num(), [&](const int32 Index)
							{
								const int32 ConstraintIndex = ConstraintsPerColor[Color][Index];
								ApplySingleConstraintWithSelfTarget(Particles, Dt, ConstraintIndex);
							});
					}
				}
			}
		}

		void ApplyInParallel(FSolverParticles& Particles, const FSolverReal Dt) const
		{
			FSolverParticlesRange Range(&Particles, /*InOffset = */ 0, /*InRange = */ Particles.Size());
			ApplyInParallel(Range, Dt);
		}

		void Apply(FSolverParticlesRange& Particles, const FSolverReal Dt) const
		{
			ApplyInParallel(Particles, Dt);
		}

		void ApplyInSerial(FSolverParticlesRange& Particles, FSolverParticlesRange& SecondParticles, const FSolverReal Dt) const
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(STAT_ChaosXPBDWeakConstraintApply);

			for (int32 ConstraintIdx = 0; ConstraintIdx < Indices.Num(); ++ConstraintIdx)
			{
				ApplySingleConstraintWithSelfTarget(Particles, SecondParticles, Dt, ConstraintIdx);
			}
		}

		const TArray<TArray<int32>>& GetIndices()
		{
			return Indices;
		}

		void Init(const FSolverParticlesRange& InParticles, const FSolverReal Dt) const
		{
			for (FSolverReal& Lambdas : LambdaArray) { Lambdas = (FSolverReal)0.; }
			if (DebugDrawParams.bVisualizeBindings)
			{
				VisualizeAllBindings(InParticles, Dt);
			}
		}

		void Init(const FSolverParticles& InParticles, const FSolverReal Dt) const
		{
			Init(FSolverParticlesRange(const_cast<FSolverParticles*>(&InParticles), /*InOffset = */ 0, /*InRange = */ InParticles.Size()), Dt);
		}

		void UpdateTargets(TArray<TVector<FSolverReal, 3>>&& InTargets)
		{
			Constraints = MoveTemp(InTargets);
		}


	private:

		void InitColor(const FSolverParticles& Particles)
		{
			Chaos::ComputeWeakConstraintsColoring(Indices, SecondIndices, Particles, ConstraintsPerColor);
		}

		void ApplySingleConstraintWithoutSelfTarget(FSolverParticlesRange& Particles, const FSolverReal Dt, const int32 ConstraintIndex, const FSolverReal Tol = UE_KINDA_SMALL_NUMBER) const
		{
			if (Stiffness[ConstraintIndex] < Tol)
			{
				return;
			}

			FSolverReal AlphaTilde = FSolverReal(2) / (Stiffness[ConstraintIndex] * Dt * Dt);

			if (Stiffness[ConstraintIndex] > 1e14)
			{
				AlphaTilde = FSolverReal(0);
			}

			TVec3<FSolverReal> SpringEdge((FSolverReal)0.);
			for (int32 j = 0; j < Indices[ConstraintIndex].Num(); j++) {
				for (int32 alpha = 0; alpha < 3; alpha++) {
					SpringEdge[alpha] += Weights[ConstraintIndex][j] * Particles.P(Indices[ConstraintIndex][j])[alpha];
				}
			}

			SpringEdge -= Constraints[ConstraintIndex];

			FSolverReal Denom = AlphaTilde;
			for (int32 j = 0; j < Indices[ConstraintIndex].Num(); j++) {
				Denom += Weights[ConstraintIndex][j] * Weights[ConstraintIndex][j] * Particles.InvM(Indices[ConstraintIndex][j]);
				
			}

			for (int32 Beta = 0; Beta < 3; Beta++)
			{
				FSolverReal Cj = SpringEdge[Beta];
				FSolverReal DLambda = -Cj - AlphaTilde * LambdaArray[ConstraintIndex * 3 + Beta];

				DLambda /= Denom;
				LambdaArray[ConstraintIndex * 3 + Beta] += DLambda;
				for (int32 j = 0; j < Indices[ConstraintIndex].Num(); j++) {
					Particles.P(Indices[ConstraintIndex][j])[Beta] += DLambda * Weights[ConstraintIndex][j] * Particles.InvM(Indices[ConstraintIndex][j]);
				}
			}
		}

		void ApplySingleConstraintWithSelfTarget(FSolverParticlesRange& Particles, const FSolverReal Dt, const int32 ConstraintIndex, const FSolverReal Tol = UE_KINDA_SMALL_NUMBER) const
		{
			if (Stiffness[ConstraintIndex] < Tol)
			{
				return;
			}

			ensure(SecondIndices.Num() > 0);

			FSolverReal AlphaTilde = FSolverReal(2) / (Stiffness[ConstraintIndex] * Dt * Dt);

			if (Stiffness[ConstraintIndex] > 1e14)
			{
				AlphaTilde = FSolverReal(0);
			}

			TVec3<FSolverReal> SpringEdge((FSolverReal)0.);
			for (int32 j = 0; j < Indices[ConstraintIndex].Num(); j++) {
				for (int32 alpha = 0; alpha < 3; alpha++) {
					SpringEdge[alpha] += Weights[ConstraintIndex][j] * Particles.P(Indices[ConstraintIndex][j])[alpha];
				}
			}

			for (int32 j = 0; j < SecondIndices[ConstraintIndex].Num(); j++) {

					SpringEdge -= SecondWeights[ConstraintIndex][j] * Particles.P(SecondIndices[ConstraintIndex][j]);

			}

			FSolverReal Denom = AlphaTilde;
			for (int32 j = 0; j < Indices[ConstraintIndex].Num(); j++) {
				Denom += Weights[ConstraintIndex][j] * Weights[ConstraintIndex][j] * Particles.InvM(Indices[ConstraintIndex][j]);
			}

			for (int32 j = 0; j < SecondIndices[ConstraintIndex].Num(); j++) {
				Denom += SecondWeights[ConstraintIndex][j] * SecondWeights[ConstraintIndex][j] * Particles.InvM(SecondIndices[ConstraintIndex][j]);
			}


			for (int32 Beta = 0; Beta < 3; Beta++)
			{
				FSolverReal Cj = SpringEdge[Beta];
				FSolverReal DLambda = -Cj - AlphaTilde * LambdaArray[ConstraintIndex * 3 + Beta];

				DLambda /= Denom;
				LambdaArray[ConstraintIndex * 3 + Beta] += DLambda;
				for (int32 j = 0; j < Indices[ConstraintIndex].Num(); j++) {
					Particles.P(Indices[ConstraintIndex][j])[Beta] += DLambda * Weights[ConstraintIndex][j] * Particles.InvM(Indices[ConstraintIndex][j]);
				}

				for (int32 j = 0; j < SecondIndices[ConstraintIndex].Num(); j++) {
					Particles.P(SecondIndices[ConstraintIndex][j])[Beta] -= DLambda * SecondWeights[ConstraintIndex][j] * Particles.InvM(SecondIndices[ConstraintIndex][j]);
				}
			}
		}

		void ApplySingleConstraintWithSelfTarget(FSolverParticlesRange& Particles, FSolverParticlesRange& SecondParticles, const FSolverReal Dt, const int32 ConstraintIndex, const FSolverReal Tol = UE_KINDA_SMALL_NUMBER) const
		{
			if (Stiffness[ConstraintIndex] < Tol)
			{
				return;
			}

			ensure(SecondIndices.Num() > 0);
			FSolverReal AlphaTilde = FSolverReal(2) / (Stiffness[ConstraintIndex] * Dt * Dt);
			if (Stiffness[ConstraintIndex] > 1e14)
			{
				AlphaTilde = FSolverReal(0);
			}

			TVec3<FSolverReal> SpringEdge((FSolverReal)0.);
			for (int32 j = 0; j < Indices[ConstraintIndex].Num(); j++)
			{
				for (int32 alpha = 0; alpha < 3; alpha++)
				{
					SpringEdge[alpha] += Weights[ConstraintIndex][j] * Particles.P(Indices[ConstraintIndex][j])[alpha];
				}
			}
			for (int32 j = 0; j < SecondIndices[ConstraintIndex].Num(); j++)
			{
				SpringEdge -= SecondWeights[ConstraintIndex][j] * SecondParticles.P(SecondIndices[ConstraintIndex][j]);
			}

			FSolverReal Denom = AlphaTilde;
			for (int32 j = 0; j < Indices[ConstraintIndex].Num(); j++)
			{
				Denom += Weights[ConstraintIndex][j] * Weights[ConstraintIndex][j] * Particles.InvM(Indices[ConstraintIndex][j]);
			}
			for (int32 j = 0; j < SecondIndices[ConstraintIndex].Num(); j++)
			{
				Denom += SecondWeights[ConstraintIndex][j] * SecondWeights[ConstraintIndex][j] * SecondParticles.InvM(SecondIndices[ConstraintIndex][j]);
			}
			for (int32 Beta = 0; Beta < 3; Beta++)
			{
				FSolverReal Cj = SpringEdge[Beta];
				FSolverReal DLambda = -Cj - AlphaTilde * LambdaArray[ConstraintIndex * 3 + Beta];
				DLambda /= Denom;
				LambdaArray[ConstraintIndex * 3 + Beta] += DLambda;
				for (int32 j = 0; j < Indices[ConstraintIndex].Num(); j++)
				{
					Particles.P(Indices[ConstraintIndex][j])[Beta] += DLambda * Weights[ConstraintIndex][j] * Particles.InvM(Indices[ConstraintIndex][j]);
				}
				for (int32 j = 0; j < SecondIndices[ConstraintIndex].Num(); j++)
				{
					SecondParticles.P(SecondIndices[ConstraintIndex][j])[Beta] -= DLambda * SecondWeights[ConstraintIndex][j] * SecondParticles.InvM(SecondIndices[ConstraintIndex][j]);
				}
			}
		}

		void VisualizeAllBindings(const FSolverParticlesRange& InParticles, const FSolverReal Dt) const
		{
#if WITH_EDITOR
			auto DoubleVert = [](Chaos::TVec3<FSolverReal> V) { return FVector3d(V.X, V.Y, V.Z); };
			for (int32 i = 0; i < Indices.Num(); i++)
			{
				Chaos::TVec3<FSolverReal> SourcePos((FSolverReal)0.), TargetPos((FSolverReal)0.);
				for (int32 j = 0; j < Indices[i].Num(); j++)
				{
					SourcePos += Weights[i][j] * InParticles.P(Indices[i][j]);
				}
				for (int32 j = 0; j < SecondIndices[i].Num(); j++)
				{
					TargetPos += SecondWeights[i][j] * InParticles.P(SecondIndices[i][j]);
				}

				float ParticleThickness = DebugDrawParams.DebugParticleWidth;
				float LineThickness = DebugDrawParams.DebugLineWidth;

				if (Indices[i].Num() == 1)
				{
					Chaos::FDebugDrawQueue::GetInstance().DrawDebugPoint(DoubleVert(SourcePos), FColor::Red, false, Dt, 0, ParticleThickness);
					for (int32 j = 0; j < SecondIndices[i].Num(); j++)
					{
						Chaos::FDebugDrawQueue::GetInstance().DrawDebugPoint(DoubleVert(InParticles.P(SecondIndices[i][j])), FColor::Green, false, Dt, 0, ParticleThickness);
						Chaos::FDebugDrawQueue::GetInstance().DrawDebugLine(DoubleVert(InParticles.P(SecondIndices[i][j])), DoubleVert(InParticles.P(SecondIndices[i][(j+1) % SecondIndices[i].Num()])), FColor::Green, false, Dt, 0, LineThickness);
					}
				
				}

				if (SecondIndices[i].Num() == 1)
				{
					Chaos::FDebugDrawQueue::GetInstance().DrawDebugPoint(DoubleVert(TargetPos), FColor::Red, false, Dt, 0, ParticleThickness);
					for (int32 j = 0; j < Indices[i].Num(); j++)
					{
						Chaos::FDebugDrawQueue::GetInstance().DrawDebugPoint(DoubleVert(InParticles.P(Indices[i][j])), FColor::Green, false, Dt, 0, ParticleThickness);
						Chaos::FDebugDrawQueue::GetInstance().DrawDebugLine(DoubleVert(InParticles.P(Indices[i][j])), DoubleVert(InParticles.P(Indices[i][(j + 1) % SecondIndices[i].Num()])), FColor::Green, false, Dt, 0, LineThickness);
					}
				}

				Chaos::FDebugDrawQueue::GetInstance().DrawDebugLine(DoubleVert(SourcePos), DoubleVert(TargetPos), FColor::Yellow, false, Dt, 0, LineThickness);
			}
#endif
		}


	protected:
		TArray<TArray<int32>> Indices;
		TArray<TArray<FSolverReal>> Weights;
		TArray<TVector<FSolverReal, 3>> Constraints;
		TArray<TArray<int32>> SecondIndices;
		TArray<TArray<FSolverReal>> SecondWeights;
		TArray<FSolverReal> Stiffness;
		TArray<TArray<int32>> ConstraintsPerColor;
		mutable TArray<FSolverReal> LambdaArray;
		bool VisualizeBindings = false;
		FDeformableXPBDWeightedSpringConstraintParams DebugDrawParams;
	};

	using FDeformableXPBDWeakConstraintParams = FDeformableXPBDWeightedSpringConstraintParams;
	
	template <typename T, typename ParticleType>
	using FXPBDWeakConstraints UE_DEPRECATED(5.8, "Deprecated. this class is to be deleted, use FXPBDWeightedSpringConstraints instead") = FXPBDWeightedSpringConstraints;


}  // End namespace Chaos::Softs

