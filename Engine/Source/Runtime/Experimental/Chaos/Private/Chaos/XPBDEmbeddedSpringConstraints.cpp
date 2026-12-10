// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Chaos/XPBDEmbeddedSpringConstraints.h"
#include "Chaos/Framework/Parallel.h"
#include "ChaosStats.h"
#include "ChaosLog.h"
#include "HAL/IConsoleManager.h"

#include "XPBDInternal.h"

#if CHAOS_DEBUG_DRAW
#include "Chaos/ChaosDebugDrawInterface.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"
#endif

#if INTEL_ISPC
#include "XPBDEmbeddedSpringConstraints.ispc.generated.h"
#endif

#if INTEL_ISPC && !UE_BUILD_SHIPPING
static_assert(sizeof(ispc::FVector4f) == sizeof(Chaos::Softs::FPAndInvM), "sizeof(ispc::FVector4f) != sizeof(Chaos::Softs::FPAndInvM)");
static_assert(sizeof(ispc::FVector3f) == sizeof(Chaos::Softs::FSolverVec3), "sizeof(ispc::FVector3f) == sizeof(Chaos::Softs::FSolverVec3)");
static_assert(sizeof(ispc::FIntVector2) == sizeof(Chaos::TVec2<int32>), "sizeof(ispc::FIntVector2) != sizeof(Chaos::TVec2<int32>)");
static_assert(sizeof(ispc::FIntVector4) == sizeof(Chaos::TVec4<int32>), "sizeof(ispc::FIntVector4) != sizeof(Chaos::TVec4<int32>)");
static_assert(sizeof(ispc::FIntVector6) == sizeof(Chaos::TVector<int32,6>), "sizeof(ispc::FIntVector4) != sizeof(Chaos::TVec6<int32>)");
static_assert(sizeof(ispc::FVector2f) == sizeof(Chaos::TVec2<Chaos::Softs::FSolverReal>), "sizeof(ispc::FVector2f) != sizeof(Chaos::TVec2<Chaos::Softs::FSolverReal>)");
static_assert(sizeof(ispc::FVector4f) == sizeof(Chaos::TVec4<Chaos::Softs::FSolverReal>), "sizeof(ispc::FVector4f) != sizeof(Chaos::TVec4<Chaos::Softs::FSolverReal>)");
static_assert(sizeof(ispc::FVector6f) == sizeof(Chaos::TVector<Chaos::Softs::FSolverReal,6>), "sizeof(ispc::FVector6f) != sizeof(Chaos::TVec6<Chaos::Softs::FSolverReal>)");
#endif

namespace Chaos::Softs
{
	// @todo(chaos): the parallel threshold (or decision to run parallel) should probably be owned by the solver and passed to the constraint container
	extern int32 Chaos_XPBDSpring_ParallelConstraintCount;

#if INTEL_ISPC
	template<int32 Source, int32 Target>
	void TXPBDEmbeddedSpringConstraints<Source, Target>::InitColor(const FSolverParticlesRange& Particles)
	{
		const int32 NumConstraints = Constraints.Num();
		// In dev builds we always color so we can tune the system without restarting. See Apply()
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
		if (NumConstraints > Chaos_XPBDSpring_ParallelConstraintCount)
#endif
		{
			const TArray<TArray<int32>> ConstraintsPerColor = FGraphColoring::ComputeGraphColoringParticlesOrRange(Constraints, Particles, 0, Particles.Size());

			// Reorder constraints based on color so each array in ConstraintsPerColor contains contiguous elements.
			TArray<TVector<int32, N>> ReorderedConstraints;
			TArray<TVector<FSolverReal, N>> ReorderedWeights;
			TArray<FSolverReal> ReorderedSpringLengths;
			ReorderedConstraints.SetNumUninitialized(NumConstraints);
			ReorderedWeights.SetNumUninitialized(NumConstraints);
			ReorderedSpringLengths.SetNumUninitialized(NumConstraints);
			ConstraintsPerColorStartIndex.Reset(ConstraintsPerColor.Num() + 1);
			int32 ReorderedIndex = 0;
			for (const TArray<int32>& ConstraintsBatch : ConstraintsPerColor)
			{
				ConstraintsPerColorStartIndex.Add(ReorderedIndex);
				for (const int32 OrigIndex : ConstraintsBatch)
				{
					ReorderedConstraints[ReorderedIndex] = Constraints[OrigIndex];
					ReorderedWeights[ReorderedIndex] = Weights[OrigIndex];
					ReorderedSpringLengths[ReorderedIndex] = SpringLengths[OrigIndex];

					++ReorderedIndex;
				}
			}
			ConstraintsPerColorStartIndex.Add(ReorderedIndex);

			Constraints = MoveTemp(ReorderedConstraints);
			Weights = MoveTemp(ReorderedWeights);
			SpringLengths = MoveTemp(ReorderedSpringLengths);
		}
	}


