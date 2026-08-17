// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/AssetUserData.h"

#if WITH_EDITOR
#include "IO/IoHash.h"
#include "Templates/PimplPtr.h"
#endif

#include "DynamicWindSkeletalData.generated.h"

class USkeletalMesh;

USTRUCT()
struct FDynamicWindDirectionalArea
{
	GENERATED_BODY()

	UPROPERTY()
	FVector3f TensorDiagonal = FVector3f::ZeroVector;

	UPROPERTY()
	FVector3f TensorOffDiagonal = FVector3f::ZeroVector;

	UPROPERTY()
	FVector3f AxisCenterOfPressureX = FVector3f::ZeroVector;

	UPROPERTY()
	FVector3f AxisCenterOfPressureY = FVector3f::ZeroVector;

	UPROPERTY()
	FVector3f AxisCenterOfPressureZ = FVector3f::ZeroVector;

	float GetTrace() const
	{
		return TensorDiagonal.X + TensorDiagonal.Y + TensorDiagonal.Z;
	}

	float EvaluateShape(const FVector3f& UnitDirection) const
	{
		const float Trace = GetTrace();
		if (Trace <= UE_KINDA_SMALL_NUMBER)
		{
			return 1.0f;
		}

		const FVector3f D = UnitDirection;
		const float Quadratic =
			  D.X * D.X * TensorDiagonal.X
			+ D.Y * D.Y * TensorDiagonal.Y
			+ D.Z * D.Z * TensorDiagonal.Z
			+ 2.0f * (D.X * D.Y * TensorOffDiagonal.X
			        + D.X * D.Z * TensorOffDiagonal.Y
			        + D.Y * D.Z * TensorOffDiagonal.Z);

		return FMath::Sqrt(FMath::Max(Quadratic, 0.0f) / (Trace / 3.0f));
	}
};

FORCEINLINE FArchive& operator<<(FArchive& Ar, FDynamicWindDirectionalArea& A)
{
	Ar << A.TensorDiagonal;
	Ar << A.TensorOffDiagonal;
	Ar << A.AxisCenterOfPressureX;
	Ar << A.AxisCenterOfPressureY;
	Ar << A.AxisCenterOfPressureZ;
	return Ar;
}

USTRUCT()
struct FDynamicWindOcclusionSH
{
	GENERATED_BODY()

	UPROPERTY()
	FVector4f Band0And1 = FVector4f::Zero();

	UPROPERTY()
	FVector4f Band2Lower = FVector4f::Zero();

	UPROPERTY()
	float Band2Last = 0.0f;

	float operator[](int32 Index) const
	{
		return (Index < 4) ? Band0And1[Index] : ((Index < 8) ? Band2Lower[Index - 4] : Band2Last);
	}

	float& operator[](int32 Index)
	{
		return (Index < 4) ? Band0And1[Index] : ((Index < 8) ? Band2Lower[Index - 4] : Band2Last);
	}

	void ToFloats(float Out[9]) const
	{
		for (int32 Index = 0; Index < 9; ++Index)
		{
			Out[Index] = (*this)[Index];
		}
	}
};

inline void DynamicWindOcclusionSHBasis(const FVector3f& D, float OutBasis[9])
{
	OutBasis[0] = 0.2820947918f;
	OutBasis[1] = 0.4886025119f * D.Y;
	OutBasis[2] = 0.4886025119f * D.Z;
	OutBasis[3] = 0.4886025119f * D.X;
	OutBasis[4] = 1.0925484306f * D.X * D.Y;
	OutBasis[5] = 1.0925484306f * D.Y * D.Z;
	OutBasis[6] = 0.3153915653f * (3.0f * D.Z * D.Z - 1.0f);
	OutBasis[7] = 1.0925484306f * D.X * D.Z;
	OutBasis[8] = 0.5462742153f * (D.X * D.X - D.Y * D.Y);
}

