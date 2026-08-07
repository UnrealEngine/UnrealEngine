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
struct FDynamicWindMeshBoneData
{
	GENERATED_BODY()

	/** Mass of the bone's vertex cluster (kg). Density * wood volume + LeafArealDensity * leaf area,
	 *  floored to a thin-rod minimum. */
	UPROPERTY()
	float Mass = 0.0f;

	/** Inertia about the cluster's center of mass (kg*m^2). Parallel-axis is applied at runtime to shift to the parent joint. */
	UPROPERTY()
	float InertiaAboutCenterOfMass = 0.0f;

	/** Projected frontal area of the bone's vertex cluster (m^2): integrated surface area scaled by
	 *  SurfaceToProjectedAreaScale. Used as DragArea in the wind drag formula. */
	UPROPERTY()
	float DragArea = 0.0f;

	/** Bone length to its parent in component space (meters). */
	UPROPERTY()
	float LengthInMeters = 0.0f;

	/** Mass-weighted centroid of the cluster, relative to the bone's bind pose position (cm). */
	UPROPERTY()
	FVector3f CenterOfMassOffset = FVector3f::ZeroVector;

	/** Area-weighted centroid of the cluster, relative to the bone's bind pose position (cm). Used for force lever arm. */
	UPROPERTY()
	FVector3f CenterOfPressureOffset = FVector3f::ZeroVector;

	/** Aggregated subtree fields. Computed by the analyzer's compounding pass; include
	 *  this bone plus all descendants. The runtime provider resolves drag, CoP, and
	 *  inertia from these full-subtree fields for both trunk and branch bones. */
	UPROPERTY()
	float SubtreeMass = 0.0f;

	UPROPERTY()
	float SubtreeDragArea = 0.0f;

	/** Inertia of the subtree about its own (combined) center of mass (kg*m^2).
	 *  Runtime applies parallel-axis to shift to the parent joint at registration. */
	UPROPERTY()
	float SubtreeInertiaAboutCOM = 0.0f;

	/** Mass-weighted centroid of the subtree, relative to the bone's bind pose position (cm).
	 *  Force calculations that need the subtree's COM in component space add this to BindPosePosition. */
	UPROPERTY()
	FVector3f SubtreeCenterOfMassOffset = FVector3f::ZeroVector;

	/** Drag-area-weighted centroid of the subtree, relative to the bone's bind pose position
	 *  (cm). Force lever arm for trunk bones is taken from this point so that wind acts on
	 *  the actual crown center, not the trunk bone's bind position. */
	UPROPERTY()
	FVector3f SubtreeCenterOfPressureOffset = FVector3f::ZeroVector;

	/** Incremental subtree fields retained for bake diagnostics and analysis. The active
	 *  runtime provider uses the full subtree fields above for both trunk and branch bones;
	 *  these fields are not the provider's current drag/inertia source. */
	UPROPERTY()
	float IncrementalMass = 0.0f;

	UPROPERTY()
	float IncrementalDragArea = 0.0f;

	UPROPERTY()
	float IncrementalInertiaAboutJoint = 0.0f;

	UPROPERTY()
	FVector3f IncrementalCenterOfMassOffset = FVector3f::ZeroVector;

	UPROPERTY()
	FVector3f IncrementalCenterOfPressureOffset = FVector3f::ZeroVector;

	/** Effective oscillatory shedding coefficient for vortex-shedding-induced lateral
	 *  forcing. Coupled with DragArea (re-tuning one shifts effective amplitude of the other).
	 *  Not a strict aerodynamic constant — physically inspired tuning value. */
	UPROPERTY()
	float SheddingCoefficient = 0.3f;

	/** Arc length (meters) of the longest path passing through this bone, measured WITHIN the bone's own
	 *  simulation group -- accumulation stops at group boundaries, so a trunk bone's path does not
	 *  continue out along a branch. For a fork, each bone stores the longest path continuing through that
	 *  bone, so values need not be identical on every shorter sub-branch. */
	UPROPERTY()
	float LongestPathArcLength = 0.0f;

	UPROPERTY()
	float CrossSectionRadius = 0.0f;
};

