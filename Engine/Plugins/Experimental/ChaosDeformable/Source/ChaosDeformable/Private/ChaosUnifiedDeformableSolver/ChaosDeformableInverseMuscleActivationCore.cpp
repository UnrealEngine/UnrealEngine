// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationCore.h"

#include "Algo/BinarySearch.h"
#include "Async/ParallelFor.h"
#include "ChaosFlesh/MuscleStreamlineReduction.h"
#include "Chaos/DenseMatrix.h"
#include "Containers/BitArray.h"
#include "Containers/Set.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/TransformCollection.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "GeometryCollection/Facades/CollectionMuscleActivationFacade.h"
#include "GeometryCollection/Facades/CollectionVertexBoneWeightsFacade.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

DEFINE_LOG_CATEGORY(LogInverseMuscleActivation);

namespace Chaos
{
	namespace InverseMuscleActivationCorePrivate
	{
		enum class ESolveMethod : int32
		{
			ActiveSet = 0,
			DualNewton = 1,
		};

		static int32 SolveMethod = int32(ESolveMethod::DualNewton);
		static FAutoConsoleVariableRef CVarSolveMethod(
			TEXT("p.Chaos.Deformable.InverseMuscleActivation.Method"),
			SolveMethod,
			TEXT("Inverse muscle activation solve: 0 = active set (block pin, single release), 1 = dual semismooth Newton on the joint multipliers (default). Both reach the same activations; the active set is kept as a fallback to cross-check the default."));

		static bool bWarmStart = true;
		static FAutoConsoleVariableRef CVarWarmStart(
			TEXT("p.Chaos.Deformable.InverseMuscleActivation.WarmStart"),
			bWarmStart,
			TEXT("Inverse muscle activation: start from the previous solve when the caller keeps a warm start state (e.g. the anim node). Does not change the activations."));

		// Fibers or points per parallel task: below a few hundred the task overhead outweighs the work.
		static constexpr int32 ParallelMinBatchSize = 256;

		static int32 DualNewtonMaxIterations = 30;
		static FAutoConsoleVariableRef CVarDualNewtonMaxIterations(
			TEXT("p.Chaos.Deformable.InverseMuscleActivation.DualNewtonMaxIterations"),
			DualNewtonMaxIterations,
			TEXT("Inverse muscle activation: Newton iteration cap of the dual solve (Method 1)."));

		// Tikhonov term of the Schur matrix relative to its mean diagonal over all fibers; Ridge is also the inverse penalty weight on the torque
		// residual in the regularized problem every method solves. An absolute ridge vanishes next to rigs with large tensions and lever arms.
		static constexpr double RelativeRidge = 1.0e-8;

		static double ComputeRidge(const FInverseMuscleActivationRig& Rig, TConstArrayView<float> FiberSigmaMax, const TArray<double>& W)
		{
			const int32 NumFibers = Rig.NumFibers;
			const int32 NumRows = 3 * Rig.NumJoints;
			double Trace = 0.0;
			for (int32 Row = 0; Row < NumRows; ++Row)
			{
				const double* const WRow = &W[Row * NumFibers];
				for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
				{
					Trace += FMath::Square(WRow[FiberIdx]) / double(FiberSigmaMax[FiberIdx]);
				}
			}
			return RelativeRidge * FMath::Max(Trace / double(FMath::Max(NumRows, 1)), 1.0);
		}

		// Active force-length curve f_a(l) = l(2-l) on [0,2], else 0 (peaks at l=1). Han et al. 2024 eq. 4.
		static FORCEINLINE double ActiveForceLength(double NormalizedLength)
		{
			return (NormalizedLength >= 0.0 && NormalizedLength <= 2.0) ? NormalizedLength * (2.0 - NormalizedLength) : 0.0;
		}

		// Passive force-length curve f_p(l) = e^(l-1) - 1 for l>1, else 0. Han et al. 2024 eq. 4.
		static FORCEINLINE double PassiveForceLength(double NormalizedLength)
		{
			return (NormalizedLength > 1.0) ? (FMath::Exp(NormalizedLength - 1.0) - 1.0) : 0.0;
		}

		// Returns true when Bone is in the (sorted) distal bone set of a joint.
		static FORCEINLINE bool IsDistalBone(const TArray<int32>& SortedDistalBones, int32 Bone)
		{
			return Algo::BinarySearch(SortedDistalBones, Bone) != INDEX_NONE;
		}

		// Assembles the torque-equilibrium matrix W (3*NumJoints x NumFibers, active part) and the RHS b (3*NumJoints,
		// passive streamline tension + the supplied per-joint external torque). Constraint solved is W a + b = 0.
		// OutDiagnostics, when not null, receives the per row passive torque and the per fiber normalized length.
		static void AssembleSystem(
			const FInverseMuscleActivationRig& Rig,
			TConstArrayView<float> FiberSigmaMax,
			double PassiveScale,
			TConstArrayView<bool> MuscleEnabled,
			TConstArrayView<FVector3f> StreamlinePointPositions,
			TConstArrayView<FVector3f> JointPivots,
			TConstArrayView<FVector3f> JointExternalTorque,
			TArray<double>& OutW,
			TArray<double>& OutRHS,
			FInverseMuscleActivationDiagnostics* OutDiagnostics)
		{
			const int32 NumJoints = Rig.NumJoints;
			const int32 NumFibers = Rig.NumFibers;
			const int32 NumRows = 3 * NumJoints;
			OutW.Init(0.0, NumRows * NumFibers);
			OutRHS.Init(0.0, NumRows);
			double* FiberNormalizedLength = nullptr;
			if (OutDiagnostics)
			{
				OutDiagnostics->PassiveTorque.Init(0.0, NumRows);
				OutDiagnostics->FiberNormalizedLength.Init(0.0, NumFibers);
				FiberNormalizedLength = OutDiagnostics->FiberNormalizedLength.GetData();
			}

			// Seed the RHS with the external torque (the active muscle torque W*a must cancel it together with passive tension).
			for (int32 JointIdx = 0; JointIdx < NumJoints; ++JointIdx)
			{
				for (int32 Component = 0; Component < 3; ++Component)
				{
					OutRHS[3 * JointIdx + Component] += JointExternalTorque[JointIdx][Component];
				}
			}

			// Each fiber writes its own column of W and of the passive torque; the passive columns are summed in fiber order afterwards,
			// so the result does not depend on the task split.
			TArray<double> PassiveTorque;
			PassiveTorque.Init(0.0, NumRows * NumFibers);
			ParallelFor(TEXT("InverseMuscleActivation.Assemble"), NumFibers, ParallelMinBatchSize,
				[&Rig, &FiberSigmaMax, PassiveScale, MuscleEnabled, &StreamlinePointPositions, &JointPivots, &OutW, &PassiveTorque, FiberNormalizedLength, NumFibers](int32 FiberIdx)
			{
				const int32 PointStart = Rig.FiberPointStart[FiberIdx];
				const int32 PointCount = Rig.FiberPointCount[FiberIdx];
				const int32 MuscleIdx = Rig.FiberMuscleIndex[FiberIdx];
				if (PointCount < 2 || Rig.FiberRestLength[FiberIdx] <= UE_SMALL_NUMBER
					|| (MuscleEnabled.IsValidIndex(MuscleIdx) && !MuscleEnabled[MuscleIdx]))
				{
					return;
				}

				// Current streamline length -> normalized length l -> active/passive force-length factors.
				double CurrentLength = 0.0;
				for (int32 LocalIdx = 1; LocalIdx < PointCount; ++LocalIdx)
				{
					CurrentLength += (StreamlinePointPositions[PointStart + LocalIdx] - StreamlinePointPositions[PointStart + LocalIdx - 1]).Size();
				}
				const double NormalizedLength = CurrentLength / double(Rig.FiberRestLength[FiberIdx]);
				if (FiberNormalizedLength)
				{
					FiberNormalizedLength[FiberIdx] = NormalizedLength;
				}
				const double Sigma = double(FiberSigmaMax[FiberIdx]);
				const double ActiveCoeff = Sigma * ActiveForceLength(NormalizedLength);
				const double PassiveCoeff = PassiveScale * Sigma * PassiveForceLength(NormalizedLength);

				// Force per unit tension on each point: every segment pulls both its points toward each other, so a straight stretch carries none
				// and a bend pushes into what the fiber wraps around. The joint torque sum_k s_k (p_k - pivot) x F_k is the tension times -dL/dtheta.
				TArray<FVector3f, TInlineAllocator<16>> PointForce;
				PointForce.SetNumZeroed(PointCount);
				for (int32 LocalIdx = 0; LocalIdx + 1 < PointCount; ++LocalIdx)
				{
					const FVector3f Direction = (StreamlinePointPositions[PointStart + LocalIdx + 1] - StreamlinePointPositions[PointStart + LocalIdx]).GetSafeNormal();
					PointForce[LocalIdx] += Direction;
					PointForce[LocalIdx + 1] -= Direction;
				}

				for (const FInverseMuscleActivationRig::FFiberJointCoupling& Coupling : Rig.FiberJointCouplings[FiberIdx])
				{
					const int32 JointIdx = Coupling.JointIndex;
					const float* const Shares = &Rig.FiberJointPointShares[Coupling.ShareStart];
					FVector3f UnitTorque = FVector3f::ZeroVector;
					for (int32 LocalIdx = 0; LocalIdx < PointCount; ++LocalIdx)
					{
						if (Shares[LocalIdx] != 0.f)
						{
							UnitTorque += Shares[LocalIdx] * FVector3f::CrossProduct(StreamlinePointPositions[PointStart + LocalIdx] - JointPivots[JointIdx], PointForce[LocalIdx]);
						}
					}
					if (!UnitTorque.IsNearlyZero())
					{
						for (int32 Component = 0; Component < 3; ++Component)
						{
							OutW[(3 * JointIdx + Component) * NumFibers + FiberIdx] += ActiveCoeff * UnitTorque[Component];
							PassiveTorque[(3 * JointIdx + Component) * NumFibers + FiberIdx] += PassiveCoeff * UnitTorque[Component];
						}
					}
				}
			});
			for (int32 Row = 0; Row < NumRows; ++Row)
			{
				const double* const PassiveRow = &PassiveTorque[Row * NumFibers];
				for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
				{
					OutRHS[Row] += PassiveRow[FiberIdx];
				}
				if (OutDiagnostics)
				{
					double PassiveSum = 0.0;
					for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
					{
						PassiveSum += PassiveRow[FiberIdx];
					}
					OutDiagnostics->PassiveTorque[Row] = PassiveSum;
				}
			}
		}