inline float DynamicWindEvaluateOcclusionSH(const FDynamicWindOcclusionSH& SH, const FVector3f& D)
{
	float Basis[9];
	DynamicWindOcclusionSHBasis(D, Basis);
	float Sum = 0.0f;
	for (int32 Index = 0; Index < 9; ++Index)
	{
		Sum += SH[Index] * Basis[Index];
	}
	return FMath::Max(Sum, 0.0f);
}

USTRUCT()
struct FDynamicWindMeshBoneData
{
	GENERATED_BODY()

	UPROPERTY()
	float Mass = 0.0f;

	UPROPERTY()
	float DragArea = 0.0f;

	UPROPERTY()
	float LengthInMeters = 0.0f;

	UPROPERTY()
	FVector3f CenterOfMassOffset = FVector3f::ZeroVector;

	UPROPERTY()
	FVector3f CenterOfPressureOffset = FVector3f::ZeroVector;

	UPROPERTY()
	float SubtreeMass = 0.0f;

	UPROPERTY()
	float SubtreeDragArea = 0.0f;

	UPROPERTY()
	float SubtreeInertiaAboutCOM = 0.0f;

	UPROPERTY()
	FVector3f SubtreeCenterOfMassOffset = FVector3f::ZeroVector;

	UPROPERTY()
	FVector3f SubtreeCenterOfPressureOffset = FVector3f::ZeroVector;

	UPROPERTY()
	float LongestPathArcLength = 0.0f;

	UPROPERTY()
	float CrossSectionRadius = 0.0f;

	UPROPERTY()
	FDynamicWindDirectionalArea DirectionalArea;

	UPROPERTY()
	FDynamicWindDirectionalArea SubtreeDirectionalArea;

	UPROPERTY()
	FDynamicWindOcclusionSH DirectionalOcclusionSH;

	UPROPERTY()
	float DirectionalPhysicalAreaRatio = 1.0f;

	float GetRodInertiaAboutCenterOfMass() const
	{
		return (1.0f / 12.0f) * Mass * LengthInMeters * LengthInMeters;
	}

	float GetSheddingCoefficient(bool bIsTrunkBone) const
	{
		if (bIsTrunkBone)
		{
			return 0.2f; // smooth cylinder
		}

		const float SafeLength = FMath::Max(LengthInMeters, 0.01f);
		const float AreaPerLengthSquared = DragArea / (SafeLength * SafeLength);
		return (AreaPerLengthSquared > 1.0f)
			? 1.2f   // leafy cluster (high A/L^2): bluff body with sharp edges, sheds hard
			: 0.5f;  // twig: cylindrical, moderate sharp-edge effects
	}
};

FORCEINLINE FArchive& operator<<(FArchive& Ar, FDynamicWindMeshBoneData& B)
{
	Ar << B.Mass;
	Ar << B.DragArea;
	Ar << B.LengthInMeters;
	Ar << B.CenterOfMassOffset;
	Ar << B.CenterOfPressureOffset;
	Ar << B.SubtreeMass;
	Ar << B.SubtreeDragArea;
	Ar << B.SubtreeInertiaAboutCOM;
	Ar << B.SubtreeCenterOfMassOffset;
	Ar << B.SubtreeCenterOfPressureOffset;
	Ar << B.LongestPathArcLength;
	Ar << B.CrossSectionRadius;
	Ar << B.DirectionalArea;
	Ar << B.SubtreeDirectionalArea;
	Ar << B.DirectionalOcclusionSH.Band0And1;
	Ar << B.DirectionalOcclusionSH.Band2Lower;
	Ar << B.DirectionalOcclusionSH.Band2Last;
	Ar << B.DirectionalPhysicalAreaRatio;
	return Ar;
}