	template<int32 Source, int32 Target>
	void TXPBDEmbeddedSpringConstraints<Source, Target>::ApplyISPC(FSolverParticlesRange& Particles, const FSolverReal Dt) const
	{
		if (ConstraintsPerColorStartIndex.Num() > 1 && Constraints.Num() > Chaos_XPBDSpring_ParallelConstraintCount)
		{
			const int32 ConstraintColorNum = ConstraintsPerColorStartIndex.Num() - 1;
			const bool bDampingHasWeightMap = DampingRatio.HasWeightMap();
			const FSolverReal DampingNoMap = (FSolverReal)DampingRatio;

			const bool bExtensionStiffnessHasWeightMap = ExtensionStiffness.HasWeightMap();
			const bool bCompressionStiffnessHasWeightMap = CompressionStiffness.HasWeightMap();

			if constexpr (Source == 1 && Target == 1)
			{
				if (DampingNoMap > 0 || bDampingHasWeightMap)
				{
					for (int32 ConstraintColorIndex = 0; ConstraintColorIndex < ConstraintColorNum; ++ConstraintColorIndex)
					{
						const int32 ColorStart = ConstraintsPerColorStartIndex[ConstraintColorIndex];
						const int32 ColorSize = ConstraintsPerColorStartIndex[ConstraintColorIndex + 1] - ColorStart;
						ispc::ApplyXPBDEmbeddedSpringDampingConstraints(
							(ispc::FVector4f*)Particles.GetPAndInvM().GetData(),
							(const ispc::FVector3f*)Particles.XArray().GetData(),
							(ispc::FIntVector2*)&Constraints.GetData()[ColorStart],
							&SpringLengths.GetData()[ColorStart],
							&LambdasDamping.GetData()[ColorStart],
							Dt,
							bExtensionStiffnessHasWeightMap,
							reinterpret_cast<const ispc::FVector2f&>(ExtensionStiffness.GetOffsetRange()),
							bExtensionStiffnessHasWeightMap ? &ExtensionStiffness.GetMapValues().GetData()[ColorStart] : nullptr,
							bCompressionStiffnessHasWeightMap,
							reinterpret_cast<const ispc::FVector2f&>(CompressionStiffness.GetOffsetRange()),
							bCompressionStiffnessHasWeightMap ? &CompressionStiffness.GetMapValues().GetData()[ColorStart] : nullptr,
							bDampingHasWeightMap,
							reinterpret_cast<const ispc::FVector2f&>(DampingRatio.GetOffsetRange()),
							bDampingHasWeightMap ? &DampingRatio.GetMapValues().GetData()[ColorStart] : nullptr,
							ColorSize
						);
					}
				}

				for (int32 ConstraintColorIndex = 0; ConstraintColorIndex < ConstraintColorNum; ++ConstraintColorIndex)
				{
					const int32 ColorStart = ConstraintsPerColorStartIndex[ConstraintColorIndex];
					const int32 ColorSize = ConstraintsPerColorStartIndex[ConstraintColorIndex + 1] - ColorStart;
					ispc::ApplyXPBDEmbeddedSpringConstraints(
						(ispc::FVector4f*)Particles.GetPAndInvM().GetData(),
						(ispc::FIntVector2*)&Constraints.GetData()[ColorStart],
						&SpringLengths.GetData()[ColorStart],
						&Lambdas.GetData()[ColorStart],
						Dt,
						bExtensionStiffnessHasWeightMap,
						reinterpret_cast<const ispc::FVector2f&>(ExtensionStiffness.GetOffsetRange()),
						bExtensionStiffnessHasWeightMap ? &ExtensionStiffness.GetMapValues().GetData()[ColorStart] : nullptr,
						bCompressionStiffnessHasWeightMap,
						reinterpret_cast<const ispc::FVector2f&>(CompressionStiffness.GetOffsetRange()),
						bCompressionStiffnessHasWeightMap ? &CompressionStiffness.GetMapValues().GetData()[ColorStart] : nullptr,
						ColorSize
					);
				}
			}
			else if constexpr (Source == 1 && Target == 3)
			{
				if (DampingNoMap > 0 || bDampingHasWeightMap)
				{
					for (int32 ConstraintColorIndex = 0; ConstraintColorIndex < ConstraintColorNum; ++ConstraintColorIndex)
					{
						const int32 ColorStart = ConstraintsPerColorStartIndex[ConstraintColorIndex];
						const int32 ColorSize = ConstraintsPerColorStartIndex[ConstraintColorIndex + 1] - ColorStart;
						ispc::ApplyXPBDEmbeddedVertexFaceSpringDampingConstraints(
							(ispc::FVector4f*)Particles.GetPAndInvM().GetData(),
							(const ispc::FVector3f*)Particles.XArray().GetData(),
							(ispc::FIntVector4*)&Constraints.GetData()[ColorStart],
							(ispc::FVector4f*)&Weights.GetData()[ColorStart],
							&SpringLengths.GetData()[ColorStart],
							&LambdasDamping.GetData()[ColorStart],
							Dt,
							bExtensionStiffnessHasWeightMap,
							reinterpret_cast<const ispc::FVector2f&>(ExtensionStiffness.GetOffsetRange()),
							bExtensionStiffnessHasWeightMap ? &ExtensionStiffness.GetMapValues().GetData()[ColorStart] : nullptr,
							bCompressionStiffnessHasWeightMap,
							reinterpret_cast<const ispc::FVector2f&>(CompressionStiffness.GetOffsetRange()),
							bCompressionStiffnessHasWeightMap ? &CompressionStiffness.GetMapValues().GetData()[ColorStart] : nullptr,
							bDampingHasWeightMap,
							reinterpret_cast<const ispc::FVector2f&>(DampingRatio.GetOffsetRange()),
							bDampingHasWeightMap ? &DampingRatio.GetMapValues().GetData()[ColorStart] : nullptr,
							ColorSize
						);
					}
				}

				for (int32 ConstraintColorIndex = 0; ConstraintColorIndex < ConstraintColorNum; ++ConstraintColorIndex)
				{
					const int32 ColorStart = ConstraintsPerColorStartIndex[ConstraintColorIndex];
					const int32 ColorSize = ConstraintsPerColorStartIndex[ConstraintColorIndex + 1] - ColorStart;
					ispc::ApplyXPBDEmbeddedVertexFaceSpringConstraints(
						(ispc::FVector4f*)Particles.GetPAndInvM().GetData(),
						(ispc::FIntVector4*)&Constraints.GetData()[ColorStart],
						(ispc::FVector4f*)&Weights.GetData()[ColorStart],
						&SpringLengths.GetData()[ColorStart],
						&Lambdas.GetData()[ColorStart],
						Dt,
						bExtensionStiffnessHasWeightMap,
						reinterpret_cast<const ispc::FVector2f&>(ExtensionStiffness.GetOffsetRange()),
						bExtensionStiffnessHasWeightMap ? &ExtensionStiffness.GetMapValues().GetData()[ColorStart] : nullptr,
						bCompressionStiffnessHasWeightMap,
						reinterpret_cast<const ispc::FVector2f&>(CompressionStiffness.GetOffsetRange()),
						bCompressionStiffnessHasWeightMap ? &CompressionStiffness.GetMapValues().GetData()[ColorStart] : nullptr,
						ColorSize
					);
				}
			}
			else if constexpr (Source == 3 && Target == 3)
			{
				if (DampingNoMap > 0 || bDampingHasWeightMap)
				{
					for (int32 ConstraintColorIndex = 0; ConstraintColorIndex < ConstraintColorNum; ++ConstraintColorIndex)
					{
						const int32 ColorStart = ConstraintsPerColorStartIndex[ConstraintColorIndex];
						const int32 ColorSize = ConstraintsPerColorStartIndex[ConstraintColorIndex + 1] - ColorStart;
						ispc::ApplyXPBDEmbeddedFaceSpringDampingConstraints(
							(ispc::FVector4f*)Particles.GetPAndInvM().GetData(),
							(const ispc::FVector3f*)Particles.XArray().GetData(),
							(ispc::FIntVector6*)&Constraints.GetData()[ColorStart],
							(ispc::FVector6f*)&Weights.GetData()[ColorStart],
							&SpringLengths.GetData()[ColorStart],
							&LambdasDamping.GetData()[ColorStart],
							Dt,
							bExtensionStiffnessHasWeightMap,
							reinterpret_cast<const ispc::FVector2f&>(ExtensionStiffness.GetOffsetRange()),
							bExtensionStiffnessHasWeightMap ? &ExtensionStiffness.GetMapValues().GetData()[ColorStart] : nullptr,
							bCompressionStiffnessHasWeightMap,
							reinterpret_cast<const ispc::FVector2f&>(CompressionStiffness.GetOffsetRange()),
							bCompressionStiffnessHasWeightMap ? &CompressionStiffness.GetMapValues().GetData()[ColorStart] : nullptr,
							bDampingHasWeightMap,
							reinterpret_cast<const ispc::FVector2f&>(DampingRatio.GetOffsetRange()),
							bDampingHasWeightMap ? &DampingRatio.GetMapValues().GetData()[ColorStart] : nullptr,
							ColorSize
						);
					}
				}

				for (int32 ConstraintColorIndex = 0; ConstraintColorIndex < ConstraintColorNum; ++ConstraintColorIndex)
				{
					const int32 ColorStart = ConstraintsPerColorStartIndex[ConstraintColorIndex];
					const int32 ColorSize = ConstraintsPerColorStartIndex[ConstraintColorIndex + 1] - ColorStart;
					ispc::ApplyXPBDEmbeddedFaceSpringConstraints(
						(ispc::FVector4f*)Particles.GetPAndInvM().GetData(),
						(ispc::FIntVector6*)&Constraints.GetData()[ColorStart],
						(ispc::FVector6f*)&Weights.GetData()[ColorStart],
						&SpringLengths.GetData()[ColorStart],
						&Lambdas.GetData()[ColorStart],
						Dt,
						bExtensionStiffnessHasWeightMap,
						reinterpret_cast<const ispc::FVector2f&>(ExtensionStiffness.GetOffsetRange()),
						bExtensionStiffnessHasWeightMap ? &ExtensionStiffness.GetMapValues().GetData()[ColorStart] : nullptr,
						bCompressionStiffnessHasWeightMap,
						reinterpret_cast<const ispc::FVector2f&>(CompressionStiffness.GetOffsetRange()),
						bCompressionStiffnessHasWeightMap ? &CompressionStiffness.GetMapValues().GetData()[ColorStart] : nullptr,
						ColorSize
					);
				}
			}
			else
			{
				checkNoEntry();
				ApplyInternal(Particles, Dt);
			}
		}
		else
		{
			ApplyInternal(Particles, Dt);
		}
	}
#endif

