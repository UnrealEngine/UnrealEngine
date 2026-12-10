// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GeometryCollection/Facades/CollectionPositionTargetFacade.h"
#include "Misc/Guid.h"

namespace Chaos::Softs
{
	/** Base class for non-zero length springs.*/
	class FEmbeddedSpringBaseFacade : public GeometryCollection::Facades::FPositionTargetFacade
	{
	public:
		// Group PositionTargets
		static CHAOS_API const FName SpringLength;
		UE_DEPRECATED(6.0, "The per-spring CompressionStiffness attribute is no longer part of the embedded spring schema.")
		static CHAOS_API const FName CompressionStiffness;

		// Collections of springs
		static CHAOS_API const FName SpringConstraintGroupName;
		static CHAOS_API const FName ConstraintStart;
		static CHAOS_API const FName ConstraintEnd;
		static CHAOS_API const FName ConstraintEndPointNumIndices;
		static CHAOS_API const FName ConstraintName;

		CHAOS_API FEmbeddedSpringBaseFacade(FManagedArrayCollection& InCollection, const FName& InVerticesGroup = FGeometryCollection::VerticesGroup);
		CHAOS_API FEmbeddedSpringBaseFacade(const FManagedArrayCollection& InCollection, const FName& InVerticesGroup = FGeometryCollection::VerticesGroup);

PRAGMA_DISABLE_DEPRECATION_WARNINGS
		FEmbeddedSpringBaseFacade(FEmbeddedSpringBaseFacade&&) = default;
PRAGMA_ENABLE_DEPRECATION_WARNINGS

		CHAOS_API bool IsValid() const;
		CHAOS_API void DefineSchema();

		/** Build a constraint set name from a base name and an optional set name, e.g. ("VertexSpringConstraint", "Skirt") -> "VertexSpringConstraint_Skirt". */
		static CHAOS_API FString MakeConstraintSetName(const FString& BaseConstraintName, const FString& SetName);

		/** Return the set-name suffix of a constraint set name including its leading underscore, e.g. ("VertexSpringConstraint_Skirt", "VertexSpringConstraint") -> "_Skirt" (empty for the unnamed set). Names that are not of the given type ensure and return an empty suffix. */
		static CHAOS_API FString GetConstraintSetNameSuffix(const FString& InConstraintName, const FString& BaseConstraintName);

		/** Return whether a constraint set name is the given base name or one of its named sets, i.e. the base name plus an "_<SetName>" suffix. */
		static CHAOS_API bool IsConstraintSetOfType(const FString& InConstraintName, const FString& BaseConstraintName);

	protected:
		//~ Group PositionTargets
		TManagedArrayAccessor<float> SpringLengthAttribute;
		UE_DEPRECATED(6.0, "The per-spring CompressionStiffness attribute is no longer part of the embedded spring schema; this accessor has no backing attribute.")
		TManagedArrayAccessor<float> CompressionStiffnessAttribute;

		//~ Spring Constraint Group
		TManagedArrayAccessor<int32> ConstraintStartAttribute;
		TManagedArrayAccessor<int32> ConstraintEndAttribute;
		TManagedArrayAccessor<FUintVector2> ConstraintEndPointNumIndicesAttribute;
		TManagedArrayAccessor<FString> ConstraintNameAttribute;
	};

	/** Facade for managing groups of springs with the same embedding type (e.g., vertex-vertex or barycentric point-vertex) */
	class FEmbeddedSpringConstraintFacade : public FEmbeddedSpringBaseFacade
	{
		typedef FEmbeddedSpringBaseFacade Base;
	public:
		FEmbeddedSpringConstraintFacade() = delete;
		FEmbeddedSpringConstraintFacade(const FEmbeddedSpringConstraintFacade&) = delete;
		FEmbeddedSpringConstraintFacade(FEmbeddedSpringConstraintFacade&&) = default;
		FEmbeddedSpringConstraintFacade& operator=(const FEmbeddedSpringConstraintFacade&) = delete;
		FEmbeddedSpringConstraintFacade& operator=(FEmbeddedSpringConstraintFacade&&) = delete;

		CHAOS_API void Reset();