USTRUCT()
struct FDynamicWindSimulationGroupData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Skeletal Data")
	bool bUseDualInfluence = false;

	UPROPERTY(EditAnywhere, Category = "Skeletal Data", meta=(EditCondition = "!bUseDualInfluence", ClampMin=0.0f, ClampMax=1.0f))
	float Influence = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Skeletal Data", meta=(EditCondition = "bUseDualInfluence", ClampMin=0.0f, ClampMax=1.0f))
	float MinInfluence = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Skeletal Data", meta=(EditCondition = "bUseDualInfluence", ClampMin=0.0f, ClampMax=1.0f))
	float MaxInfluence = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Skeletal Data", meta=(EditCondition = "bUseDualInfluence", ClampMin=0.0f, ClampMax=1.0f))
	float ShiftTop = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Skeletal Data", meta=(DisplayName = "Is Trunk?"))
	bool bIsTrunkGroup = false;

	// === Physics authoring ===
	// Each property tapers Base → Tip along the chain ratio, shaped by TipFalloffPower.
	// Set Base = Tip for uniform behavior. Trunk and branch groups share the same field set;
	// CVar defaults differ based on bIsTrunkGroup.
	//
	// Frequency and settling time are authored as scales on the resolved defaults rather than as absolute
	// values, so every group runs through the length gradient, the settling coupling and the amplitude
	// compensation. The mass viewer reports the resolved Hz.

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideBaseFrequencyScale = false;

	/** Scales the resolved sway/flutter natural frequency at the chain anchor. 1 = the default for this group. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideBaseFrequencyScale", ClampMin="0.1", ClampMax="10.0"))
	float BaseFrequencyScale = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideTipFrequencyScale = false;

	/** Scales the resolved sway/flutter natural frequency at the chain tip. 1 = the default for this group. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideTipFrequencyScale", ClampMin="0.1", ClampMax="10.0"))
	float TipFrequencyScale = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideFlutterFrequencyScale = false;

	/** Scales the vortex-shedding flutter frequency for this group, as a multiple of each bone's natural frequency. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideFlutterFrequencyScale", ClampMin="0.0", ClampMax="12.0", UIMin="1.0", UIMax="8.0", Delta="0.1"))
	float FlutterFrequencyScale = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideTipFalloffPower = false;

	/** Power curve on every Base → Tip lerp (Frequency, SettlingTime, MaxBend). >1 reaches tip values earlier
	 *  along the chain; <1 holds base values longer (rooted base, whippy tip). 1 = linear. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideTipFalloffPower", ClampMin="0.1", ClampMax="5.0"))
	float TipFalloffPower = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideBaseSettlingTimeScale = false;

	/** Scales the resolved settling time at the chain anchor. 1 = the default for this group. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideBaseSettlingTimeScale", ClampMin="0.1", ClampMax="10.0"))
	float BaseSettlingTimeScale = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideTipSettlingTimeScale = false;

	/** Scales the resolved settling time at the chain tip. 1 = the default for this group. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideTipSettlingTimeScale", ClampMin="0.1", ClampMax="10.0"))
	float TipSettlingTimeScale = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideBaseMaxBendAngle = false;

	/** Total bend budget for this group's whole chain at its anchor, in degrees end to end. Runtime
	 *  converts to radians and divides it per bone by the chain's arc length, so it is independent of
	 *  chain length and bone count. Applies to trunk and branch groups alike. 0 = rigid. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideBaseMaxBendAngle", ClampMin="0.0", ClampMax="360.0", UIMin="0.0", UIMax="360.0"))
	float BaseMaxBendAngle = 90.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideTipMaxBendAngle = false;

	/** Same budget at the chain tip, in degrees end to end. Tips can usually bend further than the anchor. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideTipMaxBendAngle", ClampMin="0.0", ClampMax="360.0", UIMin="0.0", UIMax="360.0"))
	float TipMaxBendAngle = 90.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideLengthFrequencyVariation = false;

	/** Exponent on frequency vs path length. 0 = no variation; >0 makes shorter structures sway faster.
	 *  Branches grade along the chain (path length varies per bone); trunks grade across assets by tree
	 *  height, since an unforked trunk's path length is near-constant along it. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideLengthFrequencyVariation", ClampMin="0.0", ClampMax="3.0"))
	float LengthFrequencyVariation = 0.5f;

	/** Overall wind-response multiplier for this group. Scales the force directly. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(ClampMin="0.0", UIMin="0.1", UIMax="4.0"))
	float WindResponseScale = 1.0f;
};

/**
 * Resolved physics parameters for one bone, computed by UDynamicWindSkeletalData::ResolveBonePhysicsParameters().
 * Encapsulates the values the integrator needs after CVar-default + asset-override resolution and any height-based
 * (trunk taper) interpolation. All values are in observable / engineering units; conversion to spring stiffness
 * and damping coefficients happens in the provider once baked inertia is available.
 */