	template<int32 Source, int32 Target>
	void TXPBDEmbeddedSpringConstraints<Source, Target>::Init()
	{
		Lambdas.Reset();
		Lambdas.SetNumZeroed(Constraints.Num());
		LambdasDamping.Reset();
		LambdasDamping.SetNumZeroed(Constraints.Num());
	}

	template<int32 Source, int32 Target>
	TXPBDEmbeddedSpringConstraints<Source, Target>::TXPBDEmbeddedSpringConstraints(
		const FSolverParticlesRange& Particles,
		const TConstArrayView<TArray<int32>>& InSourceIndices,
		const TConstArrayView<TArray<FRealSingle>>& InSourceWeights,
		const TConstArrayView<TArray<int32>>& InTargetIndices,
		const TConstArrayView<TArray<FRealSingle>>& InTargetWeights,
		const TConstArrayView<FRealSingle>& InSpringLengths,
		const TConstArrayView<FRealSingle>& InExtensionStiffnessVertexMap,
		const TConstArrayView<FRealSingle>& InCompressionStiffnessVertexMap,
		const TConstArrayView<FRealSingle>& InDampingVertexMap,
		const FSolverVec2& InExtensionStiffness,
		const FSolverVec2& InCompressionStiffness,
		const FSolverVec2& InDampingRatio)
		: ExtensionStiffness(InExtensionStiffness.ClampAxes(MinStiffness, MaxStiffness))
		, CompressionStiffness(InCompressionStiffness.ClampAxes(MinStiffness, MaxStiffness))
		, DampingRatio(InDampingRatio.ClampAxes(MinDampingRatio, MaxDampingRatio))
	{
		InitConstraints(Particles, Particles, InSourceIndices, InSourceWeights, InTargetIndices, InTargetWeights, InSpringLengths);

#if INTEL_ISPC
		if constexpr (bCanUseISPC)
		{
			InitColor(Particles);
		}
#endif

		// Per-spring multipliers are computed once the constraints are in their final trimmed and colored order.
		if (!InExtensionStiffnessVertexMap.IsEmpty())
		{
			ExtensionStiffness = FPBDFlatWeightMap(InExtensionStiffness.ClampAxes(MinStiffness, MaxStiffness), ComputePerSpringMultipliers(InExtensionStiffnessVertexMap, Particles));
		}
		if (!InCompressionStiffnessVertexMap.IsEmpty())
		{
			CompressionStiffness = FPBDFlatWeightMap(InCompressionStiffness.ClampAxes(MinStiffness, MaxStiffness), ComputePerSpringMultipliers(InCompressionStiffnessVertexMap, Particles));
		}
		if (!InDampingVertexMap.IsEmpty())
		{
			DampingRatio = FPBDFlatWeightMap(InDampingRatio.ClampAxes(MinDampingRatio, MaxDampingRatio), ComputePerSpringMultipliers(InDampingVertexMap, Particles));
		}
	}

	template<int32 Source, int32 Target>
	TXPBDEmbeddedSpringConstraints<Source, Target>::TXPBDEmbeddedSpringConstraints(
		const FSolverParticlesRange& SourceParticles,
		const FSolverParticlesRange& TargetParticles,
		const TConstArrayView<TArray<int32>>& InSourceIndices,
		const TConstArrayView<TArray<FRealSingle>>& InSourceWeights,
		const TConstArrayView<TArray<int32>>& InTargetIndices,
		const TConstArrayView<TArray<FRealSingle>>& InTargetWeights,
		const TConstArrayView<FRealSingle>& InSpringLengths,
		const TConstArrayView<FRealSingle>& InExtensionStiffnessMultipliers,
		const TConstArrayView<FRealSingle>& InCompressionStiffnessMultipliers,
		const TConstArrayView<FRealSingle>& InDampingMultipliers,
		const FSolverVec2& InExtensionStiffness,
		const FSolverVec2& InCompressionStiffness,
		const FSolverVec2& InDampingRatio)
		: ExtensionStiffness(InExtensionStiffness.ClampAxes(MinStiffness, MaxStiffness))
		, CompressionStiffness(InCompressionStiffness.ClampAxes(MinStiffness, MaxStiffness))
		, DampingRatio(InDampingRatio.ClampAxes(MinDampingRatio, MaxDampingRatio))
	{
		// No coloring, the two range Apply is serial, so the multipliers only follow the kinematic trimming
		const TArray<int32> KeptConstraints = InitConstraints(SourceParticles, TargetParticles, InSourceIndices, InSourceWeights, InTargetIndices, InTargetWeights, InSpringLengths);

		auto GatherMultipliers = [&KeptConstraints, NumConstraints = InSourceIndices.Num()](const TConstArrayView<FRealSingle>& InMultipliers)
			{
				TArray<FRealSingle> Multipliers;
				if (InMultipliers.Num() == NumConstraints)
				{
					Multipliers.Reserve(KeptConstraints.Num());
					for (const int32 ConstraintIdx : KeptConstraints)
					{
						Multipliers.Add(FMath::Clamp(InMultipliers[ConstraintIdx], 0.f, 1.f));
					}
				}
				return Multipliers;
			};
		if (!InExtensionStiffnessMultipliers.IsEmpty())
		{
			ExtensionStiffness = FPBDFlatWeightMap(InExtensionStiffness.ClampAxes(MinStiffness, MaxStiffness), GatherMultipliers(InExtensionStiffnessMultipliers));
		}
		if (!InCompressionStiffnessMultipliers.IsEmpty())
		{
			CompressionStiffness = FPBDFlatWeightMap(InCompressionStiffness.ClampAxes(MinStiffness, MaxStiffness), GatherMultipliers(InCompressionStiffnessMultipliers));
		}
		if (!InDampingMultipliers.IsEmpty())
		{
			DampingRatio = FPBDFlatWeightMap(InDampingRatio.ClampAxes(MinDampingRatio, MaxDampingRatio), GatherMultipliers(InDampingMultipliers));
		}
	}