		// Solves min 1/2 a^T Sigma a s.t. W a + b = 0 with 0 <= a <= UpperBound via Schur least-energy + active-set box clamping.
		// PinState (per fiber: 0 = free, -1 = pinned at 0, +1 = pinned at UpperBound) is the starting active set and returns the final one.
		static void SolveNNLS(const FInverseMuscleActivationRig& Rig, TConstArrayView<float> FiberSigmaMax, const TArray<double>& W, const TArray<double>& RHS, double Ridge, TArray<int8>& PinState, TArray<double>& OutActivation)
		{
			constexpr int32 MaxJointRows = FInverseMuscleActivationRig::MaxJointRows;
			const int32 NumFibers = Rig.NumFibers;
			const int32 NumRows = 3 * Rig.NumJoints;
			OutActivation.Init(0.0, NumFibers);
			if (NumRows == 0 || NumRows > MaxJointRows)
			{
				return;
			}

			const double UpperBound = Rig.bClampToOne ? 1.0 : TNumericLimits<double>::Max();

			if (PinState.Num() != NumFibers)
			{
				PinState.Init(0, NumFibers);
			}
			else if (!Rig.bClampToOne)
			{
				for (int8& State : PinState)
				{
					State = FMath::Min(State, int8(0));
				}
			}

			// The ridge makes this the unique minimizer of 1/2 a^T Sigma a + 1/(2 Ridge) |W a + b|^2 over the box, so any starting active set
			// reaches the same activations.
			auto ColumnDot = [&W, NumRows, NumFibers](int32 FiberIdx, const TArray<double>& Lambda) -> double
			{
				double Sum = 0.0;
				for (int32 Row = 0; Row < NumRows; ++Row)
				{
					Sum += W[Row * NumFibers + FiberIdx] * Lambda[Row];
				}
				return Sum;
			};

			// Block-pin then single-release: a fiber can be pinned and later released, so the active set is not monotonic and the iteration
			// count is not strictly bounded. This is a safety cap (with headroom for pin/release churn), not the convergence guarantee.
			const int32 MaxIterations = 2 * NumFibers + NumRows + 8;
			int32 Iteration = 0;
			for (; Iteration <= MaxIterations; ++Iteration)
			{
				// Effective RHS folds in the fixed contribution of pinned fibers: W_free a_free = -(RHS + W_pinned a_pinned).
				TArray<double> EffectiveRHS = RHS;
				for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
				{
					if (PinState[FiberIdx] != 0)
					{
						const double PinnedValue = (PinState[FiberIdx] > 0) ? UpperBound : 0.0;
						if (PinnedValue != 0.0)
						{
							for (int32 Row = 0; Row < NumRows; ++Row)
							{
								EffectiveRHS[Row] += W[Row * NumFibers + FiberIdx] * PinnedValue;
							}
						}
					}
				}

				// Schur matrix M = sum_{free} (1/sigma) * outer(W[:,beta], W[:,beta]) + ridge*I.
				TDenseMatrix<MaxJointRows * MaxJointRows> M;
				M.Init(NumRows, NumRows, 0.0);
				for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
				{
					if (PinState[FiberIdx] == 0)
					{
						const double InvSigma = 1.0 / double(FiberSigmaMax[FiberIdx]);
						for (int32 RowA = 0; RowA < NumRows; ++RowA)
						{
							const double WA = W[RowA * NumFibers + FiberIdx];
							if (WA != 0.0)
							{
								for (int32 RowB = 0; RowB < NumRows; ++RowB)
								{
									M.At(RowA, RowB) += InvSigma * WA * W[RowB * NumFibers + FiberIdx];
								}
							}
						}
					}
				}
				for (int32 Row = 0; Row < NumRows; ++Row)
				{
					M.At(Row, Row) += Ridge;
				}

				// Solve M lambda = EffectiveRHS.
				TDenseMatrix<MaxJointRows> B, X;
				B.SetDimensions(NumRows, 1);
				for (int32 Row = 0; Row < NumRows; ++Row)
				{
					B.At(Row, 0) = EffectiveRHS[Row];
				}
				TArray<double> Lambda;
				Lambda.Init(0.0, NumRows);
				if (FDenseMatrixSolver::SolvePositiveDefinite(M, B, X))
				{
					for (int32 Row = 0; Row < NumRows; ++Row)
					{
						Lambda[Row] = X.At(Row, 0);
					}
				}

				// Free activations: a_beta = -(1/sigma) * (W^T lambda)_beta. Pinned stay at their bound.
				for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
				{
					if (PinState[FiberIdx] == 0)
					{
						OutActivation[FiberIdx] = -(1.0 / double(FiberSigmaMax[FiberIdx])) * ColumnDot(FiberIdx, Lambda);
					}
					else
					{
						OutActivation[FiberIdx] = (PinState[FiberIdx] > 0) ? UpperBound : 0.0;
					}
				}

				// Pin every free fiber that violates its bound this iteration (block step). Pinning all violators at once converges in
				// far fewer subproblem solves than a single worst-violator pivot; the release phase below re-frees any that were over-pinned.
				bool bPinnedAny = false;
				for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
				{
					if (PinState[FiberIdx] == 0)
					{
						if (OutActivation[FiberIdx] < 0.0)
						{
							PinState[FiberIdx] = -1;
							OutActivation[FiberIdx] = 0.0;
							bPinnedAny = true;
						}
						else if (OutActivation[FiberIdx] > UpperBound)
						{
							PinState[FiberIdx] = 1;
							OutActivation[FiberIdx] = UpperBound;
							bPinnedAny = true;
						}
					}
				}
				if (bPinnedAny)
				{
					continue;
				}

				// No free violations: release a pinned fiber whose KKT multiplier says it should re-enter the interior.
				int32 ReleaseFiber = INDEX_NONE;
				double BestReleaseGain = 0.0;
				for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
				{
					if (PinState[FiberIdx] != 0)
					{
						// Gradient of the Lagrangian wrt this fiber: sigma*a + (W^T lambda).
						const double Gradient = double(FiberSigmaMax[FiberIdx]) * OutActivation[FiberIdx] + ColumnDot(FiberIdx, Lambda);
						if (PinState[FiberIdx] < 0 && Gradient < -BestReleaseGain) // pinned low wants to increase
						{
							BestReleaseGain = -Gradient;
							ReleaseFiber = FiberIdx;
						}
						else if (PinState[FiberIdx] > 0 && Gradient > BestReleaseGain) // pinned high wants to decrease
						{
							BestReleaseGain = Gradient;
							ReleaseFiber = FiberIdx;
						}
					}
				}
				if (ReleaseFiber != INDEX_NONE)
				{
					PinState[ReleaseFiber] = 0;
					continue;
				}

				// Feasible and KKT-clean.
				break;
			}

			UE_CLOGF(Iteration > MaxIterations, LogInverseMuscleActivation, Verbose, "Inverse muscle activation NNLS hit the iteration cap (%d fibers); the activation result may be sub-optimal.", NumFibers);
			UE_LOGF(LogInverseMuscleActivation, VeryVerbose, "Inverse muscle activation active set: %d iterations.", Iteration);
		}