struct FDynamicWindBonePhysicsParameters
{
	float Frequency = 2.0f;
	float SettlingTime = 1.0f;
	float MaxBend = 0.4f;
	float LengthFrequencyVariation = 0.0f;
	float InertiaScale = 1.0f;
	float FlutterFrequency = 1.0f;
	float WindResponseScale = 1.0f;
	bool  bUseHardBendClamp = true;
};

/** Per-bone frequency, settling time and amplitude gain after the length gradient is applied. */
struct FDynamicWindResolvedBonePhysics
{
	float FrequencyHz = 0.0f;

	/** Settle asked for by the ramp. The stiffness and damping coefficients are derived from this. */
	float RequestedSettlingTimeSeconds = 0.0f;

	/**
	 * Settle the integrator produces. It saturates the damping ratio to [0.005, 1], so a request outside
	 * that band is not honoured and the motion settles over this instead. Debug views read this one.
	 */
	float SimulatedSettlingTimeSeconds = 0.0f;

	float CurvatureGain = 1.0f;
};

/**
 * Applies the length-frequency gradient, its settling coupling and its amplitude compensation to parameters
 * already resolved by ResolveBonePhysicsParameters. ParamsAtBase and ParamsAtTip are the same bone's chain
 * endpoints, which bound the gradient. Shared so the editor reports the values the simulation uses.
 */
DYNAMICWIND_API FDynamicWindResolvedBonePhysics DynamicWindResolveBonePhysics(
	const FDynamicWindBonePhysicsParameters& Params,
	const FDynamicWindBonePhysicsParameters& ParamsAtBase,
	const FDynamicWindBonePhysicsParameters& ParamsAtTip,
	float LongestPathArcLength,
	bool  bIsTrunkBone);

USTRUCT()
struct FDynamicWindSimulationGroupBoneLookup
{
	GENERATED_BODY()

	UPROPERTY()
	int32 SimulationGroupIndex = INDEX_NONE;

	UPROPERTY()
	TSet<int32> BoneIndices;
};

USTRUCT()
struct FDynamicWindBoneChainData
{
	GENERATED_BODY()

	UPROPERTY()
	uint32 NumBones = 0;

	UPROPERTY()
	float ChainLength = 0.0f;
};

USTRUCT()
struct FDynamicWindExtraBoneData
{
	GENERATED_BODY()

	UPROPERTY()
	int32 BoneChainOriginBoneIndex = INDEX_NONE;
	
	UPROPERTY()
	int32 IndexInBoneChain = 0;
};

UCLASS(MinimalAPI)
class UDynamicWindSkeletalData : public UAssetUserData
{
	GENERATED_BODY()

public:
	/** When true, the SkeletalMesh object will be registered with the DynamicWind system. */
	UPROPERTY(EditAnywhere, Category = "Skeletal Data")
	bool bIsEnabled = false;

	/** If true, marks this object as ground cover, and won't attenuate wind based on bone height. */
	UPROPERTY(EditAnywhere, Category = "Skeletal Data")
	bool bIsGroundCover = false;

