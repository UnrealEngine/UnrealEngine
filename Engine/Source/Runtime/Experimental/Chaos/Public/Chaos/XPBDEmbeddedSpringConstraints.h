// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/CollectionEmbeddedSpringConstraintFacade.h"
#include "Chaos/GraphColoring.h"
#include "Chaos/XPBDSpringConstraints.h"
#include "Chaos/PBDFlatWeightMap.h"
#include "Chaos/SoftsSpring.h"
#include "Containers/Array.h"
#include "Containers/Map.h"

namespace Chaos
{
	class FDebugDrawHandle;
}
struct FDeformableDebugDrawParams;

namespace Chaos::Softs
{
	template<int32 Source, int32 Target>
	struct TIsXPBDEmbeddedSpringSizePrecompiled
	{
		static constexpr bool Value = false;
	};
	template<>
	struct TIsXPBDEmbeddedSpringSizePrecompiled<1, 1>
	{
		static constexpr bool Value = true;
	};
	template<>
	struct TIsXPBDEmbeddedSpringSizePrecompiled<1, 3>
	{
		static constexpr bool Value = true;
	};
	template<>
	struct TIsXPBDEmbeddedSpringSizePrecompiled<3, 3>
	{
		static constexpr bool Value = true;
	};

	template <int32 Source, int32 Target>
	class TXPBDEmbeddedSpringConstraints
	{
	public:
		static constexpr FSolverReal MinStiffness = (FSolverReal)0;
		static constexpr FSolverReal MaxStiffness = (FSolverReal)UE_BIG_NUMBER;
		static constexpr FSolverReal SoftMaxStiffness = (FSolverReal)1e14; // Stiffnesses greater than this will be treated as "hard" PBD constraints
		static constexpr FSolverReal MinDampingRatio = (FSolverReal)0.;
		static constexpr FSolverReal MaxDampingRatio = (FSolverReal)1000.;
		static constexpr int32 N = Source + Target;
		static constexpr bool bCanUseISPC = INTEL_ISPC && TIsXPBDEmbeddedSpringSizePrecompiled<Source, Target>::Value;

		/** The vertex maps are per-vertex weights in [0,1] averaged onto each spring to select within the corresponding low-high parameter range. */
		TXPBDEmbeddedSpringConstraints(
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
			const FSolverVec2& InDampingRatio);

		/**
		 * Springs between two particle ranges, the source end points indexing SourceParticles and the target end points TargetParticles (e.g. two cloths).
		 * The per-spring multipliers in [0,1] select within the low-high parameter ranges, since weight maps of two ranges can't be averaged at solve time.
		 */
		TXPBDEmbeddedSpringConstraints(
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
			const FSolverVec2& InDampingRatio);

		virtual ~TXPBDEmbeddedSpringConstraints() = default;

		CHAOS_API void Init();

		void ApplyProperties(const FSolverReal /*Dt*/, const int32 /*NumIterations*/)
		{
		}

		CHAOS_API void Apply(FSolverParticlesRange& Particles, const FSolverReal Dt) const;

		/** Apply the springs built between two particle ranges. */
		CHAOS_API void Apply(FSolverParticlesRange& SourceParticles, FSolverParticlesRange& TargetParticles, const FSolverReal Dt) const;

		const TArray<TVector<int32, N>>& GetConstraints() const
		{
			return Constraints;
		}
		const TArray<TVector<FSolverReal, N>>& GetWeights() const
		{
			return Weights;
		}
		const TArray<FSolverReal>& GetSpringLengths() const
		{
			return SpringLengths;
		}
		FSolverReal GetExtensionStiffness(const int32 ConstraintIndex) const
		{
			return ExtensionStiffness.GetValue(ConstraintIndex);
		}
		FSolverReal GetCompressionStiffness(const int32 ConstraintIndex) const
		{
			return CompressionStiffness.GetValue(ConstraintIndex);
		}

		/** End points of a spring interpolated from the given positions, pass the same view twice for single range springs. */
		CHAOS_API void GetSpringEndPoints(int32 ConstraintIndex, TConstArrayView<FSolverVec3> SourcePositions, TConstArrayView<FSolverVec3> TargetPositions, FSolverVec3& OutSource, FSolverVec3& OutTarget) const;

		/** Whether the spring pulls at the given end points, i.e. the stiffness for its current length is non zero. */
		CHAOS_API bool IsSpringActive(int32 ConstraintIndex, const FSolverVec3& InSource, const FSolverVec3& InTarget) const;

		// Emits this constraint's springs as generic weighted spring rows with their extension stiffness; target weights are stored negated internally.
		CHAOS_API void AppendWeightedSpringRows(TArray<Spring::FWeightedSpringRow>& OutRows) const;

#if CHAOS_DEBUG_DRAW
		CHAOS_API void DebugDraw(const FSolverParticlesRange& Particles, const Chaos::FDebugDrawHandle& Handle, const FDeformableDebugDrawParams& Params) const;
#endif