		// Maximizes the concave dual of the same regularized problem,
		// g(lambda) = sum_i min_{0 <= a_i <= U} (1/2 sigma_i a_i^2 + a_i w_i.lambda) + b.lambda - Ridge/2 |lambda|^2,
		// where each fiber's minimizer is clamp(-w_i.lambda / sigma_i, 0, U) in closed form. Only the NumRows multipliers are iterated (semismooth
		// Newton with an exact line search); the generalized Hessian is minus the Schur matrix of the unclamped fibers, so no active set is pivoted.
		// Lambda is the starting point and returns the result.
		static void SolveDualNewton(const FInverseMuscleActivationRig& Rig, TConstArrayView<float> FiberSigmaMax, const TArray<double>& W, const TArray<double>& RHS, double Ridge, TArray<double>& Lambda, TArray<double>& OutActivation)
		{
			constexpr int32 MaxJointRows = FInverseMuscleActivationRig::MaxJointRows;
			const int32 NumFibers = Rig.NumFibers;
			const int32 NumRows = 3 * Rig.NumJoints;
			OutActivation.Init(0.0, NumFibers);
			if (NumRows == 0 || NumRows > MaxJointRows)
			{
				return;
			}

			const double UpperBound = Rig.bClampToOne ? 1.0 : TNumericLimits<double>::Max();
			if (Lambda.Num() != NumRows)
			{
				Lambda.Init(0.0, NumRows);
			}

			for (const double Value : Lambda)
			{
				if (!FMath::IsFinite(Value))
				{
					Lambda.Init(0.0, NumRows);
					break;
				}
			}

			// Per fiber w_i.v for a row-space vector v (row-major W keeps this a streaming pass).
			auto ProjectRows = [&W, NumRows, NumFibers](const TArray<double>& RowVector, TArray<double>& OutPerFiber)
			{
				OutPerFiber.Init(0.0, NumFibers);
				for (int32 Row = 0; Row < NumRows; ++Row)
				{
					const double RowValue = RowVector[Row];
					if (RowValue != 0.0)
					{
						const double* const WRow = &W[Row * NumFibers];
						for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
						{
							OutPerFiber[FiberIdx] += WRow[FiberIdx] * RowValue;
						}
					}
				}
			};

			double RHSNormSq = 0.0;
			for (int32 Row = 0; Row < NumRows; ++Row)
			{
				RHSNormSq += FMath::Square(RHS[Row]);
			}
			// Residuals of about 1e-8 of the joint torque already match the converged activations to about 1e-7.
			const double GradientTolerance = 1.0e-8 * (FMath::Sqrt(RHSNormSq) + 1.0);
			constexpr int32 MaxBisections = 60;

			TArray<double> WLambda, WDirection, Gradient, Direction;
			Gradient.SetNumUninitialized(NumRows);
			Direction.SetNumUninitialized(NumRows);
			ProjectRows(Lambda, WLambda);
			for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
			{
				OutActivation[FiberIdx] = FMath::Clamp(-WLambda[FiberIdx] / double(FiberSigmaMax[FiberIdx]), 0.0, UpperBound);
			}
			double GradientNorm = 0.0;
			int32 Iteration = 0;
			bool bConverged = false;
			const int32 MaxIterations = FMath::Max(DualNewtonMaxIterations, 1);
			for (; Iteration < MaxIterations; ++Iteration)
			{
				// Gradient of the dual: torque residual W a + b - Ridge lambda.
				double GradientNormSq = 0.0;
				for (int32 Row = 0; Row < NumRows; ++Row)
				{
					const double* const WRow = &W[Row * NumFibers];
					double Sum = RHS[Row] - Ridge * Lambda[Row];
					for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
					{
						Sum += WRow[FiberIdx] * OutActivation[FiberIdx];
					}
					Gradient[Row] = Sum;
					GradientNormSq += Sum * Sum;
				}
				GradientNorm = FMath::Sqrt(GradientNormSq);
				if (GradientNorm <= GradientTolerance)
				{
					bConverged = true;
					break;
				}

				TDenseMatrix<MaxJointRows * MaxJointRows> M;
				M.Init(NumRows, NumRows, 0.0);
				for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
				{
					const double Sigma = double(FiberSigmaMax[FiberIdx]);
					const double Unclamped = -WLambda[FiberIdx] / Sigma;
					if (Unclamped > 0.0 && Unclamped < UpperBound)
					{
						const double InvSigma = 1.0 / Sigma;
						for (int32 RowA = 0; RowA < NumRows; ++RowA)
						{
							const double WA = W[RowA * NumFibers + FiberIdx];
							if (WA != 0.0)
							{
								for (int32 RowB = 0; RowB < NumRows; ++RowB)
								{
									M.At(RowA, RowB) += InvSigma * WA * W[RowB * NumFibers + FiberIdx];
								}
							}
						}
					}
				}
				for (int32 Row = 0; Row < NumRows; ++Row)
				{
					M.At(Row, Row) += Ridge;
				}

				TDenseMatrix<MaxJointRows> B, X;
				B.SetDimensions(NumRows, 1);
				for (int32 Row = 0; Row < NumRows; ++Row)
				{
					B.At(Row, 0) = Gradient[Row];
				}
				if (!FDenseMatrixSolver::SolvePositiveDefinite(M, B, X))
				{
					break;
				}
				double Slope = 0.0;
				for (int32 Row = 0; Row < NumRows; ++Row)
				{
					Direction[Row] = X.At(Row, 0);
					Slope += Direction[Row] * Gradient[Row];
				}
				if (Slope <= 0.0)
				{
					break;
				}

				// Exact line search: the dual is concave and piecewise quadratic along the direction, so its slope
				// phi'(t) = d.(b - Ridge lambda) - t Ridge |d|^2 + sum_i (w_i.d) a_i(t) decreases monotonically; bisect its root on [0, 1].
				// The Newton matrix only sees the currently unclamped fibers, so a full step can overshoot by orders of magnitude when many fibers unclamp along the way.
				ProjectRows(Direction, WDirection);
				double SlopeBase = 0.0;
				double DirectionNormSq = 0.0;
				for (int32 Row = 0; Row < NumRows; ++Row)
				{
					SlopeBase += Direction[Row] * (RHS[Row] - Ridge * Lambda[Row]);
					DirectionNormSq += FMath::Square(Direction[Row]);
				}
				auto SlopeAt = [&](double Step) -> double
				{
					double Sum = SlopeBase - Step * Ridge * DirectionNormSq;
					for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
					{
						const double Sigma = double(FiberSigmaMax[FiberIdx]);
						Sum += WDirection[FiberIdx] * FMath::Clamp(-(WLambda[FiberIdx] + Step * WDirection[FiberIdx]) / Sigma, 0.0, UpperBound);
					}
					return Sum;
				};
				double Step = 1.0;
				if (SlopeAt(1.0) < 0.0)
				{
					double Low = 0.0;
					double High = 1.0;
					for (int32 Bisection = 0; Bisection < MaxBisections; ++Bisection)
					{
						const double Mid = 0.5 * (Low + High);
						(SlopeAt(Mid) > 0.0 ? Low : High) = Mid;
					}
					Step = 0.5 * (Low + High);
				}
				if (Step <= 0.0)
				{
					break;
				}

				for (int32 Row = 0; Row < NumRows; ++Row)
				{
					Lambda[Row] += Step * Direction[Row];
				}
				ProjectRows(Lambda, WLambda);
				for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
				{
					OutActivation[FiberIdx] = FMath::Clamp(-WLambda[FiberIdx] / double(FiberSigmaMax[FiberIdx]), 0.0, UpperBound);
				}
			}

			UE_CLOGF(!bConverged, LogInverseMuscleActivation, Verbose, "Inverse muscle activation dual Newton stopped before converging (%d fibers, %d iterations, residual %g).", NumFibers, Iteration, GradientNorm);
			UE_LOGF(LogInverseMuscleActivation, VeryVerbose, "Inverse muscle activation dual Newton: %d iterations, residual %g.", Iteration, GradientNorm);
		}
	} // namespace InverseMuscleActivationCorePrivate

