// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindSkeletalData.h"
#include "Serialization/MemoryHasher.h"
#include "Hash/xxhash.h"
#include "ComponentRecreateRenderStateContext.h"
#include "HAL/IConsoleManager.h"

#if WITH_EDITOR
#include "DynamicWindMeshBoneDataCompiler.h"
#include "DynamicWindMeshAnalyzer.h"
#include "Engine/SkeletalMesh.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/App.h"
#endif

// === Default authoring CVars ===
// These are global fallbacks for assets that do not override at the simulation-group level
// or via the trunk asset-level fields. Designers tune most assets via the asset itself; CVars
// exist for fleet-wide tuning during iteration.
//
// Each registers a recreate-render-state callback so editing the CVar at runtime invalidates
// every primitive's render state, forcing a re-registration that picks up the new defaults
// via WriteBoneDataForSkeleton.

static const FConsoleVariableDelegate GDefaultPhysicsCVarChanged =
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
	{
		FGlobalComponentRecreateRenderStateContext Context;
	});

static TAutoConsoleVariable<float> CVarDefaultBranchBaseFrequency(
	TEXT("DynamicWind.Default.Branch.BaseFrequency"), 2.0f,
	TEXT("Default branch flutter frequency at the chain anchor (Hz). Tapered to TipFrequency along the chain."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultBranchTipFrequency(
	TEXT("DynamicWind.Default.Branch.TipFrequency"), 2.0f,
	TEXT("Default branch flutter frequency at the chain tip (Hz). Set higher than BaseFrequency for whippier tips."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultBranchTipFalloffPower(
	TEXT("DynamicWind.Default.Branch.TipFalloffPower"), 0.2f,
	TEXT("Default power curve on every Base to Tip lerp (Frequency, SettlingTime, MaxBend) for branch groups. ")
	TEXT(">1 keeps base values longer along the chain; <1 transitions to tip values early. Default <1 because ")
	TEXT("branches don't have a rigid 'rooted base' the way trunks do -- they're attached to a moving trunk ")
	TEXT("and behave more uniformly tip-like along their length."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultBranchBaseSettlingTime(
	TEXT("DynamicWind.Default.Branch.BaseSettlingTime"), 0.8f,
	TEXT("Default seconds for branch chain anchor motion to decay to ~5% after impulse."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultBranchTipSettlingTime(
	TEXT("DynamicWind.Default.Branch.TipSettlingTime"), 0.8f,
	TEXT("Default seconds for branch chain tip motion to decay to ~5% after impulse."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultBranchBaseMaxBend(
	TEXT("DynamicWind.Default.Branch.BaseMaxBend"), 0.0f,
	TEXT("Default branch max bend angle at the chain anchor (radians)."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultBranchTipMaxBend(
	TEXT("DynamicWind.Default.Branch.TipMaxBend"), 0.40f,
	TEXT("Default branch max bend angle at the chain tip (radians)."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultBranchLengthFrequencyVariation(
	TEXT("DynamicWind.Default.Branch.LengthFrequencyVariation"), 0.5f,
	TEXT("Default branch length-driven frequency variation. 0=uniform, 1=high contrast."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultBranchInertiaScale(
	TEXT("DynamicWind.Default.Branch.InertiaScale"), 3.0f,
	TEXT("Default branch modal inertia scale."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultTrunkBaseFrequency(
	TEXT("DynamicWind.Default.Trunk.BaseFrequency"), 0.45f,
	TEXT("Default sway frequency at trunk base in Hz."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultTrunkTipFrequency(
	TEXT("DynamicWind.Default.Trunk.TipFrequency"), 1.5f,
	TEXT("Default sway frequency at trunk tip in Hz."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultTrunkTipFalloffPower(
	TEXT("DynamicWind.Default.Trunk.TipFalloffPower"), 2.0f,
	TEXT("Default power curve on trunk taper from base to tip."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultTrunkBaseSettlingTime(
	TEXT("DynamicWind.Default.Trunk.BaseSettlingTime"), 4.0f,
	TEXT("Default seconds for trunk base to decay to ~5% after impulse."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultTrunkTipSettlingTime(
	TEXT("DynamicWind.Default.Trunk.TipSettlingTime"), 2.0f,
	TEXT("Default seconds for trunk tip to decay to ~5% after impulse."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultTrunkBaseMaxBend(
	TEXT("DynamicWind.Default.Trunk.BaseMaxBend"), 0.0f,
	TEXT("Default trunk base max bend angle in radians."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultTrunkTipMaxBend(
	TEXT("DynamicWind.Default.Trunk.TipMaxBend"), 0.20f,
	TEXT("Default trunk tip max bend angle in radians."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultTrunkInertiaScale(
	TEXT("DynamicWind.Default.Trunk.InertiaScale"), 10.0f,
	TEXT("Default trunk modal inertia scale."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<float> CVarDefaultFlutterFrequency(
	TEXT("DynamicWind.Default.Flutter.Frequency"), 1.0f,
	TEXT("Default flutter frequency as a MULTIPLE of each bone's natural frequency, used when a ")
	TEXT("simulation group doesn't override FlutterFrequency. The always-on flutter oscillator resonates ")
	TEXT("at natural × this (climbing further with the wind-frequency ramp); shedding drives it there. ")
	TEXT(">1 = fast shimmer above sway, <1 = slower, =1 = sway rate."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

static TAutoConsoleVariable<int32> CVarDefaultHardBendClamp(
	TEXT("DynamicWind.Default.HardBendClamp"), 1,
	TEXT("Default per-bone hard bend clamp toggle when the simulation group's override is off. ")
	TEXT("Non-zero projects bend magnitude to MaxBendAngle every integration step."),
	GDefaultPhysicsCVarChanged, ECVF_Default);

int32 UDynamicWindSkeletalData::GetBoneSimulationGroupIndex(const int32 BoneIndex) const
{
	for (const auto& [SimulationGroupIndex, BoneIndices] : SimulationGroupBones)
	{
		if (BoneIndices.Contains(BoneIndex))
		{
			return SimulationGroupIndex;
		}
	}

	return INDEX_NONE;
}

float UDynamicWindSkeletalData::GetBoneInfluence(const int32 BoneIndex) const
{
	const FDynamicWindExtraBoneData* ExtraBoneData = ExtraBonesData.Find(BoneIndex);
	if (ExtraBoneData == nullptr)
	{
		return 0.0f;
	}
	
	const int32 SimulationGroupIndex = GetBoneSimulationGroupIndex(BoneIndex);
	if (!SimulationGroups.IsValidIndex(SimulationGroupIndex))
	{
		return 1.0f; // The user may have deleted this SimulationGroup
	}

	const FDynamicWindSimulationGroupData& SimulationGroup = SimulationGroups[SimulationGroupIndex];
	if (!SimulationGroup.bUseDualInfluence)
	{
		return SimulationGroup.Influence;
	}
	
	float InfluenceBlend = 0.0f;
	if (const FDynamicWindBoneChainData* BoneChain = BoneChains.Find(ExtraBoneData->BoneChainOriginBoneIndex))
	{		
		InfluenceBlend = BoneChain->NumBones > 1 ? ExtraBoneData->IndexInBoneChain / (BoneChain->NumBones - 1.0f) : 0.0f;

		// Formula for a bend toward zero: y = x ^ (1 / (1 - shift))
		// Shift is biased to prevent division by zero
		InfluenceBlend = FMath::Pow(InfluenceBlend, 1.0f / (1.0f - FMath::Min(SimulationGroup.ShiftTop, 0.99f)));
	}
	
	return FMath::Lerp(SimulationGroup.MinInfluence, SimulationGroup.MaxInfluence, InfluenceBlend);
}

bool UDynamicWindSkeletalData::IsTrunkBone(const int32 BoneIndex) const
{
	if (!ExtraBonesData.Contains(BoneIndex))
	{
		return false;
	}
	
	const int32 SimulationGroupIndex = GetBoneSimulationGroupIndex(BoneIndex);
	return SimulationGroups.IsValidIndex(SimulationGroupIndex) ? SimulationGroups[SimulationGroupIndex].bIsTrunkGroup : false;
}

float UDynamicWindSkeletalData::GetBoneChainLength(const int32 BoneIndex) const
{
	const FDynamicWindExtraBoneData* ExtraBoneData = ExtraBonesData.Find(BoneIndex);
	if (ExtraBoneData == nullptr)
	{
		return 0.0f;
	}

	if (const FDynamicWindBoneChainData* BoneChain = BoneChains.Find(ExtraBoneData->BoneChainOriginBoneIndex))
	{
		return BoneChain->ChainLength;
	}
	
	return 0.0f;
}

float UDynamicWindSkeletalData::GetBoneChainRatio(const int32 BoneIndex) const
{
	const FDynamicWindExtraBoneData* ExtraBoneData = ExtraBonesData.Find(BoneIndex);
	if (ExtraBoneData == nullptr)
	{
		return 0.0f;
	}

	if (const FDynamicWindBoneChainData* BoneChain = BoneChains.Find(ExtraBoneData->BoneChainOriginBoneIndex))
	{
		if (BoneChain->NumBones > 1)
		{
			return FMath::Clamp(ExtraBoneData->IndexInBoneChain / (BoneChain->NumBones - 1.0f), 0.0f, 1.0f);
		}
	}
	return 0.0f;
}

FDynamicWindBonePhysicsParameters UDynamicWindSkeletalData::ResolveBonePhysicsParameters(const int32 BoneIndex, const float TaperRatio) const
{
	FDynamicWindBonePhysicsParameters Out;

	const int32 GroupIndex = GetBoneSimulationGroupIndex(BoneIndex);
	const FDynamicWindSimulationGroupData* Group =
		SimulationGroups.IsValidIndex(GroupIndex) ? &SimulationGroups[GroupIndex] : nullptr;
	const bool bIsTrunk = Group && Group->bIsTrunkGroup;

	// CVar fallbacks differ for trunk vs branch — trunks slow and stiff, branches fast and flexible.
	const float DefaultBaseFrequency        = bIsTrunk ? CVarDefaultTrunkBaseFrequency.GetValueOnAnyThread()        : CVarDefaultBranchBaseFrequency.GetValueOnAnyThread();
	const float DefaultTipFrequency         = bIsTrunk ? CVarDefaultTrunkTipFrequency.GetValueOnAnyThread()         : CVarDefaultBranchTipFrequency.GetValueOnAnyThread();
	const float DefaultTipFalloffPower      = bIsTrunk ? CVarDefaultTrunkTipFalloffPower.GetValueOnAnyThread()      : CVarDefaultBranchTipFalloffPower.GetValueOnAnyThread();
	const float DefaultBaseSettlingTime     = bIsTrunk ? CVarDefaultTrunkBaseSettlingTime.GetValueOnAnyThread()     : CVarDefaultBranchBaseSettlingTime.GetValueOnAnyThread();
	const float DefaultTipSettlingTime      = bIsTrunk ? CVarDefaultTrunkTipSettlingTime.GetValueOnAnyThread()      : CVarDefaultBranchTipSettlingTime.GetValueOnAnyThread();
	const float DefaultBaseMaxBend          = bIsTrunk ? CVarDefaultTrunkBaseMaxBend.GetValueOnAnyThread()          : CVarDefaultBranchBaseMaxBend.GetValueOnAnyThread();
	const float DefaultTipMaxBend           = bIsTrunk ? CVarDefaultTrunkTipMaxBend.GetValueOnAnyThread()           : CVarDefaultBranchTipMaxBend.GetValueOnAnyThread();

	const float BaseFrequency    = (Group && Group->bOverrideBaseFrequency)    ? Group->BaseFrequency    : DefaultBaseFrequency;
	const float TipFrequency     = (Group && Group->bOverrideTipFrequency)     ? Group->TipFrequency     : DefaultTipFrequency;
	const float TipFalloffPower  = (Group && Group->bOverrideTipFalloffPower)  ? Group->TipFalloffPower  : DefaultTipFalloffPower;
	const float BaseSettlingTime = (Group && Group->bOverrideBaseSettlingTime) ? Group->BaseSettlingTime : DefaultBaseSettlingTime;
	const float TipSettlingTime  = (Group && Group->bOverrideTipSettlingTime)  ? Group->TipSettlingTime  : DefaultTipSettlingTime;
	const float BaseMaxBend      = (Group && Group->bOverrideBaseMaxBend)      ? Group->BaseMaxBend      : DefaultBaseMaxBend;
	const float TipMaxBend       = (Group && Group->bOverrideTipMaxBend)       ? Group->TipMaxBend       : DefaultTipMaxBend;

	const float ClampedRatio = FMath::Clamp(TaperRatio, 0.0f, 1.0f);
	const float CurveT = FMath::Pow(ClampedRatio, FMath::Max(TipFalloffPower, 0.0001f));

	Out.Frequency    = FMath::Lerp(BaseFrequency,    TipFrequency,    CurveT);
	Out.SettlingTime = FMath::Lerp(BaseSettlingTime, TipSettlingTime, CurveT);
	Out.MaxBend      = FMath::Lerp(BaseMaxBend,      TipMaxBend,      CurveT);

	// LengthFrequencyVariation only applies to branches — trunk modal sway is slow and uniform.
	Out.LengthFrequencyVariation = bIsTrunk ? 0.0f
		: ((Group && Group->bOverrideLengthFrequencyVariation) ? Group->LengthFrequencyVariation : CVarDefaultBranchLengthFrequencyVariation.GetValueOnAnyThread());

	Out.InertiaScale = bIsTrunk ? CVarDefaultTrunkInertiaScale.GetValueOnAnyThread() : CVarDefaultBranchInertiaScale.GetValueOnAnyThread();

	Out.FlutterFrequency = (Group && Group->bOverrideFlutterFrequency)
		? Group->FlutterFrequency
		: CVarDefaultFlutterFrequency.GetValueOnAnyThread();

	Out.bUseHardBendClamp = (Group && Group->bOverrideUseHardBendClamp)
		? Group->bUseHardBendClamp
		: (CVarDefaultHardBendClamp.GetValueOnAnyThread() != 0);

	Out.WindResponseScale = Group ? Group->WindResponseScale : 1.0f;

	return Out;
}

void UDynamicWindSkeletalData::Serialize(FArchive& Ar)
{
#if WITH_EDITOR
	if (const ITargetPlatform* CookTarget = (Ar.IsCooking() && Ar.IsSaving()) ? Ar.CookingTarget() : nullptr)
	{
		// MeshBoneData is the runtime-facing field, but during cook the authoritative per-platform baked
		// array lives in MeshBoneDataByPlatformKeyHash (cook bakes never alias the live field -- see the
		// bForCook path in BeginCacheDerivedData). Stage the target platform's array into the field so that
		// BOTH the reference-harvesting pass and the save pass serialize the identical, finalized data.
		const FIoHash KeyHash = CreateDerivedDataKeyHash(CookTarget);

		TArray<FDynamicWindMeshBoneData> PreviewMeshBoneData = MoveTemp(MeshBoneData);
		if (const TUniquePtr<TArray<FDynamicWindMeshBoneData>>* Found = MeshBoneDataByPlatformKeyHash.Find(KeyHash))
		{
			MeshBoneData = **Found;
		}
		else
		{
			ensureMsgf(KeyHash.IsZero(),
				TEXT("DynamicWind: no baked MeshBoneData cached for '%s' when cooking '%s'; cooking empty bone data."),
				*GetPathName(), *CookTarget->PlatformName());
			MeshBoneData.Reset();
		}

		Super::Serialize(Ar);

		MeshBoneData = MoveTemp(PreviewMeshBoneData);
		return;
	}
#endif

	Super::Serialize(Ar);
}

void UDynamicWindSkeletalData::RecalculateSkeletalDataHash()
{
	TMemoryHasher<FXxHash64Builder, FXxHash64> Ar;
	Ar.SetIsPersistent(true);
	
	Serialize(Ar);
		
	SkeletalDataHash = Ar.Finalize().Hash;
}

void UDynamicWindSkeletalData::PostLoad()
{
	Super::PostLoad();
	RecalculateSkeletalDataHash();

#if WITH_EDITOR
	if (FApp::CanEverRender() && bIsEnabled)
	{
		RegenerateMeshBoneDataIfNeeded();
	}
#endif
}

void UDynamicWindSkeletalData::BeginDestroy()
{
	Super::BeginDestroy();
}

#if WITH_EDITOR

void UDynamicWindSkeletalData::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);
	RecalculateSkeletalDataHash();
	RegenerateMeshBoneDataIfNeeded();
}

void UDynamicWindSkeletalData::RegenerateMeshBoneDataIfNeeded()
{
	if (!bIsEnabled)
	{
		// Drop any in-flight cache tasks; they were keyed against the previous-enabled state.
		TryCancelAsyncTasks();
		FinishCacheDerivedData();

		// Clear the deferred-preview flag too, otherwise a later TryFinishOrRetry tick
		// (the asset stays registered with the compiling manager) would see it still set
		// and re-bake data for an asset the user just disabled.
		bPreviewBakePending = false;

		MeshBoneData.Reset();
		MeshBoneDataKeyHash = FIoHash();
		MeshBoneDataByPlatformKeyHash.Empty();
		return;
	}

	ITargetPlatformManagerModule* TPMModule = GetTargetPlatformManager();
	const ITargetPlatform* RunningPlatform = TPMModule ? TPMModule->GetRunningTargetPlatform() : nullptr;
	if (!RunningPlatform)
	{
		return;
	}

	BeginCacheDerivedData(RunningPlatform, /*bForCook*/ false);
}

void UDynamicWindSkeletalData::BeginCacheForCookedPlatformData(const ITargetPlatform* TargetPlatform)
{
	Super::BeginCacheForCookedPlatformData(TargetPlatform);

	// Drain any in-flight running-platform preview bake (the only writer of the live MeshBoneData field)
	// on the game thread, where the compiling manager also touches the task maps. This guarantees that by
	// the time the cook save's Serialize() swaps MeshBoneData, no worker thread is writing it -- and keeps
	// task-map mutation off the (potentially worker-thread) save path.
	EndCacheDerivedData(MeshBoneDataKeyHash);

	BeginCacheDerivedData(TargetPlatform, /*bForCook*/ true);
}

bool UDynamicWindSkeletalData::IsCachedCookedPlatformDataLoaded(const ITargetPlatform* TargetPlatform)
{
	const FIoHash KeyHash = CreateDerivedDataKeyHash(TargetPlatform);
	if (KeyHash.IsZero())
	{
		return true;
	}

	// If neither a finished bake nor an in-flight task exists for this platform, (re)start it. The initial
	// BeginCacheForCookedPlatformData may have bailed because the outer mesh's build wasn't ready yet (cook
	// requests register no listener). The cooker polls this function until it returns true, so we re-attempt
	// the bake here. Reporting false until the bake actually lands also closes the previous premature-"loaded"
	// hole (no task => PollCacheDerivedData returns true) that let the save serialize empty MeshBoneData.
	if (!MeshBoneDataByPlatformKeyHash.Contains(KeyHash) && !CacheTasksByKeyHash.Contains(KeyHash))
	{
		BeginCacheDerivedData(TargetPlatform, /*bForCook*/ true);
		return false;
	}

	// If an in-flight task completed but was aborted because the outer mesh was
	// compiling when the worker ran, drop its empty entry and signal "not loaded"
	// so the cooker re-drives the bake on the next poll.
	if (const TPimplPtr<FDynamicWindMeshBoneDataAsyncCacheTask>* Task = CacheTasksByKeyHash.Find(KeyHash))
	{
		if ((*Task)->Poll() && (*Task)->WasAbortedWhileCompiling())
		{
			MeshBoneDataByPlatformKeyHash.Remove(KeyHash);
			EndCacheDerivedData(KeyHash);
			return false;
		}
	}

	if (PollCacheDerivedData(KeyHash))
	{
		EndCacheDerivedData(KeyHash);
		return true;
	}

	return false;
}

void UDynamicWindSkeletalData::ClearAllCachedCookedPlatformData()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UDynamicWindSkeletalData::ClearAllCachedCookedPlatformData);

	if (!TryCancelAsyncTasks())
	{
		FinishCacheDerivedData();
	}

	// All tasks should be drained by this point. If any are still running, deleting them would crash.
	check(CacheTasksByKeyHash.IsEmpty());

	MeshBoneDataByPlatformKeyHash.Empty();
	Super::ClearAllCachedCookedPlatformData();
}

FIoHash UDynamicWindSkeletalData::CreateDerivedDataKeyHash(const ITargetPlatform* TargetPlatform) const
{
	const USkeletalMesh* OuterMesh = Cast<USkeletalMesh>(GetOuter());
	if (!OuterMesh)
	{
		return FIoHash();
	}

	FMemoryHasherBlake3 Writer;

	// Bump this GUID whenever the analyzer's logic or the FDynamicWindMeshBoneData layout changes.
	FGuid AnalyzerVersion(0x9B2E4471, 0x6D5A12C0, 0x3F88E9A7, 0xC014B6D3);
	Writer << AnalyzerVersion;

	FString AssetHash = const_cast<USkeletalMesh*>(OuterMesh)->BuildDerivedDataKey(TargetPlatform);
	Writer << AssetHash;

	// Settings hash. Per-asset settings would feed in here; for now defaults are global.
	UE::DynamicWind::FMeshAnalyzerSettings DefaultSettings;
	float Density = DefaultSettings.Density;
	float MinDominantWeight = DefaultSettings.MinDominantWeight;
	float LeafThicknessFallback = DefaultSettings.LeafThicknessFallback;
	float SurfaceToProjectedAreaScale = DefaultSettings.SurfaceToProjectedAreaScale;
	Writer << Density;
	Writer << MinDominantWeight;
	Writer << LeafThicknessFallback;
	Writer << SurfaceToProjectedAreaScale;
	bool   GroundCover     = bIsGroundCover;
	float  GustAttenCopy   = GustAttenuation;
	uint64 SkelDataHashCopy = SkeletalDataHash;
	Writer << GroundCover;
	Writer << GustAttenCopy;
	Writer << SkelDataHashCopy;

	return Writer.Finalize();
}

FIoHash UDynamicWindSkeletalData::BeginCacheDerivedData(const ITargetPlatform* TargetPlatform, bool bForCook)
{
	USkeletalMesh* OuterMesh = Cast<USkeletalMesh>(GetOuter());
	if (!OuterMesh)
	{
		return FIoHash();
	}

	// BuildDerivedDataKey requires the mesh's build to be complete (Nanite refs cached).
	// If not ready, register a one-shot listener for OnPostMeshCached and bail — the
	// listener will re-call us once the mesh build finishes.
	if (!OuterMesh->HasCachedNaniteAssemblyReferences() || OuterMesh->IsCompiling())
	{
		// Preview requests register with the compiling manager, which retries the
		// bake on every tick via TryFinishOrRetry until the mesh is done building.
		// Cook requests re-drive through IsCachedCookedPlatformDataLoaded polling.
		if (!bForCook && !bPreviewBakePending)
		{
			bPreviewBakePending = true;
			FDynamicWindMeshBoneDataCompilingManager::Get().AddSkeletalData(this);
		}
		return FIoHash();
	}

	// Mesh is ready.  A preview-bake pending flag from a prior deferral
	// is now moot -- we'll create a task below (or return early if the
	// data is already cached).
	bPreviewBakePending = false;

	const FIoHash KeyHash = CreateDerivedDataKeyHash(TargetPlatform);
	if (KeyHash.IsZero())
	{
		return KeyHash;
	}

	// Cook bakes always go into the per-platform map, even when cooking the running platform: the
	// MeshBoneData UPROPERTY is the editor/PIE preview field and must never be the async write target
	// during a cook save (that aliasing is what let reference-harvesting and save observe different data).
	// Serialize() installs the correct per-platform array from the map at cook time.
	const bool bUsePreviewField = TargetPlatform->IsRunningPlatform() && !bForCook;
	if (bUsePreviewField && MeshBoneDataKeyHash == KeyHash && MeshBoneData.Num() > 0)
	{
		return KeyHash;
	}

	if (!bUsePreviewField && MeshBoneDataByPlatformKeyHash.Contains(KeyHash))
	{
		return KeyHash;
	}

	if (CacheTasksByKeyHash.Contains(KeyHash))
	{
		return KeyHash;
	}

	TArray<FDynamicWindMeshBoneData>* TargetData = nullptr;
	if (bUsePreviewField)
	{
		MeshBoneDataKeyHash = KeyHash;
		MeshBoneData.Reset();
		TargetData = &MeshBoneData;
	}
	else
	{
		TargetData = MeshBoneDataByPlatformKeyHash.Emplace(KeyHash, MakeUnique<TArray<FDynamicWindMeshBoneData>>()).Get();
	}

	CacheTasksByKeyHash.Emplace(
		KeyHash,
		MakePimpl<FDynamicWindMeshBoneDataAsyncCacheTask>(KeyHash, TargetData, *this, TargetPlatform, bForCook));

	FDynamicWindMeshBoneDataCompilingManager::Get().AddSkeletalData(this);

	return KeyHash;
}

bool UDynamicWindSkeletalData::PollCacheDerivedData(const FIoHash& KeyHash) const
{
	if (KeyHash.IsZero())
	{
		return true;
	}

	if (const TPimplPtr<FDynamicWindMeshBoneDataAsyncCacheTask>* Task = CacheTasksByKeyHash.Find(KeyHash))
	{
		return (*Task)->Poll();
	}

	return true;
}

bool UDynamicWindSkeletalData::PollCacheDerivedData() const
{
	for (const TPair<FIoHash, TPimplPtr<FDynamicWindMeshBoneDataAsyncCacheTask>>& Pair : CacheTasksByKeyHash)
	{
		if (!Pair.Value->Poll())
		{
			return false;
		}
	}
	return true;
}

void UDynamicWindSkeletalData::EndCacheDerivedData(const FIoHash& KeyHash)
{
	if (KeyHash.IsZero())
	{
		return;
	}

	TPimplPtr<FDynamicWindMeshBoneDataAsyncCacheTask> Task;
	if (CacheTasksByKeyHash.RemoveAndCopyValue(KeyHash, Task))
	{
		Task->Wait();
	}
}

void UDynamicWindSkeletalData::DropTargetEntry(const FIoHash& KeyHash)
{
	if (KeyHash == MeshBoneDataKeyHash)
	{
		MeshBoneData.Reset();
		MeshBoneDataKeyHash = FIoHash();
	}
	MeshBoneDataByPlatformKeyHash.Remove(KeyHash);
}

bool UDynamicWindSkeletalData::TryFinishOrRetry()
{
	if (!IsAsyncTaskComplete())
	{
		return false;
	}

	USkeletalMesh* Outer = Cast<USkeletalMesh>(GetOuter());
	const bool bMeshReady = Outer && !Outer->IsCompiling()
	                        && Outer->HasCachedNaniteAssemblyReferences();

	// Drain completed tasks.  Aborted ones are collected for retry.
	struct FRetry { const ITargetPlatform* Platform; bool bForCook; };
	TArray<FRetry> Retries;
	for (auto It = CacheTasksByKeyHash.CreateIterator(); It; ++It)
	{
		FDynamicWindMeshBoneDataAsyncCacheTask& Task = *It->Value;
		if (Task.WasAbortedWhileCompiling())
		{
			Retries.Add({ Task.GetTargetPlatform(), Task.IsForCook() });
			DropTargetEntry(Task.GetKeyHash());
		}
		Task.Wait();
		It.RemoveCurrent();
	}

	// Deferred preview: start the first bake now that the mesh may be ready.
	// BeginCacheDerivedData clears bPreviewBakePending internally in the
	// "mesh ready" path (or re-sets it if the mesh re-compiles).
	if (bPreviewBakePending && bMeshReady)
	{
		if (ITargetPlatformManagerModule* TPMModule = GetTargetPlatformManager())
		{
			if (const ITargetPlatform* RunningPlatform = TPMModule->GetRunningTargetPlatform())
			{
				BeginCacheDerivedData(RunningPlatform, /*bForCook*/ false);
			}
		}
	}

	// Re-drive aborted bakes now that the mesh may be ready.
	for (const FRetry& R : Retries)
	{
		if (bMeshReady)
		{
			BeginCacheDerivedData(R.Platform, R.bForCook);
		}
		else if (!R.bForCook)
		{
			// Preview: stay pending for the next manager tick.
			bPreviewBakePending = true;
		}
		// Cook + still compiling: the cooker's poll re-drives.
	}

	// Keep the asset registered if either a deferred preview needs baking
	// (bPreviewBakePending set above) or new tasks were spawned.
	return !bPreviewBakePending && CacheTasksByKeyHash.IsEmpty();
}

void UDynamicWindSkeletalData::FinishCacheDerivedData()
{
	for (auto It = CacheTasksByKeyHash.CreateIterator(); It; ++It)
	{
		It->Value->Wait();
		It.RemoveCurrent();
	}
}

bool UDynamicWindSkeletalData::IsAsyncTaskComplete() const
{
	for (const TPair<FIoHash, TPimplPtr<FDynamicWindMeshBoneDataAsyncCacheTask>>& Pair : CacheTasksByKeyHash)
	{
		if (!Pair.Value->Poll())
		{
			return false;
		}
	}
	return true;
}

bool UDynamicWindSkeletalData::TryCancelAsyncTasks()
{
	const bool bHadCachedTaskForRunningPlatform = CacheTasksByKeyHash.Contains(MeshBoneDataKeyHash);

	for (auto It = CacheTasksByKeyHash.CreateIterator(); It; ++It)
	{
		if (It->Value->Poll())
		{
			It.RemoveCurrent();
		}
		else
		{
			It->Value->Cancel();
			if (It->Value->Poll())
			{
				It.RemoveCurrent();
			}
		}
	}

	if (bHadCachedTaskForRunningPlatform && !CacheTasksByKeyHash.Contains(MeshBoneDataKeyHash))
	{
		MeshBoneDataKeyHash = FIoHash();
	}

	return CacheTasksByKeyHash.IsEmpty();
}

bool UDynamicWindSkeletalData::WaitForAsyncTasks(float TimeLimitSeconds)
{
	const double StartTimeSeconds = FPlatformTime::Seconds();
	for (TPair<FIoHash, TPimplPtr<FDynamicWindMeshBoneDataAsyncCacheTask>>& Pair : CacheTasksByKeyHash)
	{
		const float TimeLimit = FMath::Max(0.0f, TimeLimitSeconds - static_cast<float>(FPlatformTime::Seconds() - StartTimeSeconds));
		if (!Pair.Value->WaitWithTimeout(TimeLimit))
		{
			return false;
		}
	}
	return true;
}

#endif // WITH_EDITOR