	/** Uniformly attenuates the influence of wind on trunk simulation groups. */
	UPROPERTY(EditAnywhere, Category = "Skeletal Data")
	float GustAttenuation = 0.0f;

	/** Bake: include Nanite assembly (foliage) geometry in the mass / inertia / drag analysis. When false,
	 *  only the base skeletal mesh is analyzed. Changing this re-bakes (mixed into the DDC key). Globally
	 *  overridden by the DynamicWind.Bake.IncludeAssemblyGeometry CVar. */
	UPROPERTY(EditAnywhere, Category = "Skeletal Data")
	bool bIncludeAssemblyGeometry = true;

	/** Resolves assembly-geometry inclusion for the bake: the DynamicWind.Bake.IncludeAssemblyGeometry CVar
	 *  forces the result when >= 0, otherwise the per-asset bIncludeAssemblyGeometry property is used. */
	bool ResolveIncludeAssemblyGeometry() const;

	/** Bake: bulk density used to derive wood mass from a bone's enclosed volume (kg/m^3). */
	UPROPERTY(EditAnywhere, Category = "Skeletal Data|Bake", meta=(ClampMin="1.0", UIMin="300.0", UIMax="1200.0"))
	float Density = 700.0f;

	/** Bake: leaf mass per unit surface area (kg/m^2). */
	UPROPERTY(EditAnywhere, Category = "Skeletal Data|Bake", meta=(ClampMin="0.001", UIMin="0.05", UIMax="1.0"))
	float LeafArealDensity = 0.6f;

	/** Per-mesh override: when true, MaxActiveInstances below is used instead of the
	 *  DynamicWind.MaxActiveInstances global default. */
	UPROPERTY(EditAnywhere, Category = "Skeletal Data")
	bool bOverrideMaxActiveInstances = false;

	/** Maximum simultaneously-active wind tracks for ISKMs of this skeletal mesh. Only
	 *  consulted when bOverrideMaxActiveInstances is true. Sized at first registration;
	 *  live changes do not resize existing GPU pools. */
	UPROPERTY(EditAnywhere, Category = "Skeletal Data", meta=(ClampMin="1", EditCondition="bOverrideMaxActiveInstances"))
	int32 MaxActiveInstances = 256;

	/** Per-mesh override: when true, MinActiveInstances below is used instead of the
	 *  DynamicWind.MinActiveInstances global default. */
	UPROPERTY(EditAnywhere, Category = "Skeletal Data")
	bool bOverrideMinActiveInstances = false;

	/** Initial (floor) number of committed wind tracks for ISKMs of this skeletal mesh: allocated up
	 *  front, then the pool grows on demand toward MaxActiveInstances. Only consulted when
	 *  bOverrideMinActiveInstances is true; clamped to MaxActiveInstances. */
	UPROPERTY(EditAnywhere, Category = "Skeletal Data", meta=(ClampMin="0", ClampMax="1024", EditCondition="bOverrideMinActiveInstances"))
	int32 MinActiveInstances = 0;

	UPROPERTY(EditAnywhere, Category = "Skeletal Data")
	TArray<FDynamicWindSimulationGroupData> SimulationGroups;
	
	UPROPERTY()
	TArray<FDynamicWindSimulationGroupBoneLookup> SimulationGroupBones;

	UPROPERTY()
	TMap<int32, FDynamicWindBoneChainData> BoneChains;

	UPROPERTY()
	TMap<int32, FDynamicWindExtraBoneData> ExtraBonesData;

	UPROPERTY()
	TArray<FDynamicWindMeshBoneData> MeshBoneData;

public:
	static DYNAMICWIND_API bool IsDirectionalTorsionEnabled();
	DYNAMICWIND_API int32 GetBoneSimulationGroupIndex(int32 BoneIndex) const;
	DYNAMICWIND_API float GetBoneInfluence(int32 BoneIndex) const;
	DYNAMICWIND_API bool IsTrunkBone(int32 BoneIndex) const;
	DYNAMICWIND_API float GetBoneChainLength(int32 BoneIndex) const;