		int32 GetConstraintIndex() const
		{
			return ConstraintIndex;
		}

		CHAOS_API int32 GetNumSprings() const;
		CHAOS_API void RemoveSprings(const TArray<int32>& SortedSpringsToRemove);

		/** Initialize from a list of Vertex-Vertex springs.
		 *  Spring Indices are VerticesGroup indices.
		*/
		CHAOS_API void Initialize(const TConstArrayView<FIntVector2>& EndPoints, const TConstArrayView<float>& InSpringLength, const FString& InConstraintName = TEXT(""));

		UE_DEPRECATED(6.0, "Per-spring stiffness and damping weights are no longer stored; author stiffness weight maps on the config nodes instead.")
		CHAOS_API void Initialize(const TConstArrayView<FIntVector2>& EndPoints, const TConstArrayView<float>& InSpringLength,
			const TConstArrayView<float>& InExtensionStiffnessWeight, const TConstArrayView<float>& InCompressionStiffnessWeight = TConstArrayView<float>(),
			const TConstArrayView<float>& InDampingWeight = TConstArrayView<float>(), const FString& InConstraintName = TEXT(""));

		/** Append from a list of Vertex-Vertex springs. Only succeeds if existing EndPointNumIndices == (1,1)
		 *  Spring Indices are VerticesGroup indices.
		*/
		CHAOS_API void Append(const TConstArrayView<FIntVector2>& EndPoints, const TConstArrayView<float>& InSpringLength);

		UE_DEPRECATED(6.0, "Per-spring stiffness and damping weights are no longer stored; author stiffness weight maps on the config nodes instead.")
		CHAOS_API void Append(const TConstArrayView<FIntVector2>& EndPoints, const TConstArrayView<float>& InSpringLength,
			const TConstArrayView<float>& InExtensionStiffnessWeight, const TConstArrayView<float>& InCompressionStiffnessWeight = TConstArrayView<float>(),
			const TConstArrayView<float>& InDampingWeight = TConstArrayView<float>());

		/** Initialize from a list of springs. This is generic for any number of end point indices. If you have vertex-vertex constraints, use the simpler Initialize method above.
		 *  Source Indices and Weights arrays are expected to be exactly EndPointNumIndices[0] long.
		 *  Target Indices and Weights arrays are expected to be exactly EndPointNumIndices[1] long.
		 *  Indices and Weights will be truncated or filled in with zeros if they aren't the expected length.
		 *  Spring Indices are VerticesGroup indices.
		*/
		CHAOS_API void Initialize(const FUintVector2& EndPointNumIndices, const TConstArrayView<TArray<int32>>& InSourceIndices, const TConstArrayView<TArray<float>>& InSourceWeights,
			const TConstArrayView<TArray<int32>>& InTargetIndices, const TConstArrayView<TArray<float>>& InTargetWeights,
			const TConstArrayView<float>& InSpringLength, const FString& InConstraintName = TEXT(""));

		UE_DEPRECATED(6.0, "Per-spring stiffness and damping weights are no longer stored; author stiffness weight maps on the config nodes instead.")
		CHAOS_API void Initialize(const FUintVector2& EndPointNumIndices, const TConstArrayView<TArray<int32>>& InSourceIndices, const TConstArrayView<TArray<float>>& InSourceWeights,
			const TConstArrayView<TArray<int32>>& InTargetIndices, const TConstArrayView<TArray<float>>& InTargetWeights,
			const TConstArrayView<float>& InSpringLength,
			const TConstArrayView<float>& InExtensionStiffnessWeight, const TConstArrayView<float>& InCompressionStiffnessWeight = TConstArrayView<float>(),
			const TConstArrayView<float>& InDampingWeight = TConstArrayView<float>(), const FString& InConstraintName = TEXT(""));