FORCEINLINE FArchive& operator<<(FArchive& Ar, FDynamicWindMeshBoneData& B)
{
	Ar << B.Mass;
	Ar << B.InertiaAboutCenterOfMass;
	Ar << B.DragArea;
	Ar << B.LengthInMeters;
	Ar << B.CenterOfMassOffset;
	Ar << B.CenterOfPressureOffset;
	Ar << B.SubtreeMass;
	Ar << B.SubtreeDragArea;
	Ar << B.SubtreeInertiaAboutCOM;
	Ar << B.SubtreeCenterOfMassOffset;
	Ar << B.SubtreeCenterOfPressureOffset;
	Ar << B.IncrementalMass;
	Ar << B.IncrementalDragArea;
	Ar << B.IncrementalInertiaAboutJoint;
	Ar << B.IncrementalCenterOfMassOffset;
	Ar << B.IncrementalCenterOfPressureOffset;
	Ar << B.SheddingCoefficient;
	Ar << B.LongestPathArcLength;
	Ar << B.CrossSectionRadius;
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

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideBaseFrequency = false;

	/** Sway/flutter natural frequency at the chain anchor (Hz). */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideBaseFrequency", ClampMin="0.05", ClampMax="20.0"))
	float BaseFrequency = 2.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideTipFrequency = false;

	/** Sway/flutter natural frequency at the chain tip (Hz). Tip oscillates faster than anchor for whippy ends. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideTipFrequency", ClampMin="0.05", ClampMax="20.0"))
	float TipFrequency = 2.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideTipFalloffPower = false;

	/** Power curve on every Base → Tip lerp (Frequency, SettlingTime, MaxBend). >1 keeps base values longer
	 *  along the chain (rooted base, whippy tip); <1 transitions to tip values early. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideTipFalloffPower", ClampMin="0.1", ClampMax="5.0"))
	float TipFalloffPower = 1.5f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideBaseSettlingTime = false;

	/** Seconds for the chain anchor to decay to ~5% after impulse. Authoring both endpoints uses these
	 *  values as given; otherwise the length frequency ramp scales them. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideBaseSettlingTime", ClampMin="0.1", ClampMax="15.0"))
	float BaseSettlingTime = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideTipSettlingTime = false;

	/** Seconds for the chain tip to decay to ~5% after impulse. Authoring both endpoints uses these
	 *  values as given; otherwise the length frequency ramp scales them. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideTipSettlingTime", ClampMin="0.1", ClampMax="15.0"))
	float TipSettlingTime = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideBaseMaxBend = false;

	/** Total bend budget for this group's whole chain at its anchor, in radians end to end (1.57 = 90 deg).
	 *  Applies to trunk and branch groups alike. Divided per bone by the chain's arc length when runtime
	 *  bone data is written, so it is independent of chain length and bone count. 0 = rigid. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideBaseMaxBend", ClampMin="0.0", ClampMax="3.0"))
	float BaseMaxBend = 2.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideTipMaxBend = false;

	/** Same budget at the chain tip, in radians end to end. Tips can usually bend further than the anchor. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideTipMaxBend", ClampMin="0.0", ClampMax="3.0"))
	float TipMaxBend = 2.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideLengthFrequencyVariation = false;

	/** Exponent on frequency vs path length. 0 = no variation; >0 makes shorter structures sway faster.
	 *  Branches grade along the chain (path length varies per bone); trunks grade across assets by tree
	 *  height, since an unforked trunk's path length is near-constant along it. Ignored on a group that
	 *  overrides BOTH base and tip frequency, since a fully authored taper is used as-is. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideLengthFrequencyVariation", ClampMin="0.0", ClampMax="3.0"))
	float LengthFrequencyVariation = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideFlutterFrequency = false;

	/** Vortex-shedding flutter frequency for this group, as a multiple of each bone's natural
	 *  frequency. The flutter oscillator resonates at natural × this value (scaled further by
     *  the wind-frequency ramp); the shedding force drives it there. >1 gives fast shimmer above
     *  the slow sway, <1 is slower. Different foliage types can shimmer at different rates. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideFlutterFrequency", ClampMin="0.0", ClampMax="12.0", UIMin="1.0", UIMax="8.0", Delta="0.1"))
	float FlutterFrequency = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Physics", meta=(InlineEditConditionToggle))
	bool bOverrideUseHardBendClamp = false;

	/** When true, bend magnitude on bones in this group is projected to MaxBendAngle at
	 *  the end of every integration step. When false, only the penalty spring constrains
	 *  bend and transient overshoots past MaxBendAngle are possible. */
	UPROPERTY(EditAnywhere, Category = "Physics", meta=(EditCondition="bOverrideUseHardBendClamp"))
	bool bUseHardBendClamp = true;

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
	bool  bFrequencyAuthored = false;
	bool  bSettlingTimeAuthored = false;
};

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
	UPROPERTY(EditAnywhere, Category = "Skeletal Data", meta=(ClampMin="1", ClampMax="1024", EditCondition="bOverrideMaxActiveInstances"))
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
	int32 GetBoneSimulationGroupIndex(int32 BoneIndex) const;
	float GetBoneInfluence(int32 BoneIndex) const;
	bool IsTrunkBone(int32 BoneIndex) const;
	float GetBoneChainLength(int32 BoneIndex) const;

	/** Normalized 0..1 position of the bone within its simulation-group chain. 0 at the chain anchor,
	 *  1 at the chain tip. Returns 0 for bones with no associated chain data. */
	float GetBoneChainRatio(int32 BoneIndex) const;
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
	FDynamicWindBonePhysicsParameters ResolveBonePhysicsParameters(int32 BoneIndex, float TaperRatio) const;
	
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