	void FInverseMuscleActivationBakeSchema::DefineSchema(FManagedArrayCollection& Collection)
	{
		const int32 NumPoints = Collection.NumElements(GeometryCollection::Facades::FMuscleActivationFacade::StreamlinePointGroupName);
		if (!Collection.HasGroup(StreamlinePointGroupName))
		{
			Collection.AddGroup(StreamlinePointGroupName);
		}
		const int32 NumExisting = Collection.NumElements(StreamlinePointGroupName);
		if (NumExisting < NumPoints)
		{
			Collection.AddElements(NumPoints - NumExisting, StreamlinePointGroupName);
		}
		else if (NumExisting > NumPoints)
		{
			Collection.RemoveElements(StreamlinePointGroupName, NumExisting - NumPoints, NumPoints);
		}
		Collection.AddAttribute<TArray<int32>>(PointBoneIndicesAttributeName, StreamlinePointGroupName, FManagedArrayCollection::FConstructionParameters(FTransformCollection::TransformGroup));
		Collection.AddAttribute<TArray<float>>(PointBoneWeightsAttributeName, StreamlinePointGroupName);
		Collection.AddAttribute<float>(BoneMassAttributeName, FTransformCollection::TransformGroup);
		Collection.AddAttribute<FVector3f>(BoneRestCOMAttributeName, FTransformCollection::TransformGroup);
	}

	bool FInverseMuscleActivationBakeSchema::HasStreamlinePointSkinning(const FManagedArrayCollection& Collection)
	{
		const int32 NumPoints = Collection.NumElements(GeometryCollection::Facades::FMuscleActivationFacade::StreamlinePointGroupName);
		return NumPoints > 0
			&& Collection.NumElements(StreamlinePointGroupName) == NumPoints
			&& Collection.FindAttributeTyped<TArray<int32>>(PointBoneIndicesAttributeName, StreamlinePointGroupName) != nullptr
			&& Collection.FindAttributeTyped<TArray<float>>(PointBoneWeightsAttributeName, StreamlinePointGroupName) != nullptr;
	}

	bool FInverseMuscleActivationBakeSchema::HasBoneMass(const FManagedArrayCollection& Collection)
	{
		return Collection.FindAttributeTyped<float>(BoneMassAttributeName, FTransformCollection::TransformGroup) != nullptr
			&& Collection.FindAttributeTyped<FVector3f>(BoneRestCOMAttributeName, FTransformCollection::TransformGroup) != nullptr;
	}