		/** Append from a list of springs. This is generic for any number of end point indices. If you have vertex-vertex constraints, use the simpler Append method above.
		 *  Source Indices and Weights arrays are expected to be exactly EndPointNumIndices[0] long.
		 *  Target Indices and Weights arrays are expected to be exactly EndPointNumIndices[1] long.
		 *  Indices and Weights will be truncated or filled in with zeros if they aren't the expected length.
		 *  Spring Indices are VerticesGroup indices.
		*/
		CHAOS_API void Append(const TConstArrayView<TArray<int32>>& InSourceIndices, const TConstArrayView<TArray<float>>& InSourceWeights,
			const TConstArrayView<TArray<int32>>& InTargetIndices, const TConstArrayView<TArray<float>>& InTargetWeights,
			const TConstArrayView<float>& InSpringLength);

		UE_DEPRECATED(6.0, "Per-spring stiffness and damping weights are no longer stored; author stiffness weight maps on the config nodes instead.")
		CHAOS_API void Append(const TConstArrayView<TArray<int32>>& InSourceIndices, const TConstArrayView<TArray<float>>& InSourceWeights,
			const TConstArrayView<TArray<int32>>& InTargetIndices, const TConstArrayView<TArray<float>>& InTargetWeights,
			const TConstArrayView<float>& InSpringLength,
			const TConstArrayView<float>& InExtensionStiffnessWeight, const TConstArrayView<float>& InCompressionStiffnessWeight = TConstArrayView<float>(),
			const TConstArrayView<float>& InDampingWeight = TConstArrayView<float>());

		//~ Spring Constraint Group
		FUintVector2 GetConstraintEndPointNumIndices() const
		{
			return ConstraintEndPointNumIndicesAttribute[ConstraintIndex];
		}

		const FString& GetConstraintName() const
		{
			return ConstraintNameAttribute[ConstraintIndex];
		}

		void SetConstraintName(const FString& InName)
		{
			ConstraintNameAttribute.ModifyAt(ConstraintIndex, InName);
		}

		//~ Group PositionTargets
		CHAOS_API TArrayView<float> GetSpringLength();
		CHAOS_API TConstArrayView<float> GetSpringLengthConst() const;
		UE_DEPRECATED(6.0, "Per-spring stiffness weights are no longer used by the cloth solver; author stiffness weight maps on the config nodes instead.")
		CHAOS_API TArrayView<float> GetExtensionStiffness();
		UE_DEPRECATED(6.0, "Per-spring stiffness weights are no longer used by the cloth solver; author stiffness weight maps on the config nodes instead.")
		CHAOS_API TConstArrayView<float> GetExtensionStiffnessConst() const;
		UE_DEPRECATED(6.0, "The per-spring CompressionStiffness attribute is no longer part of the embedded spring schema; author compression weight maps on the config nodes instead.")
		CHAOS_API TArrayView<float> GetCompressionStiffness();
		UE_DEPRECATED(6.0, "The per-spring CompressionStiffness attribute is no longer part of the embedded spring schema; author compression weight maps on the config nodes instead.")
		CHAOS_API TConstArrayView<float> GetCompressionStiffnessConst() const;
		UE_DEPRECATED(6.0, "Per-spring damping weights are no longer used by the cloth solver; author damping weight maps on the config nodes instead.")
		CHAOS_API TArrayView<float> GetDamping();
		UE_DEPRECATED(6.0, "Per-spring damping weights are no longer used by the cloth solver; author damping weight maps on the config nodes instead.")
		CHAOS_API TConstArrayView<float> GetDampingConst() const;
		CHAOS_API TConstArrayView<TArray<int32>> GetSourceIndexConst() const;
		CHAOS_API TConstArrayView<TArray<float>> GetSourceWeightsConst() const;
		CHAOS_API TConstArrayView<TArray<int32>> GetTargetIndexConst() const;
		CHAOS_API TConstArrayView<TArray<float>> GetTargetWeightsConst() const;
		/* Set Indices and Weights for a single spring.
		 *  Source Indices and Weights arrays are expected to be exactly EndPointNumIndices[0] long.
		 *  Target Indices and Weights arrays are expected to be exactly EndPointNumIndices[1] long.
		 *  Indices and Weights will be truncated or filled in with zeros if they aren't the expected length.
		 *  Spring Indices are VerticesGroup indices.*/
		CHAOS_API void SetIndicesAndWeights(const int32 SpringIndex, const TConstArrayView<int32>& InSourceIndices, const TConstArrayView<float>& InSourceWeights,
			const TConstArrayView<int32>& InTargetIndices, const TConstArrayView<float>& InTargetWeights);

