// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "DataTypes/PVDistributionParams.h"
#include "DataTypes/PVFoliageInfo.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Utils/PVAttributes.h"

namespace PV::DistributionVectorUtils
{
	struct FPointVectorData                                                                                                                     
  	{                                                                                                                                           
	 	FVector3f ApicalDirection 			= FVector3f::ZeroVector; // TODO : Verify                                                                                  
	 	FVector3f LightOptimal    			= FVector3f::ZeroVector;                                                                                      
	 	FVector3f LightSubOptimal 			= FVector3f::ZeroVector;
	 	FVector3f UpVector 					= FVector3f::ZeroVector;
	 	float PlantGradient               	= 0.f;                                                                                                
	 	float BranchGradient              	= 0.f;                                                                                                
	 	float PlantGradientNormalized    	= 0.f;
	 	float BranchGradientNormalized    	= 0.f;
		bool bIsTip = false;
  	};
	
	FQuat4f FetchAimTarget(const EPVAimVectorType Type, const FVector3f& InputVector, const FPointVectorData& Point, const FVector3f VectorAxis, const float BlendAmount);  
	FQuat4f FetchFaceTarget(const EPVFaceVectorType Type, const FVector3f& InputVector, const FPointVectorData& Point, const FVector3f VectorAxis, const float BlendAmount);  
	
	float GetBlendPosition(const EPVAimVectorBlendAttribute BlendAttr, const FPointVectorData& Point, const FVector3f InputVector); 
	
	void AdjustAimVectors(const FPVDistributionAimVectorSettings& InAimVectors, const FPointVectorData& InPointData, const FVector3f InputVector, FVector3f& OutUpVector, FVector3f& OutNormalVector);
	void AdjustFaceVectors(const FPVDistributionFaceVectorSettings& InFaceVectors, const FPointVectorData& InPointData, const FVector3f InputVector, FVector3f& OutNormalVector);
	void ApplyRollPitchYaw(const FPVDistributionRollPitchYawSettings& InSettings, const int32 InstanceIndex, FVector3f& InOutUpVector, FVector3f& InOutNormalVector);
	void ApplyVectorSettings(const FPVDistributionVectorParams& InVectorSettings, const FPointVectorData& InPointData, const int32 InstanceIndex, FVector3f& InOutUpVector, FVector3f& InOutNormalVector);
};

namespace PV::DistributionConditionUtils
{
	struct FConditionAttributes
	{
		TArray<float> UpAlignment;
		TArray<float> Light;
		TArray<float> Scale;
		TArray<float> Tip;
		TArray<float> Health;
		TArray<float> Height;
		TArray<float> Generation;

		float GetConditionValue(EPVDistributionCondition InCondition, const int Index) const;
	};
	
	struct FNormalizedPointCaches
	{
		TArray<float> PScales;
		TArray<float> Light;
		TArray<float> Health;
		TArray<float> Height;
		TArray<float> Generation;
		bool bHasPScales = false;
		bool bHasLight  = false;
		bool bHasHealth = false;
		bool bHasHeight = false;
		bool bHasGeneration = false;

		void Reset(const int32 NumPoints);
	};

	struct FNormalizationInputs
	{
		bool bComputePScales    = true;
		bool bComputeLight      = true;
		bool bComputeHealth     = true;
		bool bComputeHeight     = true;
		bool bComputeGeneration = true;
		TArray<float> PScalesOverride;
	};

	FORCEINLINE float UpAlignmentNormalized(const FVector3f& ApicalDirection)
	{
		const float Dot = FVector3f::DotProduct(ApicalDirection.GetSafeNormal(), FVector3f::UpVector);
		
		return FMath::GetMappedRangeValueClamped(
			FVector2f(-1.0f, 1.0f), 
			FVector2f(0.0f, 1.0f), 
			Dot);
	}

	FORCEINLINE float Tip(const bool bIsTip)
	{
		return bIsTip ? 1.0f : 0.0f;
	}

	void BuildNormalizedPointCaches(
		const FManagedArrayCollection& Collection,
		const FNormalizationInputs& Options,
		FNormalizedPointCaches& OutCaches);
	
	namespace ConditionPicker
	{
		struct FPointConditionSample
		{
			float Light = 0.0f;
			float Scale = 0.0f;
			float UpAlignment = 0.0f;
			float Tip = 0.0f;
			float Health = 0.0f;
			float Height = 0.0f;
			float Generation = 0.0f;

			FORCEINLINE float Get(EPVDistributionCondition Condition) const
			{
				switch (Condition)
				{
				case EPVDistributionCondition::Light:
					return Light;
				case EPVDistributionCondition::Scale:
					return Scale;
				case EPVDistributionCondition::UpAlignment:
					return UpAlignment;
				case EPVDistributionCondition::Tip:
					return Tip;
				case EPVDistributionCondition::Health:
					return Health;
				case EPVDistributionCondition::Height:
					return Height;
				case EPVDistributionCondition::Generation:
					return Generation;
				default:
					return 0.0f;
				}
			}
		};