	/** Normalized 0..1 position of the bone within its simulation-group chain. 0 at the chain anchor,
	 *  1 at the chain tip. Returns 0 for bones with no associated chain data. */
	DYNAMICWIND_API float GetBoneChainRatio(int32 BoneIndex) const;
	DYNAMICWIND_API void RecalculateSkeletalDataHash();
	uint64 GetSkeletalDataHash() const { return SkeletalDataHash; }

	/**
	 * Resolve the integrator-facing physics parameters for one bone.
	 *
	 * @param BoneIndex skeleton bone index
	 * @param TaperRatio normalized 0..1 position along the bone's chain (0 at the chain anchor,
	 *   1 at the chain tip). Caller chooses the source: trunk bones use Z height / SkeletonHeight;
	 *   branches use DistanceAlongChain / ChainTotalLength. Passing 0 collapses everything to Base.
	 */
	DYNAMICWIND_API FDynamicWindBonePhysicsParameters ResolveBonePhysicsParameters(int32 BoneIndex, float TaperRatio) const;

public:
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;
	virtual void BeginDestroy() override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
	virtual void BeginCacheForCookedPlatformData(const ITargetPlatform* TargetPlatform) override;
	virtual bool IsCachedCookedPlatformDataLoaded(const ITargetPlatform* TargetPlatform) override;
	virtual void ClearAllCachedCookedPlatformData() override;

	void RegenerateMeshBoneDataIfNeeded();
	FIoHash CreateDerivedDataKeyHash(const ITargetPlatform* TargetPlatform) const;
	FIoHash BeginCacheDerivedData(const ITargetPlatform* TargetPlatform, bool bForCook);
	bool PollCacheDerivedData(const FIoHash& KeyHash) const;
	bool PollCacheDerivedData() const;
	void EndCacheDerivedData(const FIoHash& KeyHash);
	void FinishCacheDerivedData();

	bool IsCompiling() const { return !CacheTasksByKeyHash.IsEmpty(); }
	bool IsAsyncTaskComplete() const;
	bool TryFinishOrRetry();
	bool TryCancelAsyncTasks();
	bool WaitForAsyncTasks(float TimeLimitSeconds);
#endif

private:
	uint64 SkeletalDataHash = 0ull;

	/** Hash of authoring state only; baked MeshBoneData is deliberately excluded. */
	uint64 AuthoringDataHash = 0ull;

	/** Hashes serialized state, optionally excluding the baked output array. */
	uint64 ComputeStateHash(bool bIncludeBakedData);

#if WITH_EDITOR
	/** Key hash for the running-platform-cached MeshBoneData. */
	FIoHash MeshBoneDataKeyHash;

	/** Per-target-platform cached MeshBoneData, used during cook. */
	TMap<FIoHash, TUniquePtr<TArray<FDynamicWindMeshBoneData>>> MeshBoneDataByPlatformKeyHash;

	/** In-flight cache tasks, keyed by their requested hash. */
	TMap<FIoHash, TPimplPtr<class FDynamicWindMeshBoneDataAsyncCacheTask>> CacheTasksByKeyHash;

	struct FAssemblyGatherAttempts
	{
		int32 Preview = 0;
		int32 Cook    = 0;
		int32&       For(bool bForCook)       { return bForCook ? Cook : Preview; }
		const int32& For(bool bForCook) const { return bForCook ? Cook : Preview; }
	};
	TMap<FIoHash, FAssemblyGatherAttempts> AssemblyGatherAttemptsByKey;
	static constexpr int32 MaxAssemblyGatherAttempts = 3;
	bool bPreviewBakePending = false;
	bool bMeshBoneDataAssemblyIncomplete = false;

	void DropTargetEntry(const FIoHash& KeyHash);

	friend class FDynamicWindMeshBoneDataAsyncCacheTask;
	friend class FDynamicWindMeshBoneDataCompilingManager;
#endif
};