		/** Initialize from another constraint. */
		CHAOS_API void Initialize(const FEmbeddedSpringConstraintFacade& Other, const int32 VertexOffset);
		/** Append from another constraint. Must have same ConstraintEndPointNumIndices*/
		CHAOS_API void Append(const FEmbeddedSpringConstraintFacade& Other, const int32 VertexOffset);

		CHAOS_API uint32 CalculateTypeHash(uint32 PreviousHash = 0) const;

		/** Remove springs with invalid vertices. */
		CHAOS_API void CleanupAndCompactInvalidSprings();

	protected:
		friend class FEmbeddedSpringFacade;
		FEmbeddedSpringConstraintFacade(FManagedArrayCollection& InCollection, const FName& InVerticesGroup, int32 InConstraintIndex);
		FEmbeddedSpringConstraintFacade(const FManagedArrayCollection& InCollection, const FName& InVerticesGroup, int32 InConstraintIndex);

	private:
		void SetDefaults();
		void SetNumSprings(int32 NumSprings);

		//~ Spring Constraint Group
		void SetConstraintEndPointNumIndices(const FUintVector2& NumIndices)
		{
			ConstraintEndPointNumIndicesAttribute.ModifyAt(ConstraintIndex, NumIndices);
		}

		//~ Group PositionTargets
		TArrayView<TArray<int32>> GetSourceIndex();
		TArrayView<TArray<float>> GetSourceWeights();
		TArrayView<TArray<int32>> GetTargetIndex();
		TArrayView<TArray<float>> GetTargetWeights();
		int32 ConstraintIndex;
	};

	/** Facade for managing all FEmbeddedSpringConstraintFacade within a collection */
	class FEmbeddedSpringFacade : public FEmbeddedSpringBaseFacade
	{
		typedef FEmbeddedSpringBaseFacade Base;
	public:

		FEmbeddedSpringFacade(FManagedArrayCollection& InCollection, const FName& InVerticesGroup = FGeometryCollection::VerticesGroup)
			: Base(InCollection, InVerticesGroup)
		{
		}

		FEmbeddedSpringFacade(const FManagedArrayCollection& InCollection, const FName& InVerticesGroup = FGeometryCollection::VerticesGroup)
			: Base(InCollection, InVerticesGroup)
		{}

		/** Append contents of another facade to this one. */
		CHAOS_API void Append(const FEmbeddedSpringFacade& Other, int32 VertexOffset);

		/** Constraints (lists of springs) management */
		int32 GetNumSpringConstraints() const
		{
			return ConstraintStartAttribute.Num();
		}
		CHAOS_API void SetNumSpringConstraints(int32 Num);
		CHAOS_API FEmbeddedSpringConstraintFacade GetSpringConstraint(int32 ConstraintIndex);
		CHAOS_API FEmbeddedSpringConstraintFacade GetSpringConstraintConst(int32 ConstraintIndex) const;
		CHAOS_API int32 AddSpringConstraint();
		FEmbeddedSpringConstraintFacade AddGetSpringConstraint()
		{
			return GetSpringConstraint(AddSpringConstraint());
		}
		CHAOS_API void RemoveSpringConstraints(const TArray<int32>& SortedDeletionList);

		CHAOS_API uint32 CalculateTypeHash(uint32 PreviousHash = 0) const;

		/** Remove springs with invalid vertices.*/
		CHAOS_API void CleanupAndCompactInvalidSprings();
	};

	/**
	 * One set of springs between two collections (e.g. two cloths of an outfit): the embedded spring set plus the source and target collection GUIDs,
	 * and per-spring stiffness and damping scales in [0, 1] standing in for the weight maps that can't be resolved across collections at solve time.
	 */
	class FEmbeddedSpringCrossCollectionConstraintFacade final : public FEmbeddedSpringConstraintFacade
	{
		typedef FEmbeddedSpringConstraintFacade Base;
	public:
		FEmbeddedSpringCrossCollectionConstraintFacade(FEmbeddedSpringCrossCollectionConstraintFacade&&) = default;