		using FCandidateValueGetter = TFunctionRef<float(int32, EPVDistributionCondition)>;

		using FCandidateValidFn = TFunctionRef<bool(int32)>;

		int32 PickCandidateIndex(
			const int32 NumCandidates,
			const FPVDistributionConditionParams& DistributionConditions,
			const FPointConditionSample& PointSample,
			const FRandomStream& RandomStream,
			const FCandidateValueGetter& GetCandidateValue,
			const FCandidateValidFn& IsCandidateValid);

		int32 PickCandidateIndex(
			const int32 NumCandidates,
			const FPVDistributionConditionParams& DistributionConditions,
			const FPointConditionSample& PointSample,
			const FRandomStream& RandomStream,
			const FCandidateValueGetter& GetCandidateValue);

		bool GetActiveConditionSettings(
			const FPVDistributionConditionParams& DistributionConditions,
			const EPVDistributionCondition Condition,
			FPVDistributionConditionInfluence& OutSettings);

		float GetAttributeValue(
			const FPVDistributionConditions& FoliageAttributes, 
			const EPVDistributionCondition InCondition);
	}
}

namespace PV::DistributionHelper
{
	struct FAttachmentPoint
	{
		int32 BranchIndex;
		int32 PointIndexA;
		int32 PointIndexB;
		float PointAlpha;
		FVector3f Position;
		FVector3f UpDirection;
		FVector3f NormalDirection;

		float Scale;
		float LengthFromRoot;
		bool bIsTipInstance;
		int32 TipPointIndex;

		DistributionConditionUtils::ConditionPicker::FPointConditionSample ConditionSample;
	};

	enum class EReprojectResult : uint8
	{
		Exact,
		ClampedToRoot,
		ClampedToTip,
		Degenerate,
		MissingBranch
	};

	struct FBranchArcTable
	{
		TArray<int32> PointIndices;

		TArray<int32> BranchOffsets;

		int32 NumBranches() const
		{
			return FMath::Max(BranchOffsets.Num() - 1, 0);
		}

		TConstArrayView<int32> GetArc(const int32 InBranchIndex) const
		{
			if (!BranchOffsets.IsValidIndex(InBranchIndex) || !BranchOffsets.IsValidIndex(InBranchIndex + 1))
			{
				return TConstArrayView<int32>();
			}

			const int32 Offset = BranchOffsets[InBranchIndex];
			const int32 Count = BranchOffsets[InBranchIndex + 1] - Offset;

			return Count > 0
				? TConstArrayView<int32>(PointIndices.GetData() + Offset, Count)
				: TConstArrayView<int32>();
		}
	};

	struct FReprojectionStats
	{
		int32 NumExact = 0;
		int32 NumClamped = 0;
		int32 NumDegenerate = 0;
		int32 NumMissingBranch = 0;

		int32 NumFailed() const
		{
			return NumDegenerate + NumMissingBranch;
		}

		void Count(const EReprojectResult InResult);

		void Accumulate(const FReprojectionStats& InOther);
	};

	void BuildBranchArcTable(const FManagedArrayCollection& InCollection, FBranchArcTable& OutTable);

	void BuildBranchArcTable(const FManagedArrayCollection& InCollection, const TBitArray<>& InPointsToKeep, FBranchArcTable& OutTable);

	/**
	 * Moves one pivot onto the target level of detail's branch at the same length from root, keeping the offset
	 * it stands off the branch. Orientation is left alone.
	 * @param InPointPositions Point positions, shared by every level of detail.
	 * @param InPointLengthsFromRoot Point lengths from root, shared by every level of detail.
	 * @param InSourceArc The instance's branch in the source level of detail.
	 * @param InTargetArc The same branch in the target level of detail.
	 * @param InLengthFromRoot The length from root the instance was placed at.
	 * @param InOutPivot The pivot, moved in place. Left alone when Degenerate is returned.
	 * @return Whether the length was found in the target branch or had to be clamped.
	 */
	EReprojectResult ReprojectPivot(
		FPointPositionAttributeConstView InPointPositions,
		FPointLengthFromRootAttributeConstView InPointLengthsFromRoot,
		TConstArrayView<int32> InSourceArc,
		TConstArrayView<int32> InTargetArc,
		float InLengthFromRoot,
		FVector3f& InOutPivot
	);

	/**
	 * Re-projects a run of foliage pivots onto a level of detail's segments.
	 * @param InOutCollection The level of detail's refined skeleton. Only the foliage pivots are written.
	 * @param InSourceArcs The branches in the level of detail the foliage was placed on.
	 * @param InTargetArcs The same branches in InOutCollection's level of detail.
	 * @param InFirstIndex The first instance to move.
	 * @param InNumEntries How many instances to move, or INDEX_NONE for all of them.
	 * @return Totals over the whole run.
	 */
	FReprojectionStats ReprojectFoliagePivots(
		FManagedArrayCollection& InOutCollection,
		const FBranchArcTable& InSourceArcs,
		const FBranchArcTable& InTargetArcs,
		int32 InFirstIndex = 0,
		int32 InNumEntries = INDEX_NONE
	);
}