	private:

		/** Fill the constraints from the end point arrays, skipping the fully kinematic springs. Return the indices of the kept springs. */
		TArray<int32> InitConstraints(
			const FSolverParticlesRange& SourceParticles,
			const FSolverParticlesRange& TargetParticles,
			const TConstArrayView<TArray<int32>>& InSourceIndices,
			const TConstArrayView<TArray<FRealSingle>>& InSourceWeights,
			const TConstArrayView<TArray<int32>>& InTargetIndices,
			const TConstArrayView<TArray<FRealSingle>>& InTargetWeights,
			const TConstArrayView<FRealSingle>& InSpringLengths);

		/** Average a per-vertex weight map into per-spring multipliers using the endpoint barycentric weights (empty result when the map size doesn't match the particle range). */
		TArray<FRealSingle> ComputePerSpringMultipliers(const TConstArrayView<FRealSingle>& VertexWeightMap, const FSolverParticlesRange& Particles) const;

#if INTEL_ISPC
		void InitColor(const FSolverParticlesRange& Particles);
		CHAOS_API void ApplyISPC(FSolverParticlesRange& Particles, const FSolverReal Dt) const;
#endif
		void ApplyInternal(FSolverParticlesRange& Particles, const FSolverReal Dt) const;

		TArray<TVector<int32, N>> Constraints;
		TArray<TVector<FSolverReal, N>> Weights; // Weights for Targets are -TargetWeight
		TArray<FSolverReal> SpringLengths;

		mutable TArray<FSolverReal> Lambdas;
		mutable TArray<FSolverReal> LambdasDamping;
		TArray<int32> ConstraintsPerColorStartIndex; // Constraints are ordered so each batch is contiguous. This is ColorNum + 1 length so it can be used as start and end.

	protected:
		FPBDFlatWeightMap ExtensionStiffness;
		FPBDFlatWeightMap CompressionStiffness;
		FPBDFlatWeightMap DampingRatio;
	};

	/** Property key names for one embedded spring constraint set, derived from the set's constraint name. */
	struct FEmbeddedSpringSetPropertyKeys
	{
		FName ExtensionStiffnessName;
		FName CompressionStiffnessName;
		FName DampingName;
	};

	class FXPBDVertexConstraints : public TXPBDEmbeddedSpringConstraints<1, 1>
	{
	public:
		static constexpr FSolverReal DefaultStiffness = (FSolverReal)100.;
		static constexpr FSolverReal DefaultDamping = (FSolverReal)1.;

		/** Base constraint set name; a named set appends "_<SetName>" to it and to its property keys. */
		static CHAOS_API const FString ConstraintNameBase;
		static CHAOS_API const FString ExtensionStiffnessPropertyName;
		static CHAOS_API const FString CompressionStiffnessPropertyName;
		static CHAOS_API const FString DampingPropertyName;

		static CHAOS_API bool IsEnabled(const FCollectionPropertyConstFacade& PropertyCollection, const FString& ConstraintName);

		UE_DEPRECATED(6.0, "Use IsEnabled with the constraint set name instead.")
		static bool IsEnabled(const FCollectionPropertyConstFacade& PropertyCollection)
		{
			return IsEnabled(PropertyCollection, ConstraintNameBase);
		}

		CHAOS_API FXPBDVertexConstraints(
			const FSolverParticlesRange& Particles,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringConstraintFacade& SpringConstraintFacade
		);

		/** Springs between two particle ranges (e.g. two cloths), the cross collection set's scales standing in for the weight maps. */
		CHAOS_API FXPBDVertexConstraints(
			const FSolverParticlesRange& SourceParticles,
			const FSolverParticlesRange& TargetParticles,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringCrossCollectionConstraintFacade& SpringConstraintFacade
		);

		UE_DEPRECATED(6.0, "Use the constructor taking WeightMaps instead.")
		CHAOS_API FXPBDVertexConstraints(
			const FSolverParticlesRange& Particles,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringConstraintFacade& SpringConstraintFacade
		);

		CHAOS_API void SetProperties(const FCollectionPropertyConstFacade& PropertyCollection);

	private:
		FXPBDVertexConstraints(
			const FSolverParticlesRange& Particles,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringConstraintFacade& SpringConstraintFacade,
			const FEmbeddedSpringSetPropertyKeys& PropertyKeys);

		FXPBDVertexConstraints(
			const FSolverParticlesRange& SourceParticles,
			const FSolverParticlesRange& TargetParticles,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringCrossCollectionConstraintFacade& SpringConstraintFacade,
			const FEmbeddedSpringSetPropertyKeys& PropertyKeys);