		//~ Spring Constraint Group, invalid GUIDs when the cross collection schema is absent
		CHAOS_API FGuid GetSourceCollectionGuid() const;
		CHAOS_API FGuid GetTargetCollectionGuid() const;
		CHAOS_API void SetCollectionGuids(const FGuid& SourceCollectionGuid, const FGuid& TargetCollectionGuid);

		//~ Group PositionTargets, the const views are empty when the cross collection schema is absent
		CHAOS_API TArrayView<float> GetExtensionStiffnessScale();
		CHAOS_API TConstArrayView<float> GetExtensionStiffnessScaleConst() const;
		CHAOS_API TArrayView<float> GetCompressionStiffnessScale();
		CHAOS_API TConstArrayView<float> GetCompressionStiffnessScaleConst() const;
		CHAOS_API TArrayView<float> GetDampingRatioScale();
		CHAOS_API TConstArrayView<float> GetDampingRatioScaleConst() const;

		/** Initialize from another cross collection constraint, GUIDs and scales included. */
		using Base::Initialize;
		CHAOS_API void Initialize(const FEmbeddedSpringCrossCollectionConstraintFacade& Other, const int32 VertexOffset);

	private:
		friend class FEmbeddedSpringCrossCollectionFacade;
		FEmbeddedSpringCrossCollectionConstraintFacade(FManagedArrayCollection& InCollection, const FName& InVerticesGroup, int32 InConstraintIndex);
		FEmbeddedSpringCrossCollectionConstraintFacade(const FManagedArrayCollection& InCollection, const FName& InVerticesGroup, int32 InConstraintIndex);

		//~ Spring Constraint Group
		TManagedArrayAccessor<FGuid> SourceCollectionGuidAttribute;
		TManagedArrayAccessor<FGuid> TargetCollectionGuidAttribute;

		//~ Group PositionTargets
		TManagedArrayAccessor<float> ExtensionStiffnessScaleAttribute;
		TManagedArrayAccessor<float> CompressionStiffnessScaleAttribute;
		TManagedArrayAccessor<float> DampingRatioScaleAttribute;
	};

	/** Facade for managing all FEmbeddedSpringCrossCollectionConstraintFacade within a collection. */
	class FEmbeddedSpringCrossCollectionFacade final : public FEmbeddedSpringFacade
	{
		typedef FEmbeddedSpringFacade Base;
	public:
		// Spring Constraint Group
		static CHAOS_API const FName SourceCollectionGuid;
		static CHAOS_API const FName TargetCollectionGuid;
		// Group PositionTargets
		static CHAOS_API const FName ExtensionStiffnessScale;
		static CHAOS_API const FName CompressionStiffnessScale;
		static CHAOS_API const FName DampingRatioScale;

		CHAOS_API FEmbeddedSpringCrossCollectionFacade(FManagedArrayCollection& InCollection, const FName& InVerticesGroup = FGeometryCollection::VerticesGroup);
		CHAOS_API FEmbeddedSpringCrossCollectionFacade(const FManagedArrayCollection& InCollection, const FName& InVerticesGroup = FGeometryCollection::VerticesGroup);

		CHAOS_API bool IsValid() const;
		CHAOS_API void DefineSchema();

		CHAOS_API FEmbeddedSpringCrossCollectionConstraintFacade GetSpringConstraint(int32 ConstraintIndex);
		CHAOS_API FEmbeddedSpringCrossCollectionConstraintFacade GetSpringConstraintConst(int32 ConstraintIndex) const;
		FEmbeddedSpringCrossCollectionConstraintFacade AddGetSpringConstraint()
		{
			return GetSpringConstraint(AddSpringConstraint());
		}

	private:
		//~ Spring Constraint Group
		TManagedArrayAccessor<FGuid> SourceCollectionGuidAttribute;
		TManagedArrayAccessor<FGuid> TargetCollectionGuidAttribute;

		//~ Group PositionTargets
		TManagedArrayAccessor<float> ExtensionStiffnessScaleAttribute;
		TManagedArrayAccessor<float> CompressionStiffnessScaleAttribute;
		TManagedArrayAccessor<float> DampingRatioScaleAttribute;
	};
}