	template<int32 Source, int32 Target>
	TArray<int32> TXPBDEmbeddedSpringConstraints<Source, Target>::InitConstraints(
		const FSolverParticlesRange& SourceParticles,
		const FSolverParticlesRange& TargetParticles,
		const TConstArrayView<TArray<int32>>& InSourceIndices,
		const TConstArrayView<TArray<FRealSingle>>& InSourceWeights,
		const TConstArrayView<TArray<int32>>& InTargetIndices,
		const TConstArrayView<TArray<FRealSingle>>& InTargetWeights,
		const TConstArrayView<FRealSingle>& InSpringLengths)
	{
		// Validate data
		const int32 NumConstraints = InSourceIndices.Num();
		check(InSourceWeights.Num() == NumConstraints);
		check(InTargetIndices.Num() == NumConstraints);
		check(InTargetWeights.Num() == NumConstraints);
		check(InSpringLengths.Num() == NumConstraints);

		Constraints.Reserve(NumConstraints);
		Weights.Reserve(NumConstraints);
		SpringLengths.Reserve(NumConstraints);
		TArray<int32> KeptConstraints;
		KeptConstraints.Reserve(NumConstraints);

		auto IsKinematic = [](const FSolverParticlesRange& Particles, const TArray<int32>& Indices, const TArray<FRealSingle>& InWeights, int32 ExpectedNum)
			{
				for (int32 Idx = 0; Idx < ExpectedNum; ++Idx)
				{
					if (InWeights[Idx] != 0.f && Particles.InvM(Indices[Idx]) != 0.f)
					{
						return false;
					}
				}
				return true;
			};

		for (int32 ConstraintIdx = 0; ConstraintIdx < NumConstraints; ++ConstraintIdx)
		{
			if (IsKinematic(SourceParticles, InSourceIndices[ConstraintIdx], InSourceWeights[ConstraintIdx], Source)
				&& IsKinematic(TargetParticles, InTargetIndices[ConstraintIdx], InTargetWeights[ConstraintIdx], Target))
			{
				// Strip this constraint
				continue;
			}

			TVector<int32, N> Constraint;
			TVector<FSolverReal, N> Weight;
			for (int32 Idx = 0; Idx < Source; ++Idx)
			{
				Constraint[Idx] = InSourceIndices[ConstraintIdx][Idx];
				Weight[Idx] = InSourceWeights[ConstraintIdx][Idx];
			}

			for (int32 Idx = 0; Idx < Target; ++Idx)
			{
				Weight[Source + Idx] = -InTargetWeights[ConstraintIdx][Idx];
				Constraint[Source + Idx] = InTargetIndices[ConstraintIdx][Idx];
			}

			Constraints.Emplace(Constraint);
			Weights.Emplace(Weight);
			SpringLengths.Emplace(InSpringLengths[ConstraintIdx]);
			KeptConstraints.Add(ConstraintIdx);
		}
		return KeptConstraints;
	}

	template<int32 Source, int32 Target>
	TArray<FRealSingle> TXPBDEmbeddedSpringConstraints<Source, Target>::ComputePerSpringMultipliers(const TConstArrayView<FRealSingle>& VertexWeightMap, const FSolverParticlesRange& Particles) const
	{
		TArray<FRealSingle> Multipliers;
		if (VertexWeightMap.Num() != Particles.GetRangeSize())
		{
			return Multipliers;
		}
		Multipliers.SetNumUninitialized(Constraints.Num());
		for (int32 ConstraintIndex = 0; ConstraintIndex < Constraints.Num(); ++ConstraintIndex)
		{
			// Source and target barycentric weights each sum to one in absolute value, making this the average of the two endpoint map values.
			FSolverReal EndPointSum = (FSolverReal)0.;
			for (int32 NIndex = 0; NIndex < N; ++NIndex)
			{
				EndPointSum += FMath::Abs(Weights[ConstraintIndex][NIndex]) * (FSolverReal)VertexWeightMap[Constraints[ConstraintIndex][NIndex]];
			}
			Multipliers[ConstraintIndex] = FMath::Clamp((FRealSingle)(EndPointSum * (FSolverReal)0.5), 0.f, 1.f);
		}
		return Multipliers;
	}