	namespace InverseMuscleActivationCorePrivate
	{
		// Body of FInverseMuscleActivationRig::BuildFromCollection. Kept as a free function so its locals, which mirror the rig member names,
		// do not hide class members (MSVC C4458 also applies to static member functions).
		static bool BuildRigFromCollection(const FManagedArrayCollection& Collection, bool bInClampToOne, FInverseMuscleActivationRig& OutRig)
		{
			OutRig = FInverseMuscleActivationRig();
			OutRig.bClampToOne = bInClampToOne;

			const GeometryCollection::Facades::FMuscleActivationFacade MuscleFacade(Collection);
			const int32 NumMuscles = MuscleFacade.NumMuscles();
			const int32 NumFibers = MuscleFacade.NumStreamlines();
			if (NumMuscles == 0 || NumFibers == 0)
			{
				return false;
			}

			const TManagedArray<FVector3f>* RestVertex = Collection.FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
			if (!RestVertex)
			{
				return false;
			}
			const int32 NumVertices = RestVertex->Num();

			// Vertex -> dominant bone (for distal-mass assignment and origin/insertion attachment bone).
			TArray<int32> VertexDominantBone;
			const GeometryCollection::Facades::FVertexBoneWeightsFacade BoneWeights(Collection);
			VertexDominantBone.Init(INDEX_NONE, NumVertices);
			if (BoneWeights.HasValidBoneIndicesAndWeights())
			{
				const TManagedArray<TArray<int32>>& BoneIndices = BoneWeights.GetBoneIndices();
				const TManagedArray<TArray<float>>& BoneWeightValues = BoneWeights.GetBoneWeights();
				for (int32 VertexIdx = 0; VertexIdx < VertexDominantBone.Num(); ++VertexIdx)
				{
					if (BoneIndices.IsValidIndex(VertexIdx) && !BoneIndices[VertexIdx].IsEmpty())
					{
						VertexDominantBone[VertexIdx] = FInverseMuscleActivationRig::FindDominantBone(BoneIndices[VertexIdx], BoneWeightValues[VertexIdx]);
					}
				}
			}

			// Per-fiber data + per-muscle fiber weights (a reduced streamline stands for the streamlines it replaced).
			const TManagedArray<float>* const StreamlineWeight = Collection.FindAttribute<float>(
				ChaosFlesh::MuscleStreamlineWeightAttribute, GeometryCollection::Facades::FMuscleActivationFacade::StreamlineGroupName);
			TArray<int32> FiberMuscleIndex;
			TArray<float> FiberRestLength;
			TArray<int32> FiberPointStart;
			TArray<int32> FiberPointCount;
			TArray<float> FiberWeight;
			TArray<float> FiberSigmaMax;
			TArray<float> MuscleFiberWeight;
			FiberMuscleIndex.SetNum(NumFibers);
			FiberRestLength.SetNum(NumFibers);
			FiberPointStart.SetNum(NumFibers);
			FiberPointCount.SetNum(NumFibers);
			FiberWeight.SetNum(NumFibers);
			FiberSigmaMax.SetNum(NumFibers);
			MuscleFiberWeight.Init(0.f, NumMuscles);
			for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
			{
				const GeometryCollection::Facades::FMuscleStreamlineData StreamlineData = MuscleFacade.GetStreamlineData(FiberIdx);
				FiberMuscleIndex[FiberIdx] = StreamlineData.MuscleIndex;
				FiberRestLength[FiberIdx] = StreamlineData.RestLength;
				FiberWeight[FiberIdx] = (StreamlineWeight && StreamlineWeight->IsValidIndex(FiberIdx)) ? FMath::Max((*StreamlineWeight)[FiberIdx], UE_SMALL_NUMBER) : 1.f;
				if (MuscleFiberWeight.IsValidIndex(StreamlineData.MuscleIndex))
				{
					MuscleFiberWeight[StreamlineData.MuscleIndex] += FiberWeight[FiberIdx];
				}
			}
			// Recover the flat point ranges from the streamline rest data (contiguous in fiber order). The StreamlinePointStart attribute is
			// intentionally not used, to keep the established running-cursor behavior.
			int32 PointCursor = 0;
			for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
			{
				const GeometryCollection::Facades::FMuscleStreamlineData StreamlineData = MuscleFacade.GetStreamlineData(FiberIdx);
				FiberPointStart[FiberIdx] = PointCursor;
				FiberPointCount[FiberIdx] = StreamlineData.Points.Num();
				PointCursor += StreamlineData.Points.Num();
			}
			// Each muscle's origin/insertion bone is the authored bone when set, else the dominant bone of its origin/insertion vertex. Skin weights
			// near joints and the scapula often point to the wrong bone, so authored anatomical bones take precedence.
			const TManagedArray<int32>* const AuthoredOriginBone = Collection.FindAttributeTyped<int32>(
				FInverseMuscleActivationBakeSchema::MuscleOriginBoneAttributeName, GeometryCollection::Facades::FMuscleActivationFacade::GroupName);
			const TManagedArray<int32>* const AuthoredInsertionBone = Collection.FindAttributeTyped<int32>(
				FInverseMuscleActivationBakeSchema::MuscleInsertionBoneAttributeName, GeometryCollection::Facades::FMuscleActivationFacade::GroupName);
			const int32 NumTransforms = Collection.NumElements(FTransformCollection::TransformGroup);
			const auto AttachmentBone = [&VertexDominantBone, NumTransforms](const TManagedArray<int32>* Authored, int32 MuscleIdx, int32 VertexIdx)
			{
				if (Authored && Authored->IsValidIndex(MuscleIdx) && (*Authored)[MuscleIdx] >= 0 && (*Authored)[MuscleIdx] < NumTransforms)
				{
					return (*Authored)[MuscleIdx];
				}
				return VertexDominantBone.IsValidIndex(VertexIdx) ? VertexDominantBone[VertexIdx] : INDEX_NONE;
			};
			TArray<int32> MuscleOriginBone;
			TArray<int32> MuscleInsertionBone;
			TArray<FName> MuscleCurveName;
			MuscleOriginBone.Init(INDEX_NONE, NumMuscles);
			MuscleInsertionBone.Init(INDEX_NONE, NumMuscles);
			MuscleCurveName.Init(NAME_None, NumMuscles);
			for (int32 MuscleIdx = 0; MuscleIdx < NumMuscles; ++MuscleIdx)
			{
				const GeometryCollection::Facades::FMuscleActivationData MuscleData = MuscleFacade.GetMuscleActivationData(MuscleIdx);
				MuscleOriginBone[MuscleIdx] = AttachmentBone(AuthoredOriginBone, MuscleIdx, MuscleData.OriginInsertionPair[0]);
				MuscleInsertionBone[MuscleIdx] = AttachmentBone(AuthoredInsertionBone, MuscleIdx, MuscleData.OriginInsertionPair[1]);
				const FString CurveName = MuscleFacade.FindMuscleCurveName(MuscleIdx);
				if (!CurveName.IsEmpty())
				{
					MuscleCurveName[MuscleIdx] = FName(*CurveName);
				}
			}
			// Per-fiber peak isometric tension = whole-muscle tension distributed across its fibers by weight.
			for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
			{
				const int32 MuscleIdx = FiberMuscleIndex[FiberIdx];
				const float MuscleWeight = MuscleFiberWeight.IsValidIndex(MuscleIdx) ? FMath::Max(MuscleFiberWeight[MuscleIdx], UE_SMALL_NUMBER) : FiberWeight[FiberIdx];
				const float MuscleTension = (MuscleIdx != INDEX_NONE) ? MuscleFacade.GetPeakIsometricTension(MuscleIdx) : 1.f;
				FiberSigmaMax[FiberIdx] = FMath::Max(MuscleTension * FiberWeight[FiberIdx] / MuscleWeight, UE_SMALL_NUMBER);
			}

			// Enabled joints: a per-bone bool authored on the TransformGroup by the inverse-activation joints node.
			const TManagedArray<bool>* JointEnabled = Collection.FindAttribute<bool>("InverseDynamicsJointEnabled", FTransformCollection::TransformGroup);
			const TManagedArray<int32>* Parent = Collection.FindAttribute<int32>(FTransformCollection::ParentAttribute, FTransformCollection::TransformGroup);
			if (!JointEnabled || !Parent)
			{
				UE_LOGF(LogInverseMuscleActivation, Warning, "Inverse muscle activation enabled but no enabled joints found; add an InverseMuscleActivationJoints node.");
				return false;
			}
			const int32 NumBones = Collection.NumElements(FTransformCollection::TransformGroup);
			// Children adjacency for subtree (distal set) computation.
			TArray<TArray<int32>> Children;
			Children.SetNum(NumBones);
			for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
			{
				const int32 ParentIdx = (*Parent)[BoneIdx];
				if (Children.IsValidIndex(ParentIdx))
				{
					Children[ParentIdx].Add(BoneIdx);
				}
			}
			TArray<int32> JointBoneIndices;
			TArray<TSet<int32>> JointBoneSubtree;
			for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
			{
				if ((*JointEnabled)[BoneIdx])
				{
					// Subtree rooted at this bone (the bone itself plus all descendants): articulating the joint moves all of them.
					TSet<int32> Subtree;
					TArray<int32> Stack;
					Stack.Push(BoneIdx);
					while (Stack.Num() > 0)
					{
						const int32 Current = Stack.Pop();
						bool bAlready = false;
						Subtree.Add(Current, &bAlready);
						if (!bAlready)
						{
							for (int32 Child : Children[Current])
							{
								Stack.Push(Child);
							}
						}
					}
					JointBoneIndices.Add(BoneIdx);
					JointBoneSubtree.Add(MoveTemp(Subtree));
				}
			}
			const int32 NumJoints = JointBoneIndices.Num();
			if (NumJoints == 0)
			{
				return false;
			}
			if (3 * NumJoints > FInverseMuscleActivationRig::MaxJointRows)
			{
				UE_LOGF(LogInverseMuscleActivation, Warning, "Inverse muscle activation: %d enabled joints exceed the %d-row solver cap; disable some joints.", NumJoints, FInverseMuscleActivationRig::MaxJointRows / 3);
				return false;
			}

			// Distal-vertex sets for the gravity term: vertices whose dominant bone is in the joint's subtree.
			TArray<TArray<int32>> JointDistalVertices;
			JointDistalVertices.SetNum(NumJoints);
			for (int32 VertexIdx = 0; VertexIdx < VertexDominantBone.Num(); ++VertexIdx)
			{
				const int32 Bone = VertexDominantBone[VertexIdx];
				if (Bone != INDEX_NONE)
				{
					for (int32 JointIdx = 0; JointIdx < NumJoints; ++JointIdx)
					{
						if (JointBoneSubtree[JointIdx].Contains(Bone))
						{
							JointDistalVertices[JointIdx].Add(VertexIdx);
						}
					}
				}
			}

			// A muscle attached to one bone (or two bones between the same enabled joints) acts on nothing: usually a wrong attachment bone.
			for (int32 MuscleIdx = 0; MuscleIdx < NumMuscles; ++MuscleIdx)
			{
				const int32 OriginBone = MuscleOriginBone[MuscleIdx];
				const int32 InsertionBone = MuscleInsertionBone[MuscleIdx];
				if (MuscleCurveName[MuscleIdx] != NAME_None && OriginBone != INDEX_NONE && InsertionBone != INDEX_NONE
					&& !JointBoneSubtree.ContainsByPredicate([OriginBone, InsertionBone](const TSet<int32>& Subtree) { return Subtree.Contains(OriginBone) != Subtree.Contains(InsertionBone); }))
				{
					UE_LOGF(LogInverseMuscleActivation, Warning, "Inverse muscle activation: muscle %ls origin and insertion bones do not cross an enabled joint; it acts on no joint. Set its bones on the InverseMuscleActivationJoints node.", *MuscleCurveName[MuscleIdx].ToString());
				}
			}

			// Static fiber->joint couplings with each point's share of the joint motion. A fiber whose points all have the same share moves rigidly
			// with the joint (or not at all), so its internal forces cancel about it and it is not coupled.
			// The share is the point's skin weight on the joint's subtree when the skinning moves the fiber ends like the origin/insertion bones do.
			// Near the scapula the skinning can favor the wrong bone at each end, which would flip the moment; those fibers instead move with the
			// origin bone on the half nearer the muscle's origin vertex and with the insertion bone on the other half.
			const bool bHasPointSkinning = FInverseMuscleActivationBakeSchema::HasStreamlinePointSkinning(Collection);
			const TManagedArray<TArray<int32>>* const PointBoneIndices = bHasPointSkinning
				? Collection.FindAttributeTyped<TArray<int32>>(FInverseMuscleActivationBakeSchema::PointBoneIndicesAttributeName, FInverseMuscleActivationBakeSchema::StreamlinePointGroupName) : nullptr;
			const TManagedArray<TArray<float>>* const PointBoneWeights = bHasPointSkinning
				? Collection.FindAttributeTyped<TArray<float>>(FInverseMuscleActivationBakeSchema::PointBoneWeightsAttributeName, FInverseMuscleActivationBakeSchema::StreamlinePointGroupName) : nullptr;
			TArray<FVector3f> MuscleOriginPosition;
			TArray<FVector3f> MuscleInsertionPosition;
			TBitArray<> bMuscleHasEndPositions(false, NumMuscles);
			MuscleOriginPosition.Init(FVector3f::ZeroVector, NumMuscles);
			MuscleInsertionPosition.Init(FVector3f::ZeroVector, NumMuscles);
			for (int32 MuscleIdx = 0; MuscleIdx < NumMuscles; ++MuscleIdx)
			{
				const FIntVector2 OriginInsertionPair = MuscleFacade.GetMuscleActivationData(MuscleIdx).OriginInsertionPair;
				if (RestVertex->IsValidIndex(OriginInsertionPair[0]) && RestVertex->IsValidIndex(OriginInsertionPair[1]))
				{
					MuscleOriginPosition[MuscleIdx] = (*RestVertex)[OriginInsertionPair[0]];
					MuscleInsertionPosition[MuscleIdx] = (*RestVertex)[OriginInsertionPair[1]];
					bMuscleHasEndPositions[MuscleIdx] = true;
				}
			}
			TArray<TArray<FInverseMuscleActivationRig::FFiberJointCoupling>> FiberJointCouplings;
			FiberJointCouplings.SetNum(NumFibers);
			TArray<float> FiberJointPointShares;
			constexpr float MinSkinShareEndDifference = 0.1f;
			TArray<float> SkinShares;
			TBitArray<> bPointOnOriginHalf;
			TArray<float> PointArcLength;
			for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
			{
				const int32 PointCount = FiberPointCount[FiberIdx];
				if (PointCount < 2)
				{
					continue;
				}
				const int32 MuscleIdx = FiberMuscleIndex[FiberIdx];
				const int32 OriginBone = MuscleOriginBone.IsValidIndex(MuscleIdx) ? MuscleOriginBone[MuscleIdx] : INDEX_NONE;
				const int32 InsertionBone = MuscleInsertionBone.IsValidIndex(MuscleIdx) ? MuscleInsertionBone[MuscleIdx] : INDEX_NONE;

				const TArray<FVector3f> Points = MuscleFacade.GetStreamlineData(FiberIdx).Points;
				PointArcLength.SetNumUninitialized(PointCount);
				PointArcLength[0] = 0.f;
				for (int32 LocalIdx = 1; LocalIdx < PointCount; ++LocalIdx)
				{
					PointArcLength[LocalIdx] = PointArcLength[LocalIdx - 1] + FVector3f::Distance(Points[LocalIdx], Points[LocalIdx - 1]);
				}
				// Points run from origin to insertion; the end distances guard against a streamline traced the other way.
				bool bFirstPointAtOrigin = true;
				if (MuscleIdx != INDEX_NONE && bMuscleHasEndPositions[MuscleIdx])
				{
					const FVector3f& First = Points[0];
					const FVector3f& Last = Points[PointCount - 1];
					bFirstPointAtOrigin = FVector3f::Distance(First, MuscleOriginPosition[MuscleIdx]) + FVector3f::Distance(Last, MuscleInsertionPosition[MuscleIdx])
						<= FVector3f::Distance(First, MuscleInsertionPosition[MuscleIdx]) + FVector3f::Distance(Last, MuscleOriginPosition[MuscleIdx]);
				}
				const float HalfLength = 0.5f * PointArcLength[PointCount - 1];
				bPointOnOriginHalf.Init(false, PointCount);
				for (int32 LocalIdx = 0; LocalIdx < PointCount; ++LocalIdx)
				{
					bPointOnOriginHalf[LocalIdx] = (PointArcLength[LocalIdx] < HalfLength) == bFirstPointAtOrigin;
				}

				for (int32 JointIdx = 0; JointIdx < NumJoints; ++JointIdx)
				{
					// A muscle only acts on the joints between its origin and insertion bones.
					const TSet<int32>& Subtree = JointBoneSubtree[JointIdx];
					const float OriginShare = (OriginBone != INDEX_NONE && Subtree.Contains(OriginBone)) ? 1.f : 0.f;
					const float InsertionShare = (InsertionBone != INDEX_NONE && Subtree.Contains(InsertionBone)) ? 1.f : 0.f;
					if (OriginShare == InsertionShare)
					{
						continue;
					}
					SkinShares.Init(0.f, PointCount);
					if (bHasPointSkinning)
					{
						const int32 PointStart = FiberPointStart[FiberIdx];
						for (int32 LocalIdx = 0; LocalIdx < PointCount; ++LocalIdx)
						{
							const TArray<int32>& Bones = (*PointBoneIndices)[PointStart + LocalIdx];
							const TArray<float>& Weights = (*PointBoneWeights)[PointStart + LocalIdx];
							for (int32 Influence = 0; Influence < Bones.Num() && Influence < Weights.Num(); ++Influence)
							{
								if (Subtree.Contains(Bones[Influence]))
								{
									SkinShares[LocalIdx] += Weights[Influence];
								}
							}
						}
					}
					const float SkinOriginShare = SkinShares[bFirstPointAtOrigin ? 0 : PointCount - 1];
					const float SkinInsertionShare = SkinShares[bFirstPointAtOrigin ? PointCount - 1 : 0];
					const bool bSkinAgreesWithBones = (SkinInsertionShare - SkinOriginShare) * (InsertionShare - OriginShare) >= MinSkinShareEndDifference;
					FiberJointCouplings[FiberIdx].Add({ JointIdx, FiberJointPointShares.Num() });
					for (int32 LocalIdx = 0; LocalIdx < PointCount; ++LocalIdx)
					{
						FiberJointPointShares.Add(bSkinAgreesWithBones ? SkinShares[LocalIdx] : (bPointOnOriginHalf[LocalIdx] ? OriginShare : InsertionShare));
					}
				}
			}

			// Sorted distal bone sets (the subtree as an array, for the per-bone gravity path and the external point force helper).
			TArray<TArray<int32>> JointDistalBones;
			JointDistalBones.SetNum(NumJoints);
			for (int32 JointIdx = 0; JointIdx < NumJoints; ++JointIdx)
			{
				JointDistalBones[JointIdx] = JointBoneSubtree[JointIdx].Array();
				JointDistalBones[JointIdx].Sort();
			}

			// Bone names and parents (lets runtime consumers map collection bones to skeleton bones).
			TArray<FName> BoneName;
			TArray<int32> BoneParent;
			BoneName.Init(NAME_None, NumBones);
			BoneParent.SetNum(NumBones);
			const TManagedArray<FString>* BoneNameAttribute = Collection.FindAttributeTyped<FString>(FTransformCollection::BoneNameAttribute, FTransformCollection::TransformGroup);
			for (int32 BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
			{
				BoneParent[BoneIdx] = (*Parent)[BoneIdx];
				if (BoneNameAttribute && !(*BoneNameAttribute)[BoneIdx].IsEmpty())
				{
					BoneName[BoneIdx] = FName(*(*BoneNameAttribute)[BoneIdx]);
				}
			}

			OutRig.NumMuscles = NumMuscles;
			OutRig.NumFibers = NumFibers;
			OutRig.NumJoints = NumJoints;
			OutRig.NumBones = NumBones;
			OutRig.NumVertices = NumVertices;
			OutRig.RestStreamlinePoints = MuscleFacade.GetAllStreamlinePoints();
			OutRig.NumStreamlinePoints = OutRig.RestStreamlinePoints.Num();
			OutRig.NumFiberPoints = PointCursor;
			OutRig.FiberMuscleIndex = MoveTemp(FiberMuscleIndex);
			OutRig.FiberPointStart = MoveTemp(FiberPointStart);
			OutRig.FiberPointCount = MoveTemp(FiberPointCount);
			OutRig.FiberRestLength = MoveTemp(FiberRestLength);
			OutRig.FiberWeight = MoveTemp(FiberWeight);
			OutRig.FiberSigmaMax = MoveTemp(FiberSigmaMax);
			OutRig.FiberJointCouplings = MoveTemp(FiberJointCouplings);
			OutRig.FiberJointPointShares = MoveTemp(FiberJointPointShares);
			OutRig.MuscleFiberWeight = MoveTemp(MuscleFiberWeight);
			OutRig.MuscleOriginBone = MoveTemp(MuscleOriginBone);
			OutRig.MuscleInsertionBone = MoveTemp(MuscleInsertionBone);
			OutRig.MuscleCurveName = MoveTemp(MuscleCurveName);
			OutRig.JointBoneIndices = MoveTemp(JointBoneIndices);
			OutRig.JointDistalBones = MoveTemp(JointDistalBones);
			OutRig.JointDistalVertices = MoveTemp(JointDistalVertices);
			OutRig.BoneName = MoveTemp(BoneName);
			OutRig.BoneParent = MoveTemp(BoneParent);
			OutRig.VertexDominantBone = MoveTemp(VertexDominantBone);

			// Optional bake data: per bone mass/COM and per streamline point skinning weights.
			if (FInverseMuscleActivationBakeSchema::HasBoneMass(Collection))
			{
				OutRig.BoneMass = Collection.FindAttributeTyped<float>(FInverseMuscleActivationBakeSchema::BoneMassAttributeName, FTransformCollection::TransformGroup)->GetConstArray();
				OutRig.BoneRestCOM = Collection.FindAttributeTyped<FVector3f>(FInverseMuscleActivationBakeSchema::BoneRestCOMAttributeName, FTransformCollection::TransformGroup)->GetConstArray();
			}
			if (bHasPointSkinning)
			{
				OutRig.StreamlinePointBoneIndices = PointBoneIndices->GetConstArray();
				OutRig.StreamlinePointBoneWeights = PointBoneWeights->GetConstArray();
			}
			return true;
		}
	} // namespace InverseMuscleActivationCorePrivate