		int32 ExtensionStiffnessIndex = INDEX_NONE;
		int32 CompressionStiffnessIndex = INDEX_NONE;
		int32 DampingIndex = INDEX_NONE;
	};

	class FXPBDVertexFaceConstraints : public TXPBDEmbeddedSpringConstraints<1, 3>
	{
	public:
		static constexpr FSolverReal DefaultStiffness = (FSolverReal)100.;
		static constexpr FSolverReal DefaultDamping = (FSolverReal)1.;

		/** Base constraint set name; a named set appends "_<SetName>" to it and to its property keys. */
		static CHAOS_API const FString ConstraintNameBase;
		static CHAOS_API const FString ExtensionStiffnessPropertyName;
		static CHAOS_API const FString CompressionStiffnessPropertyName;
		static CHAOS_API const FString DampingPropertyName;

		static CHAOS_API bool IsEnabled(const FCollectionPropertyConstFacade& PropertyCollection, const FString& ConstraintName);

		UE_DEPRECATED(6.0, "Use IsEnabled with the constraint set name instead.")
		static bool IsEnabled(const FCollectionPropertyConstFacade& PropertyCollection)
		{
			return IsEnabled(PropertyCollection, ConstraintNameBase);
		}

		CHAOS_API FXPBDVertexFaceConstraints(
			const FSolverParticlesRange& Particles,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringConstraintFacade& SpringConstraintFacade
		);

		/** Springs between two particle ranges (e.g. two cloths), the cross collection set's scales standing in for the weight maps. */
		CHAOS_API FXPBDVertexFaceConstraints(
			const FSolverParticlesRange& SourceParticles,
			const FSolverParticlesRange& TargetParticles,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringCrossCollectionConstraintFacade& SpringConstraintFacade
		);

		UE_DEPRECATED(6.0, "Use the constructor taking WeightMaps instead.")
		CHAOS_API FXPBDVertexFaceConstraints(
			const FSolverParticlesRange& Particles,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringConstraintFacade& SpringConstraintFacade
		);

		CHAOS_API void SetProperties(const FCollectionPropertyConstFacade& PropertyCollection);

	private:
		FXPBDVertexFaceConstraints(
			const FSolverParticlesRange& Particles,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringConstraintFacade& SpringConstraintFacade,
			const FEmbeddedSpringSetPropertyKeys& PropertyKeys);

		FXPBDVertexFaceConstraints(
			const FSolverParticlesRange& SourceParticles,
			const FSolverParticlesRange& TargetParticles,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringCrossCollectionConstraintFacade& SpringConstraintFacade,
			const FEmbeddedSpringSetPropertyKeys& PropertyKeys);

		int32 ExtensionStiffnessIndex = INDEX_NONE;
		int32 CompressionStiffnessIndex = INDEX_NONE;
		int32 DampingIndex = INDEX_NONE;
	};

	class FXPBDFaceConstraints : public TXPBDEmbeddedSpringConstraints<3, 3>
	{
	public:
		static constexpr FSolverReal DefaultStiffness = (FSolverReal)100.;
		static constexpr FSolverReal DefaultDamping = (FSolverReal)1.;

		/** Base constraint set name; a named set appends "_<SetName>" to it and to its property keys. */
		static CHAOS_API const FString ConstraintNameBase;

		static CHAOS_API bool IsEnabled(const FCollectionPropertyConstFacade& PropertyCollection, const FString& ConstraintName);

		UE_DEPRECATED(6.0, "Use IsEnabled with the constraint set name instead.")
		static bool IsEnabled(const FCollectionPropertyConstFacade& PropertyCollection)
		{
			return IsEnabled(PropertyCollection, ConstraintNameBase);
		}

		CHAOS_API FXPBDFaceConstraints(
			const FSolverParticlesRange& Particles,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringConstraintFacade& SpringConstraintFacade
		);

		UE_DEPRECATED(6.0, "Use the constructor taking WeightMaps instead.")
		CHAOS_API FXPBDFaceConstraints(
			const FSolverParticlesRange& Particles,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringConstraintFacade& SpringConstraintFacade
		);

		CHAOS_API void SetProperties(const FCollectionPropertyConstFacade& PropertyCollection);

	private:
		FXPBDFaceConstraints(
			const FSolverParticlesRange& Particles,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringConstraintFacade& SpringConstraintFacade,
			const FEmbeddedSpringSetPropertyKeys& PropertyKeys);

		int32 ExtensionStiffnessIndex = INDEX_NONE;
		int32 CompressionStiffnessIndex = INDEX_NONE;
		int32 DampingIndex = INDEX_NONE;
	};
}  // End namespace Chaos::Softs