	template<int32 Source, int32 Target>
	void TXPBDEmbeddedSpringConstraints<Source, Target>::Apply(FSolverParticlesRange& Particles, const FSolverReal Dt) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(TXPBDEmbeddedSpringConstraints_Apply);
#if INTEL_ISPC
		if (bChaos_XPBDSpring_ISPC_Enabled && bCanUseISPC)
		{
			ApplyISPC(Particles, Dt);
		}
		else
#endif
		{
			ApplyInternal(Particles, Dt);
		}
	}

	template<int32 Source, int32 Target>
	void TXPBDEmbeddedSpringConstraints<Source, Target>::ApplyInternal(FSolverParticlesRange& Particles, const FSolverReal Dt) const
	{
		const bool bDampingHasWeightMap = DampingRatio.HasWeightMap();
		const FSolverReal DampingNoMap = (FSolverReal)DampingRatio;
		if (DampingNoMap > 0 || bDampingHasWeightMap)
		{
			// Damping
			for (int32 ConstraintIndex = 0; ConstraintIndex < Constraints.Num(); ++ConstraintIndex)
			{
				const FSolverVec3 Delta = Spring::GetXPBDEmbeddedSpringDampingDelta(Particles, Dt, Constraints[ConstraintIndex], Weights[ConstraintIndex], SpringLengths[ConstraintIndex], LambdasDamping[ConstraintIndex], ExtensionStiffness.GetValue(ConstraintIndex), CompressionStiffness.GetValue(ConstraintIndex), DampingRatio.GetValue(ConstraintIndex));

				for (int32 NIndex = 0; NIndex < N; ++NIndex)
				{
					const int32 NodeIndex = Constraints[ConstraintIndex][NIndex];
					Particles.P(NodeIndex) += Particles.InvM(NodeIndex) * Weights[ConstraintIndex][NIndex] * Delta;
				}
			}
		}

		// Stretch
		for (int32 ConstraintIndex = 0; ConstraintIndex < Constraints.Num(); ++ConstraintIndex)
		{
			const FSolverVec3 Delta = Spring::GetXPBDEmbeddedSpringDelta(Particles, Dt, Constraints[ConstraintIndex], Weights[ConstraintIndex], SpringLengths[ConstraintIndex], Lambdas[ConstraintIndex], ExtensionStiffness.GetValue(ConstraintIndex), CompressionStiffness.GetValue(ConstraintIndex));

			for (int32 NIndex = 0; NIndex < N; ++NIndex)
			{
				const int32 NodeIndex = Constraints[ConstraintIndex][NIndex];
				Particles.P(NodeIndex) += Particles.InvM(NodeIndex) * Weights[ConstraintIndex][NIndex] * Delta;
			}
		}
	}

	template<int32 Source, int32 Target>
	void TXPBDEmbeddedSpringConstraints<Source, Target>::Apply(FSolverParticlesRange& SourceParticles, FSolverParticlesRange& TargetParticles, const FSolverReal Dt) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(TXPBDEmbeddedSpringConstraints_ApplyTwoRanges);

		// TODO: ISPC path taking the two PAndInvM buffers, the single range kernel indexes one buffer for all end points
		// The first Source end points live in SourceParticles, the last Target ones in TargetParticles, the accessors read each end point in place
		auto ParticlesOf = [&SourceParticles, &TargetParticles](int32 NIndex) -> FSolverParticlesRange&
			{
				return NIndex < Source ? SourceParticles : TargetParticles;
			};
		const TVector<int32, N>* Constraint = nullptr;  // The spring being applied, set by the loops below
		auto GetP = [&ParticlesOf, &Constraint](int32 NIndex) { return ParticlesOf(NIndex).P((*Constraint)[NIndex]); };
		auto GetX = [&ParticlesOf, &Constraint](int32 NIndex) { return ParticlesOf(NIndex).X((*Constraint)[NIndex]); };
		auto GetInvM = [&ParticlesOf, &Constraint](int32 NIndex) { return ParticlesOf(NIndex).InvM((*Constraint)[NIndex]); };
		auto Scatter = [this, &ParticlesOf, &Constraint](int32 ConstraintIndex, const FSolverVec3& Delta)
			{
				for (int32 NIndex = 0; NIndex < N; ++NIndex)
				{
					FSolverParticlesRange& Particles = ParticlesOf(NIndex);
					const int32 NodeIndex = (*Constraint)[NIndex];
					Particles.P(NodeIndex) += Particles.InvM(NodeIndex) * Weights[ConstraintIndex][NIndex] * Delta;
				}
			};

		const bool bDampingHasWeightMap = DampingRatio.HasWeightMap();
		const FSolverReal DampingNoMap = (FSolverReal)DampingRatio;
		if (DampingNoMap > 0 || bDampingHasWeightMap)
		{
			// Damping
			for (int32 ConstraintIndex = 0; ConstraintIndex < Constraints.Num(); ++ConstraintIndex)
			{
				Constraint = &Constraints[ConstraintIndex];
				const FSolverVec3 Delta = Spring::GetXPBDEmbeddedSpringDampingDelta<N>(GetP, GetX, GetInvM, Dt, Weights[ConstraintIndex], SpringLengths[ConstraintIndex], LambdasDamping[ConstraintIndex], ExtensionStiffness.GetValue(ConstraintIndex), CompressionStiffness.GetValue(ConstraintIndex), DampingRatio.GetValue(ConstraintIndex));
				Scatter(ConstraintIndex, Delta);
			}
		}

		// Stretch
		for (int32 ConstraintIndex = 0; ConstraintIndex < Constraints.Num(); ++ConstraintIndex)
		{
			Constraint = &Constraints[ConstraintIndex];
			const FSolverVec3 Delta = Spring::GetXPBDEmbeddedSpringDelta<N>(GetP, GetInvM, Dt, Weights[ConstraintIndex], SpringLengths[ConstraintIndex], Lambdas[ConstraintIndex], ExtensionStiffness.GetValue(ConstraintIndex), CompressionStiffness.GetValue(ConstraintIndex));
			Scatter(ConstraintIndex, Delta);
		}
	}

	template <int32 Source, int32 Target>
	void TXPBDEmbeddedSpringConstraints<Source, Target>::GetSpringEndPoints(int32 ConstraintIndex, TConstArrayView<FSolverVec3> SourcePositions, TConstArrayView<FSolverVec3> TargetPositions, FSolverVec3& OutSource, FSolverVec3& OutTarget) const
	{
		// The first Source end points interpolate with positive weights, the last Target ones with negated weights
		const TVector<int32, N>& Constraint = Constraints[ConstraintIndex];
		const TVector<FSolverReal, N>& Weight = Weights[ConstraintIndex];
		OutSource = OutTarget = FSolverVec3(0.f);
		for (int32 NIndex = 0; NIndex < Source; ++NIndex)
		{
			OutSource += Weight[NIndex] * SourcePositions[Constraint[NIndex]];
		}
		for (int32 NIndex = Source; NIndex < N; ++NIndex)
		{
			OutTarget -= Weight[NIndex] * TargetPositions[Constraint[NIndex]];
		}
	}

	template <int32 Source, int32 Target>
	bool TXPBDEmbeddedSpringConstraints<Source, Target>::IsSpringActive(int32 ConstraintIndex, const FSolverVec3& InSource, const FSolverVec3& InTarget) const
	{
		const FSolverReal Stiffness = FSolverVec3::DistSquared(InSource, InTarget) >= FMath::Square(SpringLengths[ConstraintIndex]) ? GetExtensionStiffness(ConstraintIndex) : GetCompressionStiffness(ConstraintIndex);
		return Stiffness > (FSolverReal)0.;
	}

#if CHAOS_DEBUG_DRAW
	template <int32 Source, int32 Target>
	void TXPBDEmbeddedSpringConstraints<Source, Target>::DebugDraw(const FSolverParticlesRange& Particles, const Chaos::FDebugDrawHandle& Handle, const FDeformableDebugDrawParams& Params) const
	{
		Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
		static const FLinearColor ActiveColor = FLinearColor(FColor::Turquoise);
		static const FLinearColor InactiveColor = FLinearColor(FColor::Silver);

		const TConstArrayView<FSolverVec3> Positions = Particles.XArray();
		for (int32 ConstraintIndex = 0; ConstraintIndex < Constraints.Num(); ++ConstraintIndex)
		{
			const TVector<int32, N>& Constraint = Constraints[ConstraintIndex];
			// Filter: pass if any vertex in the constraint matches
			if (DeformableDebugDrawFilter::HasFilter(Params.Filter))
			{
				bool bShouldDraw = false;
				for (int32 VertexIdx = 0; VertexIdx < N; ++VertexIdx)
				{
					if (DeformableDebugDrawFilter::ShouldDrawParticle(Params.Filter, Constraint[VertexIdx]))
					{
						bShouldDraw = true;
						break;
					}
				}
				if (!bShouldDraw)
				{
					continue;
				}
			}

			FSolverVec3 SourcePos, TargetPos;
			GetSpringEndPoints(ConstraintIndex, Positions, Positions, SourcePos, TargetPos);
			const bool bIsActive = IsSpringActive(ConstraintIndex, SourcePos, TargetPos);

			Draw.SetColor(bIsActive ? ActiveColor : InactiveColor);
			Draw.DrawLine(DeformableDebugDraw::GetWorldPosition(Params, FVector(SourcePos)), DeformableDebugDraw::GetWorldPosition(Params, FVector(TargetPos)));
			Draw.DrawPoint(DeformableDebugDraw::GetWorldPosition(Params, FVector(SourcePos)));
			Draw.DrawPoint(DeformableDebugDraw::GetWorldPosition(Params, FVector(TargetPos)));
		}
	}