	bool FInverseMuscleActivationRig::BuildFromCollection(const FManagedArrayCollection& Collection, bool bInClampToOne, FInverseMuscleActivationRig& OutRig)
	{
		return InverseMuscleActivationCorePrivate::BuildRigFromCollection(Collection, bInClampToOne, OutRig);
	}

	void ComputeGravityTorqueFromVertices(
		const FInverseMuscleActivationRig& Rig,
		TConstArrayView<FVector3f> JointPivots,
		TConstArrayView<FVector3f> X,
		TConstArrayView<float> InvM,
		const FVector3f& Gravity,
		TArray<FVector3f>& OutJointTorque)
	{
		OutJointTorque.Init(FVector3f::ZeroVector, JointPivots.Num());
		const int32 NumJoints = FMath::Min(JointPivots.Num(), Rig.JointDistalVertices.Num());
		for (int32 JointIdx = 0; JointIdx < NumJoints; ++JointIdx)
		{
			FVector3f Torque = FVector3f::ZeroVector;
			for (const int32 VertexIdx : Rig.JointDistalVertices[JointIdx])
			{
				if (InvM.IsValidIndex(VertexIdx) && X.IsValidIndex(VertexIdx))
				{
					const float InvMass = InvM[VertexIdx];
					if (InvMass > UE_SMALL_NUMBER) // Skip kinematic particles (infinite mass): they are held by the rig, not by muscle.
					{
						const float Mass = 1.f / InvMass;
						const FVector3f R = X[VertexIdx] - JointPivots[JointIdx];
						Torque += FVector3f::CrossProduct(R, Mass * Gravity);
					}
				}
			}
			OutJointTorque[JointIdx] = Torque;
		}
	}