#endif

	template<int32 Source, int32 Target>
	void TXPBDEmbeddedSpringConstraints<Source, Target>::AppendWeightedSpringRows(TArray<Spring::FWeightedSpringRow>& OutRows) const
	{
		OutRows.Reserve(OutRows.Num() + Constraints.Num());
		for (int32 ConstraintIndex = 0; ConstraintIndex < Constraints.Num(); ++ConstraintIndex)
		{
			Spring::FWeightedSpringRow& Row = OutRows.AddDefaulted_GetRef();
			for (int32 LocalIndex = 0; LocalIndex < Source; ++LocalIndex)
			{
				Row.Indices.Add(Constraints[ConstraintIndex][LocalIndex]);
				Row.Weights.Add(Weights[ConstraintIndex][LocalIndex]);
			}
			for (int32 LocalIndex = Source; LocalIndex < N; ++LocalIndex)
			{
				Row.SecondIndices.Add(Constraints[ConstraintIndex][LocalIndex]);
				Row.SecondWeights.Add(-Weights[ConstraintIndex][LocalIndex]); // Weights for Targets are -TargetWeight
			}
			Row.Stiffness = ExtensionStiffness.GetValue(ConstraintIndex);
			Row.RestLength = SpringLengths[ConstraintIndex];
		}
	}

	template class TXPBDEmbeddedSpringConstraints<1, 1>;
	template class TXPBDEmbeddedSpringConstraints<1, 3>;
	template class TXPBDEmbeddedSpringConstraints<3, 3>;

	namespace Private
	{
		static FEmbeddedSpringSetPropertyKeys MakeEmbeddedSpringSetPropertyKeys(
			const FString& ConstraintName, const FString& BaseConstraintName,
			const TCHAR* ExtensionStiffnessBaseKey, const TCHAR* CompressionStiffnessBaseKey, const TCHAR* DampingBaseKey)
		{
			const FString Suffix = FEmbeddedSpringBaseFacade::GetConstraintSetNameSuffix(ConstraintName, BaseConstraintName);
			return { FName(ExtensionStiffnessBaseKey + Suffix), FName(CompressionStiffnessBaseKey + Suffix), FName(DampingBaseKey + Suffix) };
		}

		static bool IsEmbeddedSpringSetPropertyMutable(const FCollectionPropertyConstFacade& PropertyCollection, const int32 KeyIndex)
		{
			return KeyIndex != INDEX_NONE && PropertyCollection.IsAnimatable(KeyIndex) && PropertyCollection.IsDirty(KeyIndex);
		}
	}

	const FString FXPBDVertexConstraints::ConstraintNameBase = TEXT("VertexSpringConstraint");
	const FString FXPBDVertexConstraints::ExtensionStiffnessPropertyName = TEXT("VertexSpringExtensionStiffness");
	const FString FXPBDVertexConstraints::CompressionStiffnessPropertyName = TEXT("VertexSpringCompressionStiffness");
	const FString FXPBDVertexConstraints::DampingPropertyName = TEXT("VertexSpringDamping");

	bool FXPBDVertexConstraints::IsEnabled(const FCollectionPropertyConstFacade& PropertyCollection, const FString& ConstraintName)
	{
		const FEmbeddedSpringSetPropertyKeys Keys = Private::MakeEmbeddedSpringSetPropertyKeys(ConstraintName, ConstraintNameBase,
			*ExtensionStiffnessPropertyName, *CompressionStiffnessPropertyName, *DampingPropertyName);
		return PropertyCollection.IsEnabled(Keys.ExtensionStiffnessName, false);
	}

	FXPBDVertexConstraints::FXPBDVertexConstraints(
		const FSolverParticlesRange& Particles,
		const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringConstraintFacade& SpringConstraintFacade)
		: FXPBDVertexConstraints(Particles, WeightMaps, PropertyCollection, SpringConstraintFacade,
			Private::MakeEmbeddedSpringSetPropertyKeys(SpringConstraintFacade.GetConstraintName(), ConstraintNameBase,
				*ExtensionStiffnessPropertyName, *CompressionStiffnessPropertyName, *DampingPropertyName))
	{
	}

	FXPBDVertexConstraints::FXPBDVertexConstraints(
		const FSolverParticlesRange& Particles,
		const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringConstraintFacade& SpringConstraintFacade,
		const FEmbeddedSpringSetPropertyKeys& PropertyKeys)
		: TXPBDEmbeddedSpringConstraints<1, 1>(
			Particles,
			SpringConstraintFacade.GetSourceIndexConst(),
			SpringConstraintFacade.GetSourceWeightsConst(),
			SpringConstraintFacade.GetTargetIndexConst(),
			SpringConstraintFacade.GetTargetWeightsConst(),
			SpringConstraintFacade.GetSpringLengthConst(),
			WeightMaps.FindRef(PropertyCollection.GetStringValue(PropertyKeys.ExtensionStiffnessName, PropertyKeys.ExtensionStiffnessName.ToString())),
			WeightMaps.FindRef(PropertyCollection.GetStringValue(PropertyKeys.CompressionStiffnessName, PropertyKeys.CompressionStiffnessName.ToString())),
			WeightMaps.FindRef(PropertyCollection.GetStringValue(PropertyKeys.DampingName, PropertyKeys.DampingName.ToString())),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.ExtensionStiffnessName, (float)DefaultStiffness)),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.CompressionStiffnessName, (float)DefaultStiffness)),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.DampingName, (float)DefaultDamping))
		)
		, ExtensionStiffnessIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.ExtensionStiffnessName))
		, CompressionStiffnessIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.CompressionStiffnessName))
		, DampingIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.DampingName))
	{
	}

	FXPBDVertexConstraints::FXPBDVertexConstraints(
		const FSolverParticlesRange& SourceParticles,
		const FSolverParticlesRange& TargetParticles,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringCrossCollectionConstraintFacade& SpringConstraintFacade)
		: FXPBDVertexConstraints(SourceParticles, TargetParticles, PropertyCollection, SpringConstraintFacade,
			Private::MakeEmbeddedSpringSetPropertyKeys(SpringConstraintFacade.GetConstraintName(), ConstraintNameBase,
				*ExtensionStiffnessPropertyName, *CompressionStiffnessPropertyName, *DampingPropertyName))
	{
	}

	FXPBDVertexConstraints::FXPBDVertexConstraints(
		const FSolverParticlesRange& SourceParticles,
		const FSolverParticlesRange& TargetParticles,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringCrossCollectionConstraintFacade& SpringConstraintFacade,
		const FEmbeddedSpringSetPropertyKeys& PropertyKeys)
		: TXPBDEmbeddedSpringConstraints<1, 1>(
			SourceParticles,
			TargetParticles,
			SpringConstraintFacade.GetSourceIndexConst(),
			SpringConstraintFacade.GetSourceWeightsConst(),
			SpringConstraintFacade.GetTargetIndexConst(),
			SpringConstraintFacade.GetTargetWeightsConst(),
			SpringConstraintFacade.GetSpringLengthConst(),
			SpringConstraintFacade.GetExtensionStiffnessScaleConst(),
			SpringConstraintFacade.GetCompressionStiffnessScaleConst(),
			SpringConstraintFacade.GetDampingRatioScaleConst(),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.ExtensionStiffnessName, (float)DefaultStiffness)),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.CompressionStiffnessName, (float)DefaultStiffness)),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.DampingName, (float)DefaultDamping))
		)
		, ExtensionStiffnessIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.ExtensionStiffnessName))
		, CompressionStiffnessIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.CompressionStiffnessName))
		, DampingIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.DampingName))
	{
	}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FXPBDVertexConstraints::FXPBDVertexConstraints(
		const FSolverParticlesRange& Particles,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringConstraintFacade& SpringConstraintFacade)
		: FXPBDVertexConstraints(Particles, TMap<FString, TConstArrayView<FRealSingle>>(), PropertyCollection, SpringConstraintFacade)
	{
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	void FXPBDVertexConstraints::SetProperties(const FCollectionPropertyConstFacade& PropertyCollection)
	{
		if (Private::IsEmbeddedSpringSetPropertyMutable(PropertyCollection, ExtensionStiffnessIndex))
		{
			const FSolverVec2 WeightedValue(PropertyCollection.GetWeightedFloatValue(ExtensionStiffnessIndex));
			ExtensionStiffness.SetWeightedValue(WeightedValue.ClampAxes(MinStiffness, MaxStiffness));
		}
		if (Private::IsEmbeddedSpringSetPropertyMutable(PropertyCollection, CompressionStiffnessIndex))
		{
			const FSolverVec2 WeightedValue(PropertyCollection.GetWeightedFloatValue(CompressionStiffnessIndex));
			CompressionStiffness.SetWeightedValue(WeightedValue.ClampAxes(MinStiffness, MaxStiffness));
		}
		if (Private::IsEmbeddedSpringSetPropertyMutable(PropertyCollection, DampingIndex))
		{
			const FSolverVec2 WeightedValue(PropertyCollection.GetWeightedFloatValue(DampingIndex));
			DampingRatio.SetWeightedValue(WeightedValue.ClampAxes(MinDampingRatio, MaxDampingRatio));
		}
	}

	const FString FXPBDVertexFaceConstraints::ConstraintNameBase = TEXT("VertexFaceSpringConstraint");
	const FString FXPBDVertexFaceConstraints::ExtensionStiffnessPropertyName = TEXT("VertexFaceSpringExtensionStiffness");
	const FString FXPBDVertexFaceConstraints::CompressionStiffnessPropertyName = TEXT("VertexFaceSpringCompressionStiffness");
	const FString FXPBDVertexFaceConstraints::DampingPropertyName = TEXT("VertexFaceSpringDamping");

	bool FXPBDVertexFaceConstraints::IsEnabled(const FCollectionPropertyConstFacade& PropertyCollection, const FString& ConstraintName)
	{
		const FEmbeddedSpringSetPropertyKeys Keys = Private::MakeEmbeddedSpringSetPropertyKeys(ConstraintName, ConstraintNameBase,
			*ExtensionStiffnessPropertyName, *CompressionStiffnessPropertyName, *DampingPropertyName);
		return PropertyCollection.IsEnabled(Keys.ExtensionStiffnessName, false);
	}

	FXPBDVertexFaceConstraints::FXPBDVertexFaceConstraints(
		const FSolverParticlesRange& Particles,
		const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringConstraintFacade& SpringConstraintFacade)
		: FXPBDVertexFaceConstraints(Particles, WeightMaps, PropertyCollection, SpringConstraintFacade,
			Private::MakeEmbeddedSpringSetPropertyKeys(SpringConstraintFacade.GetConstraintName(), ConstraintNameBase,
				*ExtensionStiffnessPropertyName, *CompressionStiffnessPropertyName, *DampingPropertyName))
	{
	}

	FXPBDVertexFaceConstraints::FXPBDVertexFaceConstraints(
		const FSolverParticlesRange& Particles,
		const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringConstraintFacade& SpringConstraintFacade,
		const FEmbeddedSpringSetPropertyKeys& PropertyKeys)
		: TXPBDEmbeddedSpringConstraints<1, 3>(
			Particles,
			SpringConstraintFacade.GetSourceIndexConst(),
			SpringConstraintFacade.GetSourceWeightsConst(),
			SpringConstraintFacade.GetTargetIndexConst(),
			SpringConstraintFacade.GetTargetWeightsConst(),
			SpringConstraintFacade.GetSpringLengthConst(),
			WeightMaps.FindRef(PropertyCollection.GetStringValue(PropertyKeys.ExtensionStiffnessName, PropertyKeys.ExtensionStiffnessName.ToString())),
			WeightMaps.FindRef(PropertyCollection.GetStringValue(PropertyKeys.CompressionStiffnessName, PropertyKeys.CompressionStiffnessName.ToString())),
			WeightMaps.FindRef(PropertyCollection.GetStringValue(PropertyKeys.DampingName, PropertyKeys.DampingName.ToString())),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.ExtensionStiffnessName, (float)DefaultStiffness)),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.CompressionStiffnessName, (float)DefaultStiffness)),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.DampingName, (float)DefaultDamping))
		)
		, ExtensionStiffnessIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.ExtensionStiffnessName))
		, CompressionStiffnessIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.CompressionStiffnessName))
		, DampingIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.DampingName))
	{
	}

	FXPBDVertexFaceConstraints::FXPBDVertexFaceConstraints(
		const FSolverParticlesRange& SourceParticles,
		const FSolverParticlesRange& TargetParticles,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringCrossCollectionConstraintFacade& SpringConstraintFacade)
		: FXPBDVertexFaceConstraints(SourceParticles, TargetParticles, PropertyCollection, SpringConstraintFacade,
			Private::MakeEmbeddedSpringSetPropertyKeys(SpringConstraintFacade.GetConstraintName(), ConstraintNameBase,
				*ExtensionStiffnessPropertyName, *CompressionStiffnessPropertyName, *DampingPropertyName))
	{
	}

	FXPBDVertexFaceConstraints::FXPBDVertexFaceConstraints(
		const FSolverParticlesRange& SourceParticles,
		const FSolverParticlesRange& TargetParticles,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringCrossCollectionConstraintFacade& SpringConstraintFacade,
		const FEmbeddedSpringSetPropertyKeys& PropertyKeys)
		: TXPBDEmbeddedSpringConstraints<1, 3>(
			SourceParticles,
			TargetParticles,
			SpringConstraintFacade.GetSourceIndexConst(),
			SpringConstraintFacade.GetSourceWeightsConst(),
			SpringConstraintFacade.GetTargetIndexConst(),
			SpringConstraintFacade.GetTargetWeightsConst(),
			SpringConstraintFacade.GetSpringLengthConst(),
			SpringConstraintFacade.GetExtensionStiffnessScaleConst(),
			SpringConstraintFacade.GetCompressionStiffnessScaleConst(),
			SpringConstraintFacade.GetDampingRatioScaleConst(),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.ExtensionStiffnessName, (float)DefaultStiffness)),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.CompressionStiffnessName, (float)DefaultStiffness)),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.DampingName, (float)DefaultDamping))
		)
		, ExtensionStiffnessIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.ExtensionStiffnessName))
		, CompressionStiffnessIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.CompressionStiffnessName))
		, DampingIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.DampingName))
	{
	}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FXPBDVertexFaceConstraints::FXPBDVertexFaceConstraints(
		const FSolverParticlesRange& Particles,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringConstraintFacade& SpringConstraintFacade)
		: FXPBDVertexFaceConstraints(Particles, TMap<FString, TConstArrayView<FRealSingle>>(), PropertyCollection, SpringConstraintFacade)
	{
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	void FXPBDVertexFaceConstraints::SetProperties(const FCollectionPropertyConstFacade& PropertyCollection)
	{
		if (Private::IsEmbeddedSpringSetPropertyMutable(PropertyCollection, ExtensionStiffnessIndex))
		{
			const FSolverVec2 WeightedValue(PropertyCollection.GetWeightedFloatValue(ExtensionStiffnessIndex));
			ExtensionStiffness.SetWeightedValue(WeightedValue.ClampAxes(MinStiffness, MaxStiffness));
		}
		if (Private::IsEmbeddedSpringSetPropertyMutable(PropertyCollection, CompressionStiffnessIndex))
		{
			const FSolverVec2 WeightedValue(PropertyCollection.GetWeightedFloatValue(CompressionStiffnessIndex));
			CompressionStiffness.SetWeightedValue(WeightedValue.ClampAxes(MinStiffness, MaxStiffness));
		}
		if (Private::IsEmbeddedSpringSetPropertyMutable(PropertyCollection, DampingIndex))
		{
			const FSolverVec2 WeightedValue(PropertyCollection.GetWeightedFloatValue(DampingIndex));
			DampingRatio.SetWeightedValue(WeightedValue.ClampAxes(MinDampingRatio, MaxDampingRatio));
		}
	}

	const FString FXPBDFaceConstraints::ConstraintNameBase = TEXT("FaceSpringConstraint");

	bool FXPBDFaceConstraints::IsEnabled(const FCollectionPropertyConstFacade& PropertyCollection, const FString& ConstraintName)
	{
		const FEmbeddedSpringSetPropertyKeys Keys = Private::MakeEmbeddedSpringSetPropertyKeys(ConstraintName, ConstraintNameBase,
			TEXT("FaceSpringExtensionStiffness"), TEXT("FaceSpringCompressionStiffness"), TEXT("FaceSpringDamping"));
		return PropertyCollection.IsEnabled(Keys.ExtensionStiffnessName, false);
	}

	FXPBDFaceConstraints::FXPBDFaceConstraints(
		const FSolverParticlesRange& Particles,
		const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringConstraintFacade& SpringConstraintFacade)
		: FXPBDFaceConstraints(Particles, WeightMaps, PropertyCollection, SpringConstraintFacade,
			Private::MakeEmbeddedSpringSetPropertyKeys(SpringConstraintFacade.GetConstraintName(), ConstraintNameBase,
				TEXT("FaceSpringExtensionStiffness"), TEXT("FaceSpringCompressionStiffness"), TEXT("FaceSpringDamping")))
	{
	}

	FXPBDFaceConstraints::FXPBDFaceConstraints(
		const FSolverParticlesRange& Particles,
		const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringConstraintFacade& SpringConstraintFacade,
		const FEmbeddedSpringSetPropertyKeys& PropertyKeys)
		: TXPBDEmbeddedSpringConstraints<3, 3>(
			Particles,
			SpringConstraintFacade.GetSourceIndexConst(),
			SpringConstraintFacade.GetSourceWeightsConst(),
			SpringConstraintFacade.GetTargetIndexConst(),
			SpringConstraintFacade.GetTargetWeightsConst(),
			SpringConstraintFacade.GetSpringLengthConst(),
			WeightMaps.FindRef(PropertyCollection.GetStringValue(PropertyKeys.ExtensionStiffnessName, PropertyKeys.ExtensionStiffnessName.ToString())),
			WeightMaps.FindRef(PropertyCollection.GetStringValue(PropertyKeys.CompressionStiffnessName, PropertyKeys.CompressionStiffnessName.ToString())),
			WeightMaps.FindRef(PropertyCollection.GetStringValue(PropertyKeys.DampingName, PropertyKeys.DampingName.ToString())),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.ExtensionStiffnessName, (float)DefaultStiffness)),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.CompressionStiffnessName, (float)DefaultStiffness)),
			FSolverVec2(PropertyCollection.GetWeightedFloatValue(PropertyKeys.DampingName, (float)DefaultDamping))
		)
		, ExtensionStiffnessIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.ExtensionStiffnessName))
		, CompressionStiffnessIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.CompressionStiffnessName))
		, DampingIndex(PropertyCollection.GetKeyNameIndex(PropertyKeys.DampingName))
	{
	}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FXPBDFaceConstraints::FXPBDFaceConstraints(
		const FSolverParticlesRange& Particles,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringConstraintFacade& SpringConstraintFacade)
		: FXPBDFaceConstraints(Particles, TMap<FString, TConstArrayView<FRealSingle>>(), PropertyCollection, SpringConstraintFacade)
	{
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	void FXPBDFaceConstraints::SetProperties(const FCollectionPropertyConstFacade& PropertyCollection)
	{
		if (Private::IsEmbeddedSpringSetPropertyMutable(PropertyCollection, ExtensionStiffnessIndex))
		{
			const FSolverVec2 WeightedValue(PropertyCollection.GetWeightedFloatValue(ExtensionStiffnessIndex));
			ExtensionStiffness.SetWeightedValue(WeightedValue.ClampAxes(MinStiffness, MaxStiffness));
		}
		if (Private::IsEmbeddedSpringSetPropertyMutable(PropertyCollection, CompressionStiffnessIndex))
		{
			const FSolverVec2 WeightedValue(PropertyCollection.GetWeightedFloatValue(CompressionStiffnessIndex));
			CompressionStiffness.SetWeightedValue(WeightedValue.ClampAxes(MinStiffness, MaxStiffness));
		}
		if (Private::IsEmbeddedSpringSetPropertyMutable(PropertyCollection, DampingIndex))
		{
			const FSolverVec2 WeightedValue(PropertyCollection.GetWeightedFloatValue(DampingIndex));
			DampingRatio.SetWeightedValue(WeightedValue.ClampAxes(MinDampingRatio, MaxDampingRatio));
		}
	}
} // End namespace Chaos::Softs