	void ComputeGravityTorqueFromBones(
		const FInverseMuscleActivationRig& Rig,
		TConstArrayView<FVector3f> JointPivots,
		TConstArrayView<FVector3f> BoneCOM,
		const FVector3f& Gravity,
		TArray<FVector3f>& OutJointTorque)
	{
		OutJointTorque.Init(FVector3f::ZeroVector, JointPivots.Num());
		if (!Rig.HasBoneMass())
		{
			return;
		}
		const int32 NumJoints = FMath::Min(JointPivots.Num(), Rig.JointDistalBones.Num());
		for (int32 JointIdx = 0; JointIdx < NumJoints; ++JointIdx)
		{
			FVector3f Torque = FVector3f::ZeroVector;
			for (const int32 BoneIdx : Rig.JointDistalBones[JointIdx])
			{
				const float Mass = Rig.BoneMass.IsValidIndex(BoneIdx) ? Rig.BoneMass[BoneIdx] : 0.f;
				if (Mass > 0.f && BoneCOM.IsValidIndex(BoneIdx))
				{
					const FVector3f R = BoneCOM[BoneIdx] - JointPivots[JointIdx];
					Torque += FVector3f::CrossProduct(R, Mass * Gravity);
				}
			}
			OutJointTorque[JointIdx] = Torque;
		}
	}

	void AddExternalPointForceTorque(
		const FInverseMuscleActivationRig& Rig,
		TConstArrayView<FVector3f> JointPivots,
		int32 BoneIndex,
		const FVector3f& Force,
		const FVector3f& ApplicationPoint,
		TArrayView<FVector3f> InOutJointTorque)
	{
		const int32 NumJoints = FMath::Min3(JointPivots.Num(), InOutJointTorque.Num(), Rig.JointDistalBones.Num());
		for (int32 JointIdx = 0; JointIdx < NumJoints; ++JointIdx)
		{
			if (InverseMuscleActivationCorePrivate::IsDistalBone(Rig.JointDistalBones[JointIdx], BoneIndex))
			{
				InOutJointTorque[JointIdx] += FVector3f::CrossProduct(ApplicationPoint - JointPivots[JointIdx], Force);
			}
		}
	}

	void ComputePosedBoneCOM(
		const FInverseMuscleActivationRig& Rig,
		TConstArrayView<FMatrix44f> BoneRefToComponent,
		TArray<FVector3f>& OutBoneCOM)
	{
		OutBoneCOM = Rig.BoneRestCOM;
		for (int32 BoneIdx = 0; BoneIdx < OutBoneCOM.Num(); ++BoneIdx)
		{
			if (BoneRefToComponent.IsValidIndex(BoneIdx))
			{
				OutBoneCOM[BoneIdx] = FVector3f(BoneRefToComponent[BoneIdx].TransformPosition(Rig.BoneRestCOM[BoneIdx]));
			}
		}
	}

	void SkinStreamlinePoints(
		const FInverseMuscleActivationRig& Rig,
		TConstArrayView<FVector3f> RestPoints,
		TConstArrayView<FMatrix44f> BoneRefToComponent,
		TArray<FVector3f>& OutPoints)
	{
		OutPoints.SetNumUninitialized(RestPoints.Num());
		ParallelFor(TEXT("InverseMuscleActivation.SkinStreamlines"), RestPoints.Num(), InverseMuscleActivationCorePrivate::ParallelMinBatchSize,
			[&Rig, &RestPoints, &BoneRefToComponent, &OutPoints](int32 PointIdx)
		{
			const FVector3f& RestPoint = RestPoints[PointIdx];
			FVector3f SkinnedPoint = FVector3f::ZeroVector;
			float TotalWeight = 0.f;
			if (Rig.StreamlinePointBoneIndices.IsValidIndex(PointIdx) && Rig.StreamlinePointBoneWeights.IsValidIndex(PointIdx))
			{
				const TArray<int32>& BoneIndices = Rig.StreamlinePointBoneIndices[PointIdx];
				const TArray<float>& BoneWeights = Rig.StreamlinePointBoneWeights[PointIdx];
				const int32 NumInfluences = FMath::Min(BoneIndices.Num(), BoneWeights.Num());
				for (int32 InfluenceIdx = 0; InfluenceIdx < NumInfluences; ++InfluenceIdx)
				{
					const int32 BoneIdx = BoneIndices[InfluenceIdx];
					const float Weight = BoneWeights[InfluenceIdx];
					if (Weight > 0.f && BoneRefToComponent.IsValidIndex(BoneIdx))
					{
						SkinnedPoint += FVector3f(BoneRefToComponent[BoneIdx].TransformPosition(RestPoint)) * Weight;
						TotalWeight += Weight;
					}
				}
			}
			OutPoints[PointIdx] = (TotalWeight > UE_SMALL_NUMBER) ? SkinnedPoint / TotalWeight : RestPoint;
		});
	}

	bool SolveInverseMuscleActivation(
		const FInverseMuscleActivationRig& Rig,
		const FInverseMuscleActivationInput& Input,
		TArray<float>& OutMuscleActivations,
		FInverseMuscleActivationWarmStart* InOutWarmStart,
		const FInverseMuscleActivationSolveOptions& Options,
		FInverseMuscleActivationDiagnostics* OutDiagnostics)
	{
		OutMuscleActivations.Init(0.f, Rig.NumMuscles);
		if (!Rig.IsValid()
			|| Input.StreamlinePoints.Num() < Rig.NumFiberPoints
			|| Input.JointPivots.Num() < Rig.NumJoints
			|| Input.JointExternalTorque.Num() < Rig.NumJoints)
		{
			return false;
		}

		using namespace InverseMuscleActivationCorePrivate;
		TArray<float> ScaledFiberSigmaMax;
		TConstArrayView<float> FiberSigmaMax = Rig.FiberSigmaMax;
		if (Options.PeakTensionScale != 1.f)
		{
			ScaledFiberSigmaMax.SetNumUninitialized(Rig.NumFibers);
			for (int32 FiberIdx = 0; FiberIdx < Rig.NumFibers; ++FiberIdx)
			{
				ScaledFiberSigmaMax[FiberIdx] = FMath::Max(Rig.FiberSigmaMax[FiberIdx] * Options.PeakTensionScale, UE_SMALL_NUMBER);
			}
			FiberSigmaMax = ScaledFiberSigmaMax;
		}

		// Hinge joints only balance the torque about their axis; the joint structure carries the other components.
		auto ForEachHingeJoint = [&Options, &Rig](auto&& Function)
		{
			for (int32 JointIdx = 0; JointIdx < Rig.NumJoints && JointIdx < Options.JointHingeAxis.Num(); ++JointIdx)
			{
				const FVector3f Axis = Options.JointHingeAxis[JointIdx].GetSafeNormal();
				if (!Axis.IsNearlyZero())
				{
					auto Project = [&Axis](double* const Value, int32 Stride)
					{
						const double Along = Axis.X * Value[0] + Axis.Y * Value[Stride] + Axis.Z * Value[2 * Stride];
						Value[0] = Along * Axis.X;
						Value[Stride] = Along * Axis.Y;
						Value[2 * Stride] = Along * Axis.Z;
					};
					Function(3 * JointIdx, Project);
				}
			}
		};

		TArray<double> W, RHS, Activation;
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(InverseMuscleActivation_Assemble);
			AssembleSystem(Rig, FiberSigmaMax, double(Options.PassiveScale), Options.MuscleEnabled, Input.StreamlinePoints, Input.JointPivots, Input.JointExternalTorque, W, RHS, OutDiagnostics);

			const int32 NumFibers = Rig.NumFibers;
			ForEachHingeJoint([&](int32 Row, auto& Project)
			{
				for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
				{
					Project(&W[Row * NumFibers + FiberIdx], NumFibers);
				}
				Project(&RHS[Row], 1);
				if (OutDiagnostics)
				{
					Project(&OutDiagnostics->PassiveTorque[Row], 1);
				}
			});
		}
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(InverseMuscleActivation_SolveActivations);
			FInverseMuscleActivationWarmStart ColdStart;
			FInverseMuscleActivationWarmStart& Start = (InOutWarmStart && bWarmStart) ? *InOutWarmStart : ColdStart;
			const double Ridge = ComputeRidge(Rig, FiberSigmaMax, W);
			if (SolveMethod == int32(ESolveMethod::DualNewton))
			{
				SolveDualNewton(Rig, FiberSigmaMax, W, RHS, Ridge, Start.JointLambda, Activation);
			}
			else
			{
				SolveNNLS(Rig, FiberSigmaMax, W, RHS, Ridge, Start.FiberPinState, Activation);
			}
		}

		if (OutDiagnostics)
		{
			const int32 NumFibers = Rig.NumFibers;
			const int32 NumRows = 3 * Rig.NumJoints;
			OutDiagnostics->ExternalTorque.SetNumUninitialized(NumRows);
			OutDiagnostics->ActiveTorque.SetNumUninitialized(NumRows);
			OutDiagnostics->MaxPositiveActiveTorque.SetNumUninitialized(NumRows);
			OutDiagnostics->MaxNegativeActiveTorque.SetNumUninitialized(NumRows);
			OutDiagnostics->Residual.SetNumUninitialized(NumRows);
			OutDiagnostics->MuscleTorqueAtOne.Init(0.0, Rig.NumMuscles * NumRows);
			for (int32 Row = 0; Row < NumRows; ++Row)
			{
				const double* const WRow = &W[Row * NumFibers];
				for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
				{
					const int32 MuscleIdx = Rig.FiberMuscleIndex[FiberIdx];
					if (MuscleIdx >= 0 && MuscleIdx < Rig.NumMuscles)
					{
						OutDiagnostics->MuscleTorqueAtOne[MuscleIdx * NumRows + Row] += WRow[FiberIdx];
					}
				}
				double Active = 0.0;
				double MaxPositive = 0.0;
				double MaxNegative = 0.0;
				for (int32 FiberIdx = 0; FiberIdx < NumFibers; ++FiberIdx)
				{
					Active += WRow[FiberIdx] * Activation[FiberIdx];
					(WRow[FiberIdx] > 0.0 ? MaxPositive : MaxNegative) += WRow[FiberIdx];
				}
				OutDiagnostics->ExternalTorque[Row] = double(Input.JointExternalTorque[Row / 3][Row % 3]);
				OutDiagnostics->ActiveTorque[Row] = Active;
				OutDiagnostics->MaxPositiveActiveTorque[Row] = MaxPositive;
				OutDiagnostics->MaxNegativeActiveTorque[Row] = MaxNegative;
				OutDiagnostics->Residual[Row] = Active + RHS[Row];
			}
			ForEachHingeJoint([OutDiagnostics](int32 Row, auto& Project)
			{
				Project(&OutDiagnostics->ExternalTorque[Row], 1);
			});
			OutDiagnostics->FiberActivation = Activation;
		}

		// Weighted mean of the fiber activations per muscle (each fiber counts for the streamlines it stands for).
		TArray<double> MuscleActivationSum;
		MuscleActivationSum.Init(0.0, Rig.NumMuscles);
		for (int32 FiberIdx = 0; FiberIdx < Rig.NumFibers; ++FiberIdx)
		{
			const int32 MuscleIdx = Rig.FiberMuscleIndex[FiberIdx];
			if (MuscleActivationSum.IsValidIndex(MuscleIdx))
			{
				MuscleActivationSum[MuscleIdx] += double(Rig.FiberWeight[FiberIdx]) * Activation[FiberIdx];
			}
		}
		for (int32 MuscleIdx = 0; MuscleIdx < Rig.NumMuscles; ++MuscleIdx)
		{
			const double MuscleWeight = FMath::Max(double(Rig.MuscleFiberWeight[MuscleIdx]), UE_SMALL_NUMBER);
			OutMuscleActivations[MuscleIdx] = float(MuscleActivationSum[MuscleIdx] / MuscleWeight);
		}
		return true;
	}
} // namespace Chaos
