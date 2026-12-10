// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Perception/AIPerceptionSpatialRegistry.h"

#include "Algo/StableSort.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Math/VectorRegister.h"
#include "Misc/ScopeExit.h"
#include "Stats/Stats.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AIPerceptionSpatialRegistry)

using namespace AIPerceptionSpatial;

DEFINE_LOG_CATEGORY_STATIC(LogAIPerceptionSpatial, Log, All);

DECLARE_STATS_GROUP(TEXT("AIPerceptionSpatial"), STATGROUP_AIPerceptionSpatial, STATCAT_Advanced);
DECLARE_DWORD_COUNTER_STAT(TEXT("Emitters"), STAT_AIPS_Emitters, STATGROUP_AIPerceptionSpatial);
DECLARE_DWORD_COUNTER_STAT(TEXT("Pairs culled"), STAT_AIPS_PairsTested, STATGROUP_AIPerceptionSpatial);
DECLARE_DWORD_COUNTER_STAT(TEXT("Transitions"), STAT_AIPS_Transitions, STATGROUP_AIPerceptionSpatial);
DECLARE_CYCLE_STAT(TEXT("Sweep"), STAT_AIPS_Sweep, STATGROUP_AIPerceptionSpatial);
DECLARE_DWORD_COUNTER_STAT(TEXT("Detectors"), STAT_AIPS_Detectors, STATGROUP_AIPerceptionSpatial);
DECLARE_DWORD_COUNTER_STAT(TEXT("Detectors swept"), STAT_AIPS_SweptDetectors, STATGROUP_AIPerceptionSpatial);
DECLARE_DWORD_COUNTER_STAT(TEXT("Detectors settled"), STAT_AIPS_SettledDetectors, STATGROUP_AIPerceptionSpatial);
DECLARE_DWORD_COUNTER_STAT(TEXT("Detectors deferred"), STAT_AIPS_DeferredDetectors, STATGROUP_AIPerceptionSpatial);
DECLARE_DWORD_COUNTER_STAT(TEXT("Transitions deferred"), STAT_AIPS_DeferredTransitions, STATGROUP_AIPerceptionSpatial);
DECLARE_CYCLE_STAT(TEXT("Dispatch"), STAT_AIPS_Dispatch, STATGROUP_AIPerceptionSpatial);
DECLARE_DWORD_COUNTER_STAT(TEXT("Queries"), STAT_AIPS_Queries, STATGROUP_AIPerceptionSpatial);
DECLARE_DWORD_COUNTER_STAT(TEXT("Rows visited"), STAT_AIPS_RowsVisited, STATGROUP_AIPerceptionSpatial);
DECLARE_DWORD_COUNTER_STAT(TEXT("Detectors returned"), STAT_AIPS_DetectorsReturned, STATGROUP_AIPerceptionSpatial);
DECLARE_CYCLE_STAT(TEXT("Row refresh"), STAT_AIPS_Refresh, STATGROUP_AIPerceptionSpatial);
DECLARE_CYCLE_STAT(TEXT("Query"), STAT_AIPS_Query, STATGROUP_AIPerceptionSpatial);
DECLARE_CYCLE_STAT(TEXT("Tree build"), STAT_AIPS_TreeBuild, STATGROUP_AIPerceptionSpatial);
DECLARE_DWORD_COUNTER_STAT(TEXT("Tree builds"), STAT_AIPS_TreeBuilds, STATGROUP_AIPerceptionSpatial);
DECLARE_DWORD_COUNTER_STAT(TEXT("Tree overflow rows"), STAT_AIPS_TreeOverflow, STATGROUP_AIPerceptionSpatial);
DECLARE_CYCLE_STAT(TEXT("Tree overflow update"), STAT_AIPS_TreeOverflowUpdate, STATGROUP_AIPerceptionSpatial);
DECLARE_DWORD_COUNTER_STAT(TEXT("Tree queries"), STAT_AIPS_TreeQueries, STATGROUP_AIPerceptionSpatial);

namespace
{
	/** What a target belongs to, for the self-pair guards; the target itself when it stands for nothing. */
	FObjectKey ResolveOwner(const FPerceptionTarget& Target)
	{
		if (const IAIPerceptionSpatialRegionInterface* Region = Cast<IAIPerceptionSpatialRegionInterface>(Target.GetObject()))
		{
			const FObjectKey Owner = Region->GetPerceptionOwner();
			if (Owner != FObjectKey())
			{
				return Owner;
			}
		}
		return FObjectKey(Target.GetObject());
	}

	/** Rebuild cadence. */
	float GSpatialTreeRebuildInterval = 0.2f;
	FAutoConsoleVariableRef CVarSpatialTreeRebuildInterval(
		TEXT("AI.PerceptionSpatial.TreeRebuildInterval"),
		GSpatialTreeRebuildInterval,
		TEXT("Seconds between detector lookup tree rebuilds. 0 rebuilds every refresh."),
		ECVF_Default);

	/** Assumed max speed in cm/s, matching FAIDirectorTweakables::AgentEstimatedMaxSpeed; queries inflate by it times tree age. */
	float GSpatialTreeEstimatedMaxSpeed = 450.f;
	FAutoConsoleVariableRef CVarSpatialTreeEstimatedMaxSpeed(
		TEXT("AI.PerceptionSpatial.TreeEstimatedMaxSpeed"),
		GSpatialTreeEstimatedMaxSpeed,
		TEXT("Assumed max participant speed in cm/s, used to inflate tree queries against a stale tree."),
		ECVF_Default);

	int32 GSpatialTreeEnabled = 1;
	FAutoConsoleVariableRef CVarSpatialTreeEnabled(
		TEXT("AI.PerceptionSpatial.UseTree"),
		GSpatialTreeEnabled,
		TEXT("1 answers detector queries through the lookup tree, 0 scans every row. Both must select the same detectors."),
		ECVF_Default);

	/** Runs both paths on every query and reports any disagreement. */
	int32 GSpatialTreeParityCheck = 0;
	FAutoConsoleVariableRef CVarSpatialTreeParityCheck(
		TEXT("AI.PerceptionSpatial.TreeParityCheck"),
		GSpatialTreeParityCheck,
		TEXT("1 runs the tree and scan paths on every detector query and logs an error if they disagree. Diagnostic; costs both paths."),
		ECVF_Default);

	/** Row cap: TBVTree stores node payloads as int16, so it misbehaves past about 16k elements. */
	constexpr int32 GSpatialTreeMaxRows = 16000;

	/** Backs AI.PerceptionSpatial.SkipCleanRows. */
	int32 GSpatialSkipCleanRows = 1;
	FAutoConsoleVariableRef CVarSpatialSkipCleanRows(
		TEXT("AI.PerceptionSpatial.SkipCleanRows"),
		GSpatialSkipCleanRows,
		TEXT("If nonzero, a row whose region supplier stamps its inputs unchanged keeps its geometry from the last refresh."));

	/** Frames both rows of a pair must stay unchanged before their last containment result is reused; a new body can be missed for a frame (FORT-915695). */
	constexpr uint8 KeptFramesForVerdict = 3;

	/** Returns whether Row was unchanged for long enough before the sweep at SweptRefresh, and has not changed since. Its answers from that sweep still hold. */
	bool IsKeptSinceSweep(const FPerceptionSpatialRow& Row, uint64 SweptRefresh)
	{
		return Row.KeptFrames >= KeptFramesForVerdict && Row.ChangedRefresh + (KeptFramesForVerdict - 1) <= SweptRefresh;
	}

	/** Backs AI.PerceptionSpatial.KeepCleanVerdicts. */
	int32 GSpatialKeepCleanVerdicts = 1;
	FAutoConsoleVariableRef CVarSpatialKeepCleanVerdicts(
		TEXT("AI.PerceptionSpatial.KeepCleanVerdicts"),
		GSpatialKeepCleanVerdicts,
		TEXT("If nonzero, a detector and emitter whose rows have been kept for several frames keep the last sweep's containment verdict."));

	/** Backs AI.PerceptionSpatial.KeptParityCheck. */
	int32 GSpatialKeptParityCheck = 0;
	FAutoConsoleVariableRef CVarSpatialKeptParityCheck(
		TEXT("AI.PerceptionSpatial.KeptParityCheck"),
		GSpatialKeptParityCheck,
		TEXT("If nonzero, every row kept by SkipCleanRows is also fully resolved, and every kept verdict queried again; any difference is logged as an error and repaired."));

	/** Backs AI.PerceptionSpatial.SkipSettledDetectors. */
	int32 GSpatialSkipSettledDetectors = 1;
	FAutoConsoleVariableRef CVarSpatialSkipSettledDetectors(
		TEXT("AI.PerceptionSpatial.SkipSettledDetectors"),
		GSpatialSkipSettledDetectors,
		TEXT("If nonzero, a detector is not swept when its row has been kept since its last sweep and no emitter row that changed since its last check can enter or leave its overlap. It keeps the overlap that sweep found."));

	/** Backs AI.PerceptionSpatial.MaxChangedRowsPerSegment. */
	int32 GSpatialMaxChangedRowsPerSegment = 32;
	FAutoConsoleVariableRef CVarSpatialMaxChangedRowsPerSegment(
		TEXT("AI.PerceptionSpatial.MaxChangedRowsPerSegment"),
		GSpatialMaxChangedRowsPerSegment,
		TEXT("Most changed emitter rows an emitter class tracks one by one for SkipSettledDetectors. With more, any change in the class wakes every detector that matches it. 0 always wakes them."));

	/** Backs AI.PerceptionSpatial.SettledParityCheck. */
	int32 GSpatialSettledParityCheck = 0;
	FAutoConsoleVariableRef CVarSpatialSettledParityCheck(
		TEXT("AI.PerceptionSpatial.SettledParityCheck"),
		GSpatialSettledParityCheck,
		TEXT("If nonzero, a settled detector is swept anyway with no kept verdicts, and a result that differs from its kept overlap is logged as an error and repaired."));

	/** Backs AI.PerceptionSpatial.MaxSweepTimePerTick. */
	float GSpatialMaxSweepTimePerTickMs = 5.0f;
	FAutoConsoleVariableRef CVarSpatialMaxSweepTimePerTick(
		TEXT("AI.PerceptionSpatial.MaxSweepTimePerTick"),
		GSpatialMaxSweepTimePerTickMs,
		TEXT("Time in milliseconds the per-tick sweep may spend. Detectors not reached wait for the next tick, like AI sight's MaxTimeSlicePerTick. 0 means no time limit."));

	/** Backs AI.PerceptionSpatial.MaxDispatchTimePerTick. */
	float GSpatialMaxDispatchTimePerTickMs = 0.0f;
	FAutoConsoleVariableRef CVarSpatialMaxDispatchTimePerTick(
		TEXT("AI.PerceptionSpatial.MaxDispatchTimePerTick"),
		GSpatialMaxDispatchTimePerTickMs,
		TEXT("Time in milliseconds the per-tick dispatch may spend delivering transitions. The rest wait for the next tick. 0 delivers every transition on the tick it is found."));

	/** Backs AI.PerceptionSpatial.MinWorkPerTimeSliceCheck. */
	int32 GSpatialMinWorkPerTimeSliceCheck = 8;
	FAutoConsoleVariableRef CVarSpatialMinWorkPerTimeSliceCheck(
		TEXT("AI.PerceptionSpatial.MinWorkPerTimeSliceCheck"),
		GSpatialMinWorkPerTimeSliceCheck,
		TEXT("Number of detectors swept, or transitions delivered, between time limit checks. Every tick does at least this much work."));

	/** Resolve an emitter side-map location to its row, or null if the location does not name one. */
	const FPerceptionSpatialEmitterRow* FindEmitterRow(
		const TArray<FPerceptionSpatialEmitterSegment>& Segments,
		const FIntPoint& Loc)
	{
		if (!Segments.IsValidIndex(Loc.X) || !Segments[Loc.X].Rows.IsValidIndex(Loc.Y))
		{
			return nullptr;
		}
		return &Segments[Loc.X].Rows[Loc.Y];
	}

	/** Adds RowIndex to Segment's changed rows. Over the limit, the list is dropped until UpdateChangedRowsSince rebuilds it. */
	void AddChangedRow(FPerceptionSpatialEmitterSegment& Segment, int32 RowIndex)
	{
		if (!Segment.bChangedRowsComplete)
		{
			return;
		}
		if (Segment.ChangedRows.Num() >= GSpatialMaxChangedRowsPerSegment)
		{
			Segment.bChangedRowsComplete = false;
			Segment.ChangedRows.Reset();
			return;
		}
		Segment.ChangedRows.Add(RowIndex);
	}

	/** Lists every row of Segment whose LastUnsettledRefresh is at least Since. */
	void RebuildChangedRows(FPerceptionSpatialEmitterSegment& Segment, uint64 Since)
	{
		Segment.ChangedRows.Reset();
		Segment.ChangedRowsSince = Since;
		Segment.bChangedRowsComplete = GSpatialMaxChangedRowsPerSegment > 0;
		for (int32 RowIndex = 0; RowIndex < Segment.Rows.Num() && Segment.bChangedRowsComplete; ++RowIndex)
		{
			if (Segment.Rows[RowIndex].LastUnsettledRefresh >= Since)
			{
				AddChangedRow(Segment, RowIndex);
			}
		}
	}

	/** Returns whether the sweep's bounding box test, in either direction, lets Det and Row through to the exact test. */
	bool PassesCull(const FPerceptionSpatialDetectorRow& Det, const FPerceptionSpatialEmitterRow& Row)
	{
		// Same lane rules and comparisons as PackSegment and the SIMD cull in SweepAndDiff.
		const bool bRowResolved = !EnumHasAnyFlags(Row.Flags, ESenseRowFlags::Unresolved);
		const bool bRowCanContain = bRowResolved && (IsVolume(Row.Flags) || IsRadius(Row.Flags));
		const bool bDetCanContain = IsVolume(Det.Flags) || IsRadius(Det.Flags);

		const auto IsInside = [](const FVector3f& Point, const FVector3f& Min, const FVector3f& Max)
		{
			return Point.X >= Min.X && Point.X <= Max.X
				&& Point.Y >= Min.Y && Point.Y <= Max.Y
				&& Point.Z >= Min.Z && Point.Z <= Max.Z;
		};
		return (bDetCanContain && bRowResolved && IsInside(Row.Point, Det.AabbMin, Det.AabbMax))
			|| (bRowCanContain && IsInside(Det.Point, Row.AabbMin, Row.AabbMax));
	}


	/** The box the lookup tree holds for a row: its region, grown to include its own point. */
	FBox RowTreeBounds(const FPerceptionSpatialRow& Row)
	{
		return FBox(FVector(Row.AabbMin), FVector(Row.AabbMax)) + FVector(Row.Point);
	}
}

UAIPerceptionSpatialRegistry::FScopeResolver UAIPerceptionSpatialRegistry::ScopeResolver;
uint32 UAIPerceptionSpatialRegistry::ScopeResolverEpoch = 0;

template<> FBox TBVTree<FPerceptionSpatialTreeElement>::CalcElementBounds(const FPerceptionSpatialTreeElement& Element)
{
	return Element.Bounds;
}

void UAIPerceptionSpatialRegistry::SetScopeResolver(FScopeResolver InResolver)
{
	ScopeResolver = MoveTemp(InResolver);
	++ScopeResolverEpoch;
}

FObjectKey UAIPerceptionSpatialRegistry::ResolveScope(const UWorld* World, const UObject* Participant)
{
	if (ScopeResolver.IsBound())
	{
		return ScopeResolver.Execute(World, Participant);
	}
	// No resolver installed: one scope, so every row shares the null key and scope never excludes a pair.
	return FObjectKey();
}

bool UAIPerceptionSpatialRegistry::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	// Perception is a gameplay concern: only the play worlds carry a registry.
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UAIPerceptionSpatialRegistry::Deinitialize()
{
	DetectorRows.Empty();
	DetectorHandles.Empty();
	EmitterSegments.Empty();
	EmitterClassIds.Empty();
	EmitterRows.Empty();
	TotalEmitters = 0;
	LastTransitions.Empty();
	PendingTransitions.Empty();
	PendingTransitionsStart = 0;
	PendingTransitionKeys.Empty();
	CoarseWarnedTargets.Empty();
	DispatchRefusedDetectors.Empty();
	// Every dedup record goes with the world, or a later one in the same process reports nothing.
	bWarnedCoarseUnregistered = false;

	// The tree indexes rows by id, so it goes with them.
	DetectorTree.RecreateTree(TArray<FPerceptionSpatialTreeElement>());
	TreeOverflow.Empty();
	bTreeUsable = false;
	TimeSinceTreeBuild = 0.f;

	Super::Deinitialize();
}

TStatId UAIPerceptionSpatialRegistry::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UAIPerceptionSpatialRegistry, STATGROUP_Tickables);
}

bool UAIPerceptionSpatialRegistry::IsTickable() const
{
	// Emitters count too: an emitter-only world still needs fresh bounds for the pulse path.
	// Waiting transitions too: the next dispatch drops the ones whose participants are gone.
	return DetectorRows.Num() > 0 || TotalEmitters > 0 || PendingTransitions.Num() > 0;
}

void UAIPerceptionSpatialRegistry::Tick(float DeltaTime)
{
	// Aged before the refresh that may rebuild it, so a query's inflation measures from the build.
	TimeSinceTreeBuild += DeltaTime;
	RefreshAndSweepInternal(ESweepTimeLimit::PerTick);
}

void UAIPerceptionSpatialRegistry::RefreshAndSweep()
{
	RefreshAndSweepInternal(ESweepTimeLimit::None);
}

void UAIPerceptionSpatialRegistry::RefreshAndSweepInternal(ESweepTimeLimit TimeLimit)
{
	// Prune first, so nothing downstream - refresh, sweep or dispatch - can resolve a dead target.
	PruneDeadRows();
	RefreshRows();
	SweepAndDiff(TimeLimit);
	DispatchTransitions(TimeLimit);
}

void UAIPerceptionSpatialRegistry::CheckKeptRowParity(
	FPerceptionSpatialRow& Row,
	const FSenseRegion& Region,
	bool bResolved,
	const FObjectKey& Scope,
	const FObjectKey& Owner) const
{
	const bool bMatches = bResolved
		&& Row.Flags == MakeRowFlags(bResolved, Region)
		&& Row.Point == Region.Point
		&& Row.AabbMin == Region.AabbMin
		&& Row.AabbMax == Region.AabbMax
		&& Row.RegionRadius == Region.Radius
		&& Row.Scope == Scope
		&& Row.Owner == Owner;
	if (bMatches)
	{
		return;
	}

	UE_LOGF(LogAIPerceptionSpatial, Error,
		"KeptParityCheck: %ls kept geometry its stamp vouched for, but a full resolve differs (resolved %d, point "
		"%ls vs %ls, flags %d vs %d). A change reached this participant without changing its stamp.",
		*GetNameSafe(Row.Target.GetObject()), bResolved ? 1 : 0, *Row.Point.ToString(), *Region.Point.ToString(),
		static_cast<int32>(Row.Flags), static_cast<int32>(MakeRowFlags(bResolved, Region)));

	// Fix the row, so a run with the parity check behaves like a run without skipping.
	if (bResolved)
	{
		Row.Point = Region.Point;
		Row.AabbMin = Region.AabbMin;
		Row.AabbMax = Region.AabbMax;
		Row.RegionRadius = Region.Radius;
	}
	Row.Flags = MakeRowFlags(bResolved, Region);
	Row.Scope = Scope;
	Row.Owner = Owner;
	Row.bHasStamp = false;
	Row.KeptFrames = 0;
	Row.ChangedRefresh = RefreshCount;
}

bool UAIPerceptionSpatialRegistry::ComputeRegion(const FPerceptionTarget& Target, float Radius, FSenseRegion& OutRegion)
{
	OutRegion = FSenseRegion{};

	if (!Target.IsValid())
	{
		return false;
	}

	// Through the interface, so the registry stays clear of what the geometry is or who defines it.
	if (const IAIPerceptionSpatialRegionInterface* RegionSource = Cast<IAIPerceptionSpatialRegionInterface>(Target.GetObject()))
	{
		if (!RegionSource->GetSenseRegion(OutRegion))
		{
			return false;
		}

		// The coarse cull runs first, so bounds must cover the sphere. No supplier sets bRadius yet.
		if (OutRegion.bRadius)
		{
			// Unioned, not replaced: a region can be tighter on one axis and wider on another.
			const FVector3f Extent = FVector3f(FMath::Max(0.f, OutRegion.Radius));
			const FVector3f Required = OutRegion.Point - Extent;
			const FVector3f RequiredMax = OutRegion.Point + Extent;
			const bool bContainsSphere =
				OutRegion.AabbMin.X <= Required.X && OutRegion.AabbMin.Y <= Required.Y && OutRegion.AabbMin.Z <= Required.Z
				&& OutRegion.AabbMax.X >= RequiredMax.X && OutRegion.AabbMax.Y >= RequiredMax.Y && OutRegion.AabbMax.Z >= RequiredMax.Z;
			if (!ensureMsgf(bContainsSphere,
					TEXT("Perception: a radius region's bounds do not contain its own sphere, so the coarse "
						"cull would discard detections inside it. Growing them to cover it.")))
			{
				OutRegion.AabbMin = FVector3f::Min(OutRegion.AabbMin, Required);
				OutRegion.AabbMax = FVector3f::Max(OutRegion.AabbMax, RequiredMax);
			}

			// Two region kinds at once has no defined narrowphase, so the sphere is dropped.
			if (!ensureMsgf(!OutRegion.bVolume,
					TEXT("Perception: a region declared itself both a volume and a radius. Keeping the "
						"volume, since only its owner can test that shape.")))
			{
				OutRegion.bRadius = false;
				OutRegion.Radius = 0.f;
			}
		}
		return true;
	}

	// A sphere of the registered reach: GetPerceptionLocation resolves for actor and perceivable alike.
	if (Radius <= 0.f)
	{
		return false;
	}

	const FVector3f Location = FVector3f(Target.GetPerceptionLocation());
	const FVector3f Extent = FVector3f(Radius);

	OutRegion.Point = Location;
	OutRegion.AabbMin = Location - Extent;
	OutRegion.AabbMax = Location + Extent;
	OutRegion.Radius = Radius;
	OutRegion.bRadius = true;
	return true;
}

bool UAIPerceptionSpatialRegistry::RegisterDetector(const FPerceptionTarget& Target, UClass* EmitterType, float Radius, bool bSwept)
{
	if (!Target.IsValid() || !EmitterType)
	{
		return false;
	}

	// Already registered fails: one row to one handle, so neither can cancel what the other holds.
	const FPerceptionTargetId TargetId = Target.GetId();
	if (const int32* Existing = DetectorHandles.Find(TargetId))
	{
		// Ids are object indices and recycle, so the backing object has to agree.
		if (DetectorRows.IsValidIndex(*Existing)
			&& DetectorRows[*Existing].Target.IsBackedBy(Target.GetObject()))
		{
			return false;
		}
		// A dead participant's row on this index, retired now so this registration is not refused.
		RemoveDetectorRow(TargetId);
	}

	// Both call out of this module, so both run before any row exists for them to invalidate.
	FSenseRegion Region;
	const bool bResolved = ComputeRegion(Target, Radius, Region);
	const FObjectKey ResolvedScope = ResolveScope(GetWorld(), Target.GetObject());
	WarnIfPermanentlyInert(Target, Radius, TEXT("detector"));

	const int32 Handle = DetectorRows.AddDefaulted();
	DetectorHandles.Add(TargetId, Handle);

	FPerceptionSpatialDetectorRow& Row = DetectorRows[Handle];
	Row.Target = Target;
	Row.Radius = Radius;
	Row.EmitterType = EmitterType;
	Row.bSwept = bSwept;
	Row.MatchingSegments.Reset();
	for (const TPair<TWeakObjectPtr<UClass>, int32>& Interned : EmitterClassIds)
	{
		const UClass* InternedClass = Interned.Key.Get();
		if (InternedClass && InternedClass->IsChildOf(EmitterType))
		{
			Row.MatchingSegments.Add(Interned.Value);
		}
	}
	if (bResolved)
	{
		Row.Point = Region.Point;
		Row.AabbMin = Region.AabbMin;
		Row.AabbMax = Region.AabbMax;
		Row.RegionRadius = Region.Radius;
	}
	Row.Flags = MakeRowFlags(bResolved, Region);
	// Also set here, so a query before the first refresh still reaches the region's true shape.
	Row.RegionSource = Cast<IAIPerceptionSpatialRegionInterface>(Target.GetObject());

	Row.Scope = ResolvedScope;
	Row.Owner = ResolveOwner(Target);

	// In overflow from the start: the tree cannot hold this row until the next rebuild.
	TreeOverflow.Add(TargetId);
	return true;
}

bool UAIPerceptionSpatialRegistry::RegisterDetector(AActor* Detector, UClass* EmitterType, float Radius, bool bSwept)
{
	return IsValid(Detector) && RegisterDetector(FPerceptionTarget::Make(Detector), EmitterType, Radius, bSwept);
}

bool UAIPerceptionSpatialRegistry::RegisterDetector(TNotNull<IAIPerceivableInterface*> Detector, UClass* EmitterType, float Radius, bool bSwept)
{
	return RegisterDetector(FPerceptionTarget::Make(Detector), EmitterType, Radius, bSwept);
}

void UAIPerceptionSpatialRegistry::UnregisterDetector(const FPerceptionTarget& Target)
{
	const FPerceptionTargetId TargetId = Target.GetId();

	// Recycled-id guard: a dead participant's handle must not take down a live row on its index.
	if (const int32* Handle = DetectorHandles.Find(TargetId))
	{
		if (!DetectorRows.IsValidIndex(*Handle)
			|| !DetectorRows[*Handle].Target.IsBackedBy(Target.GetObject()))
		{
			return;
		}
	}

	RemoveDetectorRow(TargetId);
}

void UAIPerceptionSpatialRegistry::UnregisterDetector(AActor* Detector)
{
	if (Detector)
	{
		UnregisterDetector(FPerceptionTarget::Make(Detector));
	}
}

void UAIPerceptionSpatialRegistry::UnregisterDetector(TNotNull<IAIPerceivableInterface*> Detector)
{
	// Through the target overload, so this shares its recycled-id guard rather than needing its own copy.
	UnregisterDetector(FPerceptionTarget::Make(Detector));
}

void UAIPerceptionSpatialRegistry::RemoveDetectorRow(const FPerceptionTargetId& TargetId)
{
	const int32* FoundHandle = DetectorHandles.Find(TargetId);
	if (!FoundHandle)
	{
		return;
	}
	const int32 Handle = *FoundHandle;
	if (!ensureMsgf(DetectorRows.IsValidIndex(Handle),
		TEXT("Perception: detector side-map points at invalid row %d (DetectorRows.Num()=%d); "
			"skipping unregister to avoid an out-of-bounds access."),
		Handle, DetectorRows.Num()))
	{
		return;
	}

	const int32 LastIndex = DetectorRows.Num() - 1;
	if (Handle != LastIndex)
	{
		DetectorRows[Handle] = MoveTemp(DetectorRows[LastIndex]);
		DetectorHandles[DetectorRows[Handle].Target.GetId()] = Handle;
	}
	DetectorRows.Pop(EAllowShrinking::No);

	DetectorHandles.Remove(TargetId);
	// Both sets key on a recycling id, so a later participant must not inherit this one's state.
	CoarseWarnedTargets.Remove(TargetId);
	DispatchRefusedDetectors.Remove(TargetId);
}

void UAIPerceptionSpatialRegistry::PruneDeadRows()
{
	// Collect first, mutate second: RemoveDetectorRow swap-removes, so iteration is not stable.
	TArray<FPerceptionTargetId> Dead;
	for (const FPerceptionSpatialDetectorRow& Row : DetectorRows)
	{
		if (!Row.Target.IsValid())
		{
			Dead.Add(Row.Target.GetId());
		}
		// A live detector holds its own emitter type, so a stale one with its owner still alive is an engine bug.
		ensureMsgf(!Row.EmitterType.IsStale() || !Row.Owner.ResolveObjectPtr(),
			TEXT("Perception: detector %s outlived its emitter type and can no longer match any emitter."),
			*GetNameSafe(Row.Owner.ResolveObjectPtr()));
	}
	for (const FPerceptionTargetId& TargetId : Dead)
	{
		RemoveDetectorRow(TargetId);
	}

	// A pruned emitter has no live object to deliver the end it owes, so those detections drop.
	Dead.Reset();
	for (const FPerceptionSpatialEmitterSegment& Segment : EmitterSegments)
	{
		for (const FPerceptionSpatialEmitterRow& Row : Segment.Rows)
		{
			if (!Row.Target.IsValid())
			{
				Dead.Add(Row.Target.GetId());
			}
		}
	}
	if (Dead.Num() > 0)
	{
		TArray<FPerceptionTarget> DiscardedOwedEnd;
		for (const FPerceptionTargetId& TargetId : Dead)
		{
			RemoveEmitterRow(TargetId, DiscardedOwedEnd);
		}

		// Only when something was lost: an emitter owing nobody an end is ordinary lifetime.
		if (DiscardedOwedEnd.Num() > 0)
		{
			UE_LOGF(LogAIPerceptionSpatial, Warning,
				"Pruned %d emitter row(s) whose target was destroyed without unregistering, dropping %d "
				"open detection(s) they owed an end.",
				Dead.Num(), DiscardedOwedEnd.Num());
		}
	}

	RetireDeadEmitterClasses();
}

void UAIPerceptionSpatialRegistry::RetireDeadEmitterClasses()
{
	TArray<int32> Retired;
	for (auto It = EmitterClassIds.CreateIterator(); It; ++It)
	{
		if (It.Key().IsStale())
		{
			Retired.Add(It.Value());
			It.RemoveCurrent();
		}
	}
	if (Retired.Num() == 0)
	{
		return;
	}

	TArray<FPerceptionTargetId> Orphaned;
	for (const int32 SegmentId : Retired)
	{
		if (EmitterSegments.IsValidIndex(SegmentId))
		{
			for (const FPerceptionSpatialEmitterRow& Row : EmitterSegments[SegmentId].Rows)
			{
				Orphaned.Add(Row.Target.GetId());
			}
		}
	}
	if (Orphaned.Num() > 0)
	{
		TArray<FPerceptionTarget> DiscardedOwedEnd;
		for (const FPerceptionTargetId& TargetId : Orphaned)
		{
			RemoveEmitterRow(TargetId, DiscardedOwedEnd);
		}
		UE_LOGF(LogAIPerceptionSpatial, Warning,
			"Retired %d emitter row(s) filed under an emitter class that unloaded, dropping %d "
			"open detection(s) they owed an end.",
			Orphaned.Num(), DiscardedOwedEnd.Num());
	}

	for (FPerceptionSpatialDetectorRow& Det : DetectorRows)
	{
		if (Det.MatchingSegments.RemoveAll([&Retired](int32 SegmentId) { return Retired.Contains(SegmentId); }) > 0)
		{
			// The settled check cannot see the retired segment, which lost rows. Force a sweep.
			Det.bForceSweep = true;
		}
	}

	// A retired segment's id is never reused, so its cull data is not needed again.
	for (const int32 SegmentId : Retired)
	{
		if (EmitterSegments.IsValidIndex(SegmentId))
		{
			EmitterSegments[SegmentId].CullBlocks.Empty();
			EmitterSegments[SegmentId].ResolvedRows = 0;
		}
	}
}

void UAIPerceptionSpatialRegistry::RefreshRows()
{
	SCOPE_CYCLE_COUNTER(STAT_AIPS_Refresh);
	// Per refresh, not accumulated: the gap to "Detectors swept" is the query-only population.
	SET_DWORD_STAT(STAT_AIPS_Detectors, DetectorRows.Num());
	SET_DWORD_STAT(STAT_AIPS_Emitters, TotalEmitters);

	const UWorld* World = GetWorld();

	// Resolve every row first, then write back: both calls leave this module and can move the arrays.
	struct FResolved
	{
		FSenseRegion Region;
		FObjectKey Scope;
		FObjectKey Owner;
		IAIPerceptionSpatialRegionInterface* RegionSource = nullptr;
		bool bResolved = false;
	};

	auto Resolve = [World](const FPerceptionTarget& Target, float Radius)
	{
		FResolved Out;
		Out.bResolved = ComputeRegion(Target, Radius, Out.Region);
		// Re-resolved every refresh: nothing signals a re-parent.
		Out.Scope = ResolveScope(World, Target.GetObject());
		// Re-resolved for the same reason as Scope: a proxy's subject can change under it.
		Out.Owner = ResolveOwner(Target);
		// Cached so the pairwise pass pays no weak resolve or cast per pair. Dead after a dispatch.
		Out.RegionSource = Cast<IAIPerceptionSpatialRegionInterface>(Target.GetObject());
		return Out;
	};

	// A new resolver makes every stamp out of date, because none of them knew about it.
	const bool bResolverChanged = RefreshedScopeResolverEpoch != ScopeResolverEpoch;
	RefreshedScopeResolverEpoch = ScopeResolverEpoch;

	const bool bFirstRefreshThisFrame = LastRefreshFrame != GFrameCounter;
	LastRefreshFrame = GFrameCounter;
	if (bFirstRefreshThisFrame)
	{
		++RefreshCount;
	}

	// Read the stamp before computing the region, because reading the stamp updates the transform the region uses.
	auto ReadStamp = [](const IAIPerceptionSpatialRegionInterface* RegionSource, FSenseRegionStamp& OutStamp)
	{
		return GSpatialSkipCleanRows != 0 && RegionSource && RegionSource->GetSenseRegionStamp(OutStamp);
	};

	auto IsClean = [bResolverChanged](const FPerceptionSpatialRow& Row, bool bStamped, const FSenseRegionStamp& Stamp)
	{
		return bStamped && !bResolverChanged && Row.bHasStamp && Row.LastStamp == Stamp
			&& !EnumHasAnyFlags(Row.Flags, ESenseRowFlags::Unresolved);
	};

	auto Apply = [](FPerceptionSpatialRow& Row, const FResolved& In)
	{
		if (In.bResolved)
		{
			Row.Point = In.Region.Point;
			Row.AabbMin = In.Region.AabbMin;
			Row.AabbMax = In.Region.AabbMax;
			Row.RegionRadius = In.Region.Radius;
		}
		// Recomputed from the fresh region, so no bit describing the previous one survives.
		Row.Flags = MakeRowFlags(In.bResolved, In.Region);
		Row.Scope = In.Scope;
		Row.Owner = In.Owner;
		Row.RegionSource = In.RegionSource;
	};

	// Used for detector and emitter rows: keep an unchanged row, or recompute it and save its stamp.
	auto RefreshRow = [&](FPerceptionSpatialRow& CurrentRow, auto&& FindRowAgain)
	{
		const FPerceptionTarget Target = CurrentRow.Target;
		const float Radius = CurrentRow.Radius;

		// The pointer from the last refresh is safe again here: the prune that runs first removed every row whose target was destroyed.
		IAIPerceptionSpatialRegionInterface* RegionSource = CurrentRow.RegionSource
			? CurrentRow.RegionSource
			: Cast<IAIPerceptionSpatialRegionInterface>(Target.GetObject());

		FSenseRegionStamp Stamp;
		const bool bStamped = ReadStamp(RegionSource, Stamp);
		if (IsClean(CurrentRow, bStamped, Stamp))
		{
			if (bFirstRefreshThisFrame)
			{
				CurrentRow.KeptFrames = static_cast<uint8>(FMath::Min(CurrentRow.KeptFrames + 1, 255));
			}
			CurrentRow.RegionSource = RegionSource;
			if (GSpatialKeptParityCheck == 0)
			{
				return;
			}
			const FResolved Resolved = Resolve(Target, Radius);
			if (FPerceptionSpatialRow* Row = FindRowAgain(Target))
			{
				CheckKeptRowParity(*Row, Resolved.Region, Resolved.bResolved, Resolved.Scope, Resolved.Owner);
			}
			return;
		}

		CurrentRow.KeptFrames = 0;
		CurrentRow.ChangedRefresh = RefreshCount;
		const FResolved Resolved = Resolve(Target, Radius);

		// Find the row again by its target, not its old index: a callback may have swap-removed another row into that index.
		if (FPerceptionSpatialRow* Row = FindRowAgain(Target))
		{
			Apply(*Row, Resolved);
			Row->LastStamp = Stamp;
			Row->bHasStamp = bStamped && Resolved.bResolved;
			Row->KeptFrames = 0;
			Row->ChangedRefresh = RefreshCount;
		}
	};

	// Loop by index and copy the target out, so a callback that grows the array does not leave a dangling reference.
	for (int32 SegmentIndex = 0; SegmentIndex < EmitterSegments.Num(); ++SegmentIndex)
	{
		for (int32 RowIndex = 0; RowIndex < EmitterSegments[SegmentIndex].Rows.Num(); ++RowIndex)
		{
			const FPerceptionTargetId TargetId = EmitterSegments[SegmentIndex].Rows[RowIndex].Target.GetId();
			RefreshRow(EmitterSegments[SegmentIndex].Rows[RowIndex],
				[this](const FPerceptionTarget& Target) -> FPerceptionSpatialRow* { return FindEmitterRowMutable(Target); });

			// A callback can swap-remove another row and move this one. Find this row again by its target.
			FPerceptionSpatialEmitterSegment& Segment = EmitterSegments[SegmentIndex];
			int32 CurrentIndex = RowIndex;
			if (!Segment.Rows.IsValidIndex(CurrentIndex) || Segment.Rows[CurrentIndex].Target.GetId() != TargetId)
			{
				const FIntPoint* Location = EmitterRows.Find(TargetId);
				CurrentIndex = Location && Location->X == SegmentIndex ? Location->Y : INDEX_NONE;
			}

			// A row not kept long enough can still give a different answer. A new body can be missed for a frame.
			if (Segment.Rows.IsValidIndex(CurrentIndex) && Segment.Rows[CurrentIndex].KeptFrames < KeptFramesForVerdict)
			{
				Segment.LastUnsettledRefresh = RefreshCount;
				FPerceptionSpatialEmitterRow& Row = Segment.Rows[CurrentIndex];
				const bool bWasListed = Row.LastUnsettledRefresh >= Segment.ChangedRowsSince;
				Row.LastUnsettledRefresh = RefreshCount;
				if (!bWasListed && RefreshCount >= Segment.ChangedRowsSince)
				{
					AddChangedRow(Segment, CurrentIndex);
				}
			}
		}
	}
	for (int32 RowIndex = 0; RowIndex < DetectorRows.Num(); ++RowIndex)
	{
		RefreshRow(DetectorRows[RowIndex],
			[this](const FPerceptionTarget& Target) -> FPerceptionSpatialRow* { return FindDetectorRowMutable(Target); });
	}

	// Riding this pass is what makes the tree affordable: the geometry is already in cache.
	if (!DetectorRows.IsEmpty() && (!bTreeUsable || TimeSinceTreeBuild >= GSpatialTreeRebuildInterval))
	{
		RebuildDetectorTree();
	}
	// After a rebuild this finds nothing; it earns its keep on the refreshes in between.
	UpdateTreeOverflow();
}

void UAIPerceptionSpatialRegistry::RebuildDetectorTree()
{
	SCOPE_CYCLE_COUNTER(STAT_AIPS_TreeBuild);
	INC_DWORD_STAT(STAT_AIPS_TreeBuilds);

	TimeSinceTreeBuild = 0.f;
	TreeOverflow.Reset();

	// Past the cap the structure is unsound, not merely slow, so the tree is abandoned outright.
	if (DetectorRows.Num() > GSpatialTreeMaxRows)
	{
		bTreeUsable = false;
		DetectorTree.RecreateTree(TArray<FPerceptionSpatialTreeElement>());
		return;
	}

	TArray<FPerceptionSpatialTreeElement> Elements;
	Elements.Reserve(DetectorRows.Num());

	for (FPerceptionSpatialDetectorRow& Det : DetectorRows)
	{
		// Recorded even for a row left out of the tree, so the overflow check reads this build.
		Det.BoundsAtTreeBuild = RowTreeBounds(Det);
		Det.bInTree = false;

		// Unresolved bounds are untrustworthy and a dead row cannot be queried.
		if (EnumHasAnyFlags(Det.Flags, ESenseRowFlags::Unresolved) || !Det.Target.IsValid())
		{
			continue;
		}
		Det.bInTree = true;

		FPerceptionSpatialTreeElement& Element = Elements.AddDefaulted_GetRef();
		Element.TargetId = Det.Target.GetId();
		Element.Bounds = Det.BoundsAtTreeBuild;
	}

	bTreeUsable = Elements.Num() > 0;
	DetectorTree.RecreateTree(MoveTemp(Elements));
}

void UAIPerceptionSpatialRegistry::UpdateTreeOverflow()
{
	SCOPE_CYCLE_COUNTER(STAT_AIPS_TreeOverflowUpdate);

	TreeOverflow.Reset();
	if (!bTreeUsable)
	{
		return;
	}

	// At this refresh age: a later query in the tick inflates at least as far, so it stays findable.
	const float Budget = FMath::Max(0.f, GSpatialTreeEstimatedMaxSpeed) * TimeSinceTreeBuild;

	int32 NeverIndexed = 0;
	for (const FPerceptionSpatialDetectorRow& Det : DetectorRows)
	{
		if (EnumHasAnyFlags(Det.Flags, ESenseRowFlags::Unresolved) || !Det.Target.IsValid())
		{
			continue;
		}
		// Never held by the tree, so unfindable through it. Counted apart: only this cause earns a rebuild.
		if (!Det.bInTree)
		{
			++NeverIndexed;
			TreeOverflow.Add(Det.Target.GetId());
			continue;
		}
		// IsInsideOrOn: IsInside is strict, and a box does not contain itself.
		if (!Det.BoundsAtTreeBuild.ExpandBy(Budget).IsInsideOrOn(RowTreeBounds(Det)))
		{
			TreeOverflow.Add(Det.Target.GetId());
		}
	}

	SET_DWORD_STAT(STAT_AIPS_TreeOverflow, TreeOverflow.Num());

	// Stood down when a burst of registrations leaves much of the population unindexed.
	if (NeverIndexed * 4 > DetectorRows.Num())
	{
		bTreeUsable = false;
	}
}

bool UAIPerceptionSpatialRegistry::GatherQueryCandidates(const FBox& QueryBounds, TArray<FPerceptionTargetId>& OutCandidates) const
{
	OutCandidates.Reset();
	if (!bTreeUsable || GSpatialTreeEnabled == 0 || DetectorTree.IsEmpty())
	{
		return false;
	}

	// Widened by how far a participant could have moved since the build; the exact test follows.
	const float Inflation = FMath::Max(0.f, GSpatialTreeEstimatedMaxSpeed) * TimeSinceTreeBuild;

	INC_DWORD_STAT(STAT_AIPS_TreeQueries);

	TArray<FPerceptionSpatialTreeElement> Overlapping;
	DetectorTree.GetOverlapping(QueryBounds.ExpandBy(Inflation), Overlapping);

	OutCandidates.Reserve(Overlapping.Num() + TreeOverflow.Num());
	// Overflow rows are always offered, and tree hits filtered against the set, so gather stays linear.
	for (const FPerceptionSpatialTreeElement& Element : Overlapping)
	{
		if (!TreeOverflow.Contains(Element.TargetId))
		{
			OutCandidates.Add(Element.TargetId);
		}
	}
	for (const FPerceptionTargetId& OverflowId : TreeOverflow)
	{
		OutCandidates.Add(OverflowId);
	}
	return true;
}

void UAIPerceptionSpatialRegistry::VerifyQueryParity(
	const TArray<FPerceptionTarget>& TreeResult,
	const TArray<FPerceptionTarget>& ScanResult,
	const TCHAR* QueryName) const
{
	// Set comparison, not order: no caller is promised an order.
	bool bMatches = TreeResult.Num() == ScanResult.Num();
	if (bMatches)
	{
		TSet<FPerceptionTargetId> TreeIds;
		TreeIds.Reserve(TreeResult.Num());
		for (const FPerceptionTarget& Target : TreeResult)
		{
			TreeIds.Add(Target.GetId());
		}
		for (const FPerceptionTarget& Target : ScanResult)
		{
			if (!TreeIds.Contains(Target.GetId()))
			{
				bMatches = false;
				break;
			}
		}
	}

	if (!bMatches)
	{
		UE_LOGF(LogAIPerceptionSpatial, Error,
			"%ls: lookup tree and full scan disagree - tree returned %d, scan returned %d. The tree is "
			"missing or inventing detectors; treat its results as unsound until this is explained.",
			QueryName, TreeResult.Num(), ScanResult.Num());
	}
}

void UAIPerceptionSpatialRegistry::QueryDetectorsForRegion(
	const FPerceptionSpatialRow& EmitterRow,
	const UClass* EmitterClass,
	TArray<FPerceptionTarget>& OutDetectors) const
{
	SCOPE_CYCLE_COUNTER(STAT_AIPS_Query);
	INC_DWORD_STAT(STAT_AIPS_Queries);

	OutDetectors.Reset();
	if (!EmitterClass)
	{
		return;
	}

	// Shared by both paths, so the tree changes which rows are offered, never the verdict.
	auto TestRow = [&](const FPerceptionSpatialDetectorRow& Row, TArray<FPerceptionTarget>& Out)
	{
		if (Row.Scope != EmitterRow.Scope)
		{
			return;
		}
		if (EnumHasAnyFlags(Row.Flags, ESenseRowFlags::Unresolved))
		{
			return;
		}
		// Const path, so it cannot prune; a row whose target died without unregistering can still be here.
		if (!Row.Target.IsValid())
		{
			return;
		}
		const UClass* DetType = Row.EmitterType.Get();
		if (!DetType || !EmitterClass->IsChildOf(DetType))
		{
			return;
		}
		// By owner, not target id: one subject can own a participant per role, each with its own id.
		if (Row.Owner != FObjectKey() && Row.Owner == EmitterRow.Owner)
		{
			return;
		}

		// Both directions, exactly as SweepAndDiff does them.
		const bool bDetCanContain = IsVolume(Row.Flags) || IsRadius(Row.Flags);
		const bool bEmitPointMayBeInDet = bDetCanContain
			&& PointInAabb(EmitterRow.Point, Row.AabbMin, Row.AabbMax);
		const bool bEmitCanContain = IsVolume(EmitterRow.Flags) || IsRadius(EmitterRow.Flags);
		const bool bDetPointMayBeInEmit = bEmitCanContain
			&& PointInAabb(Row.Point, EmitterRow.AabbMin, EmitterRow.AabbMax);
		if (!bEmitPointMayBeInDet && !bDetPointMayBeInEmit)
		{
			return;
		}

		if ((bEmitPointMayBeInDet && RegionContainsPoint(Row, EmitterRow.Point))
			|| (bDetPointMayBeInEmit && RegionContainsPoint(EmitterRow, Row.Point)))
		{
			Out.Emplace(Row.Target);
		}
	};

	auto ScanEveryRow = [&](TArray<FPerceptionTarget>& Out)
	{
		for (const FPerceptionSpatialDetectorRow& Row : DetectorRows)
		{
			TestRow(Row, Out);
		}
	};

	// Covers both directions: the emitter point, and its whole region for the reverse.
	const FBox QueryBounds =
		FBox(FVector(EmitterRow.AabbMin), FVector(EmitterRow.AabbMax)) + FVector(EmitterRow.Point);

	// Rows visited is the cost driver; against detectors returned it gives the hit rate.
	TArray<FPerceptionTargetId> Candidates;
	if (GatherQueryCandidates(QueryBounds, Candidates))
	{
		INC_DWORD_STAT_BY(STAT_AIPS_RowsVisited, Candidates.Num());
		for (const FPerceptionTargetId& CandidateId : Candidates)
		{
			// Re-resolved by id: whatever row it names is then tested on its own scope, type and geometry.
			if (const int32* Handle = DetectorHandles.Find(CandidateId))
			{
				if (DetectorRows.IsValidIndex(*Handle))
				{
					TestRow(DetectorRows[*Handle], OutDetectors);
				}
			}
		}

		if (GSpatialTreeParityCheck != 0)
		{
			TArray<FPerceptionTarget> ScanResult;
			ScanEveryRow(ScanResult);
			VerifyQueryParity(OutDetectors, ScanResult, TEXT("QueryDetectorsForRegion"));
		}
	}
	else
	{
		INC_DWORD_STAT_BY(STAT_AIPS_RowsVisited, DetectorRows.Num());
		ScanEveryRow(OutDetectors);
	}

	INC_DWORD_STAT_BY(STAT_AIPS_DetectorsReturned, OutDetectors.Num());
}

int32 UAIPerceptionSpatialRegistry::InternEmitterClass(UClass* Class)
{
	const TWeakObjectPtr<UClass> Key(Class);
	if (const int32* Found = EmitterClassIds.Find(Key))
	{
		return *Found;
	}

	const int32 SegmentId = EmitterSegments.AddDefaulted();
	EmitterClassIds.Add(Key, SegmentId);

	// Interning extends every detector whose EmitterType the new class satisfies.
	for (FPerceptionSpatialDetectorRow& Det : DetectorRows)
	{
		const UClass* DetType = Det.EmitterType.Get();
		if (DetType && Class->IsChildOf(DetType))
		{
			Det.MatchingSegments.Add(SegmentId);
			Det.bForceSweep = true;
		}
	}
	return SegmentId;
}

bool UAIPerceptionSpatialRegistry::RegisterEmitter(const FPerceptionTarget& Target, float Radius, UClass* EmitterClass)
{
	UObject* Object = Target.GetObject();
	if (!Target.IsValid() || !Object)
	{
		return false;
	}

	// Already registered fails, so one row never has two live handles. See RegisterDetector.
	const FPerceptionTargetId TargetId = Target.GetId();
	if (const FIntPoint* Existing = EmitterRows.Find(TargetId))
	{
		const bool bSameParticipant = EmitterSegments.IsValidIndex(Existing->X)
			&& EmitterSegments[Existing->X].Rows.IsValidIndex(Existing->Y)
			&& EmitterSegments[Existing->X].Rows[Existing->Y].Target.IsBackedBy(Object);
		if (!bSameParticipant)
		{
			// Recycled index, as in RegisterDetector: the stale row's open detections cannot be ended.
			TArray<FPerceptionTarget> DiscardedOwedEnd;
			RemoveEmitterRow(TargetId, DiscardedOwedEnd);
			if (DiscardedOwedEnd.Num() > 0)
			{
				UE_LOGF(LogAIPerceptionSpatial, Warning,
					"An emitter row was left by a destroyed target whose object index has been reused. "
					"%d open detection(s) owed an end by it are dropped.",
					DiscardedOwedEnd.Num());
			}
		}
		else
		{
			return false;
		}
	}

	// Both call out of this module, so both run before any row exists to be invalidated.
	FSenseRegion Region;
	const bool bResolved = ComputeRegion(Target, Radius, Region);
	const FObjectKey ResolvedScope = ResolveScope(GetWorld(), Target.GetObject());
	WarnIfPermanentlyInert(Target, Radius, TEXT("emitter"));

	// Filed under what a proxy represents, or no detector's EmitterType ever matches it.
	const int32 SegmentId = InternEmitterClass(EmitterClass ? EmitterClass : Object->GetClass());
	FPerceptionSpatialEmitterSegment& Segment = EmitterSegments[SegmentId];

	const int32 RowIndex = Segment.Rows.AddDefaulted();
	Segment.LastUnsettledRefresh = RefreshCount;
	// Side-map entry first: RemoveEmitterRow patches it with a checked lookup.
	EmitterRows.Add(TargetId, FIntPoint(SegmentId, RowIndex));

	FPerceptionSpatialEmitterRow& Row = Segment.Rows[RowIndex];
	Row.LastUnsettledRefresh = RefreshCount;
	if (RefreshCount >= Segment.ChangedRowsSince)
	{
		AddChangedRow(Segment, RowIndex);
	}
	Row.Target = Target;
	Row.Radius = Radius;
	if (bResolved)
	{
		Row.Point = Region.Point;
		Row.AabbMin = Region.AabbMin;
		Row.AabbMax = Region.AabbMax;
		Row.RegionRadius = Region.Radius;
	}
	Row.Flags = MakeRowFlags(bResolved, Region);
	Row.RegionSource = Cast<IAIPerceptionSpatialRegionInterface>(Object);
	Row.Scope = ResolvedScope;
	Row.Owner = ResolveOwner(Target);

	++TotalEmitters;
	return true;
}

void UAIPerceptionSpatialRegistry::RemoveEmitterRow(const FPerceptionTargetId& TargetId, TArray<FPerceptionTarget>& OutOwedEnd)
{
	const FIntPoint* Found = EmitterRows.Find(TargetId);
	if (!Found)
	{
		return;
	}
	const FIntPoint Location = *Found;
	if (!ensureMsgf(EmitterSegments.IsValidIndex(Location.X) && EmitterSegments[Location.X].Rows.IsValidIndex(Location.Y),
		TEXT("Perception: emitter side-map points at invalid row (%d,%d); skipping unregister."),
		Location.X, Location.Y))
	{
		return;
	}

	// Collect the ends owed before scrubbing, and scrub from both the geometry and delivered sets.
	for (FPerceptionSpatialDetectorRow& Det : DetectorRows)
	{
		if (Det.CurrentOverlap.Contains(TargetId))
		{
			OutOwedEnd.Add(Det.Target);
		}
		Det.ComputedOverlap.Remove(TargetId);
		Det.CurrentOverlap.Remove(TargetId);
	}

	FPerceptionSpatialEmitterSegment& Segment = EmitterSegments[Location.X];
	Segment.LastUnsettledRefresh = RefreshCount;
	TArray<FPerceptionSpatialEmitterRow>& Rows = Segment.Rows;
	const int32 LastIndex = Rows.Num() - 1;

	// The removed row needs no entry, because both overlap sets above have dropped it. The last row moves into its index.
	if (Segment.bChangedRowsComplete)
	{
		Segment.ChangedRows.RemoveSingleSwap(Location.Y, EAllowShrinking::No);
		const int32 MovedEntry = Segment.ChangedRows.Find(LastIndex);
		if (Location.Y != LastIndex && MovedEntry != INDEX_NONE)
		{
			Segment.ChangedRows[MovedEntry] = Location.Y;
		}
	}
	if (Location.Y != LastIndex)
	{
		Rows[Location.Y] = MoveTemp(Rows[LastIndex]);
		EmitterRows[Rows[Location.Y].Target.GetId()] = FIntPoint(Location.X, Location.Y);
	}
	Rows.Pop(EAllowShrinking::No);

	EmitterRows.Remove(TargetId);
	CoarseWarnedTargets.Remove(TargetId);
	--TotalEmitters;
}

void UAIPerceptionSpatialRegistry::UnregisterEmitter(const FPerceptionTarget& Target)
{
	const FPerceptionTargetId TargetId = Target.GetId();

	// Recycled ids, as in UnregisterDetector.
	if (const FIntPoint* Loc = EmitterRows.Find(TargetId))
	{
		const FPerceptionSpatialEmitterRow* Row = FindEmitterRow(EmitterSegments, *Loc);
		if (!Row || !Row->Target.IsBackedBy(Target.GetObject()))
		{
			return;
		}
	}

	TArray<FPerceptionTarget> OwedEnd;
	RemoveEmitterRow(TargetId, OwedEnd);

	// Registry consistent first: each dispatch re-enters and may unregister another in the snapshot.
	for (const FPerceptionTarget& Detector : OwedEnd)
	{
		// Verified, not just present: an id in the map can belong to a participant on a recycled index.
		if (!Detector.IsValid() || FindDetectorRow(Detector) == nullptr)
		{
			continue;
		}
		// Row and overlap sets are already gone, so an abort has nothing to roll back to.
		if (!DispatchOne(Detector, Target, /*bBegan*/ false, /*bInstant*/ false))
		{
			UE_LOGF(LogAIPerceptionSpatial, Warning,
				"%ls did not accept the end owed by unregistering emitter %ls; that detection stays open "
				"with no emitter behind it.",
				*GetNameSafe(ResolveOwner(Detector).ResolveObjectPtr()),
				*GetNameSafe(ResolveOwner(Target).ResolveObjectPtr()));
		}
	}
}

bool UAIPerceptionSpatialRegistry::RegionContainsPoint(const FPerceptionSpatialRow& Row, const FVector3f& Point) const
{
	// A radius region is its own narrowphase: sphere-versus-point is exact arithmetic.
	if (IsRadius(Row.Flags))
	{
		return PointInSphere(Point, Row.Point, Row.RegionRadius);
	}

	if (!IsVolume(Row.Flags))
	{
		// Point-only: can be contained, never contains.
		return false;
	}

	// A volume that cannot be point-tested keeps the coarse AABB verdict its caller already established.
	if (!IsQueryableVolume(Row.Flags) || !Row.RegionSource)
	{
		WarnCoarseFallback(Row.Target.GetId(), TEXT("region is a volume that is not queryable"));
		return true;
	}

	return Row.RegionSource->SenseRegionContainsPoint(Point);
}

void UAIPerceptionSpatialRegistry::WarnIfPermanentlyInert(const FPerceptionTarget& Target, float Radius, const TCHAR* Role) const
{
	// Neither region nor reach, so it can never perceive. Accepted, so the caller still holds a handle.
	if (Radius > 0.f || Cast<IAIPerceptionSpatialRegionInterface>(Target.GetObject()) != nullptr)
	{
		return;
	}

	UE_LOGF(LogAIPerceptionSpatial, Warning,
		"%ls was registered as a %ls with no reach and no region interface, so it can never take part in "
		"a detection. Pass a radius, or implement IAIPerceptionSpatialRegionInterface.",
		*GetNameSafe(ResolveOwner(Target).ResolveObjectPtr()), Role);
}

const FPerceptionSpatialDetectorRow* UAIPerceptionSpatialRegistry::FindDetectorRow(const FPerceptionTarget& Target) const
{
	const int32* Handle = DetectorHandles.Find(Target.GetId());
	if (!Handle || !DetectorRows.IsValidIndex(*Handle))
	{
		return nullptr;
	}
	const FPerceptionSpatialDetectorRow& Row = DetectorRows[*Handle];
	return Row.Target.IsBackedBy(Target.GetObject()) ? &Row : nullptr;
}

bool UAIPerceptionSpatialRegistry::IsRegistered(const FPerceptionTarget& Target) const
{
	return FindDetectorRow(Target) != nullptr || IsEmitterStill(Target.GetId(), Target.GetObject());
}

FPerceptionSpatialDetectorRow* UAIPerceptionSpatialRegistry::FindDetectorRowMutable(const FPerceptionTarget& Target)
{
	return const_cast<FPerceptionSpatialDetectorRow*>(FindDetectorRow(Target));
}

FPerceptionSpatialEmitterRow* UAIPerceptionSpatialRegistry::FindEmitterRowMutable(const FPerceptionTarget& Target)
{
	const FIntPoint* Loc = EmitterRows.Find(Target.GetId());
	if (!Loc || !EmitterSegments.IsValidIndex(Loc->X) || !EmitterSegments[Loc->X].Rows.IsValidIndex(Loc->Y))
	{
		return nullptr;
	}
	FPerceptionSpatialEmitterRow& Row = EmitterSegments[Loc->X].Rows[Loc->Y];
	return Row.Target.IsBackedBy(Target.GetObject()) ? &Row : nullptr;
}

bool UAIPerceptionSpatialRegistry::IsEmitterStill(const FPerceptionTargetId& TargetId, const UObject* Obj) const
{
	const FIntPoint* Loc = EmitterRows.Find(TargetId);
	const FPerceptionSpatialEmitterRow* Row = Loc ? FindEmitterRow(EmitterSegments, *Loc) : nullptr;
	return Row && Row->Target.IsBackedBy(Obj);
}

const UObject* UAIPerceptionSpatialRegistry::FindSubjectForId(const FPerceptionTargetId& TargetId) const
{
	// Resolved here, so no reference into the row arrays escapes an unprovable lookup.
	auto SubjectOf = [](const FPerceptionSpatialRow& Row) -> const UObject*
	{
		const UObject* Owner = Row.Owner.ResolveObjectPtr();
		return Owner ? Owner : Row.Target.GetObject();
	};

	if (const int32* Handle = DetectorHandles.Find(TargetId))
	{
		if (DetectorRows.IsValidIndex(*Handle))
		{
			return SubjectOf(DetectorRows[*Handle]);
		}
	}
	if (const FIntPoint* Location = EmitterRows.Find(TargetId))
	{
		if (EmitterSegments.IsValidIndex(Location->X) && EmitterSegments[Location->X].Rows.IsValidIndex(Location->Y))
		{
			return SubjectOf(EmitterSegments[Location->X].Rows[Location->Y]);
		}
	}
	return nullptr;
}

void UAIPerceptionSpatialRegistry::WarnCoarseFallback(const FPerceptionTargetId& TargetId, const TCHAR* Reason) const
{
	// Unregistered participants share one borrowed handle, so they get one unattributed report.
	if (!HasRowForId(TargetId))
	{
		if (bWarnedCoarseUnregistered)
		{
			return;
		}
		bWarnedCoarseUnregistered = true;
		UE_LOGF(LogAIPerceptionSpatial, Warning,
			"An unregistered participant fell back to the coarse bounds verdict - %ls. Reported once and "
			"without naming it, because a borrowed query handle does not identify one.",
			Reason);
		return;
	}

	if (CoarseWarnedTargets.Contains(TargetId))
	{
		return;
	}
	CoarseWarnedTargets.Add(TargetId);
	// By subject: for a proxy row the target is the proxy, not the thing a reader can go and look at.
	const UObject* Named = FindSubjectForId(TargetId);
	UE_LOGF(LogAIPerceptionSpatial, Warning,
		"%ls fell back to the coarse bounds verdict - %ls.", *GetNameSafe(Named), Reason);
}

void UAIPerceptionSpatialRegistry::PackSegment(FPerceptionSpatialEmitterSegment& Segment)
{
	const int32 NumRows = Segment.Rows.Num();
	Segment.CullBlocks.SetNumUninitialized(FMath::DivideAndRoundUp(NumRows, FPerceptionSpatialCullBlock::LaneCount), EAllowShrinking::No);
	Segment.ResolvedRows = 0;

	for (int32 BlockIndex = 0; BlockIndex < Segment.CullBlocks.Num(); ++BlockIndex)
	{
		FPerceptionSpatialCullBlock& Block = Segment.CullBlocks[BlockIndex];
		Block.PointLanes = 0;
		Block.ContainLanes = 0;
		for (int32 Lane = 0; Lane < FPerceptionSpatialCullBlock::LaneCount; ++Lane)
		{
			const int32 RowIndex = BlockIndex * FPerceptionSpatialCullBlock::LaneCount + Lane;
			const FPerceptionSpatialEmitterRow* Row = RowIndex < NumRows ? &Segment.Rows[RowIndex] : nullptr;
			const bool bResolved = Row && !EnumHasAnyFlags(Row->Flags, ESenseRowFlags::Unresolved);
			const bool bCanContain = bResolved && (IsVolume(Row->Flags) || IsRadius(Row->Flags));

			Block.PointX[Lane] = bResolved ? Row->Point.X : 0.f;
			Block.PointY[Lane] = bResolved ? Row->Point.Y : 0.f;
			Block.PointZ[Lane] = bResolved ? Row->Point.Z : 0.f;
			Block.MinX[Lane] = bCanContain ? Row->AabbMin.X : 0.f;
			Block.MinY[Lane] = bCanContain ? Row->AabbMin.Y : 0.f;
			Block.MinZ[Lane] = bCanContain ? Row->AabbMin.Z : 0.f;
			Block.MaxX[Lane] = bCanContain ? Row->AabbMax.X : 0.f;
			Block.MaxY[Lane] = bCanContain ? Row->AabbMax.Y : 0.f;
			Block.MaxZ[Lane] = bCanContain ? Row->AabbMax.Z : 0.f;
			Block.PointLanes |= bResolved ? (1u << Lane) : 0u;
			Block.ContainLanes |= bCanContain ? (1u << Lane) : 0u;

			Segment.ResolvedRows += bResolved ? 1 : 0;
		}
	}
	Segment.bPackedForSweep = true;
}

bool UAIPerceptionSpatialRegistry::IsDetectorSettled(const FPerceptionSpatialDetectorRow& Det) const
{
	// A settled detector reuses all of its kept answers.
	if (GSpatialSkipSettledDetectors == 0 || GSpatialKeepCleanVerdicts == 0)
	{
		return false;
	}
	// The parity check queries every kept answer again, which needs every detector swept.
	if (GSpatialKeptParityCheck != 0)
	{
		return false;
	}
	if (Det.bForceSweep || Det.LastSweptRefresh == 0)
	{
		return false;
	}
	if (!IsKeptSinceSweep(Det, Det.LastSweptRefresh))
	{
		return false;
	}
	for (const int32 SegmentId : Det.MatchingSegments)
	{
		if (!EmitterSegments.IsValidIndex(SegmentId))
		{
			return false;
		}
		const FPerceptionSpatialEmitterSegment& Segment = EmitterSegments[SegmentId];
		if (Segment.LastUnsettledRefresh >= Det.LastCheckedRefresh && !AreChangedRowsOutOfReach(Det, Segment))
		{
			return false;
		}
	}
	return true;
}

bool UAIPerceptionSpatialRegistry::AreChangedRowsOutOfReach(const FPerceptionSpatialDetectorRow& Det, const FPerceptionSpatialEmitterSegment& Segment) const
{
	if (GSpatialMaxChangedRowsPerSegment <= 0 || !Segment.bChangedRowsComplete || Segment.ChangedRowsSince > Det.LastCheckedRefresh)
	{
		return false;
	}
	for (const int32 RowIndex : Segment.ChangedRows)
	{
		if (!Segment.Rows.IsValidIndex(RowIndex))
		{
			return false;
		}
		const FPerceptionSpatialEmitterRow& Row = Segment.Rows[RowIndex];
		if (Row.LastUnsettledRefresh < Det.LastCheckedRefresh)
		{
			continue;
		}
		// A row in the overlap may leave it.
		if (Det.ComputedOverlap.Contains(Row.Target.GetId()))
		{
			return false;
		}
		// A row outside the overlap can only enter it through the same tests the sweep runs before the exact test.
		const bool bSweepSkipsPair = Row.Scope != Det.Scope || (Det.Owner != FObjectKey() && Det.Owner == Row.Owner);
		if (!bSweepSkipsPair && PassesCull(Det, Row))
		{
			return false;
		}
	}
	return true;
}

void UAIPerceptionSpatialRegistry::UpdateChangedRowsSince()
{
	TArray<uint64, TInlineAllocator<32>> OldestCheck;
	OldestCheck.Init(TNumericLimits<uint64>::Max(), EmitterSegments.Num());
	for (const FPerceptionSpatialDetectorRow& Det : DetectorRows)
	{
		// A detector never checked sweeps anyway, because its LastSweptRefresh is 0.
		if (!Det.bSwept || Det.LastCheckedRefresh == 0)
		{
			continue;
		}
		for (const int32 SegmentId : Det.MatchingSegments)
		{
			if (OldestCheck.IsValidIndex(SegmentId))
			{
				OldestCheck[SegmentId] = FMath::Min(OldestCheck[SegmentId], Det.LastCheckedRefresh);
			}
		}
	}

	for (int32 SegmentId = 0; SegmentId < EmitterSegments.Num(); ++SegmentId)
	{
		FPerceptionSpatialEmitterSegment& Segment = EmitterSegments[SegmentId];
		const uint64 Since = OldestCheck[SegmentId];
		// A lowered AI.PerceptionSpatial.MaxChangedRowsPerSegment can leave a list longer than the limit.
		if (!Segment.bChangedRowsComplete || Since < Segment.ChangedRowsSince || Segment.ChangedRows.Num() > GSpatialMaxChangedRowsPerSegment)
		{
			RebuildChangedRows(Segment, Since);
		}
		else if (Since > Segment.ChangedRowsSince)
		{
			Segment.ChangedRows.RemoveAllSwap([&Segment, Since](int32 RowIndex)
			{
				return !Segment.Rows.IsValidIndex(RowIndex) || Segment.Rows[RowIndex].LastUnsettledRefresh < Since;
			});
			Segment.ChangedRowsSince = Since;
		}
	}
}

void UAIPerceptionSpatialRegistry::SweepAndDiff(ESweepTimeLimit TimeLimit)
{
	SCOPE_CYCLE_COUNTER(STAT_AIPS_Sweep);
	LastTransitions.Reset();

	const double SliceSeconds = TimeLimit == ESweepTimeLimit::PerTick ? FMath::Max(0.0f, GSpatialMaxSweepTimePerTickMs) / 1000.0 : 0.0;
	const double SliceEnd = FPlatformTime::Seconds() + SliceSeconds;
	const int32 CheckEvery = FMath::Max(1, GSpatialMinWorkPerTimeSliceCheck);
	bool bOutOfTime = false;

	uint32 PairsTested = 0;
	int32 SweptDetectors = 0;
	int32 VisitedDetectors = 0;
	int32 SettledDetectors = 0;
	int32 DeferredDetectors = 0;
	TSet<FPerceptionTargetId> NewOverlap;

	// const-ref referent for the unresolved-detector branch.
	static const TArray<int32> EmptySegmentList;

	const uint64 SweepRefresh = RefreshCount;
	for (FPerceptionSpatialEmitterSegment& Segment : EmitterSegments)
	{
		Segment.bPackedForSweep = false;
	}

	// Detectors left waiting by the time limit go first, oldest first. The rest keep their row order.
	// With none waiting, the sweep walks the rows in order and needs no list.
	TArray<int32> SweepOrder;
	const bool bUseSweepOrder = NumDeferredDetectors > 0;
	if (bUseSweepOrder)
	{
		SweepOrder.Reserve(DetectorRows.Num());
		for (int32 Index = 0; Index < DetectorRows.Num(); ++Index)
		{
			if (DetectorRows[Index].bSwept && DetectorRows[Index].bSweepDeferred)
			{
				SweepOrder.Add(Index);
			}
		}
		Algo::StableSortBy(SweepOrder, [this](int32 Index) { return DetectorRows[Index].LastSweptRefresh; });
		for (int32 Index = 0; Index < DetectorRows.Num(); ++Index)
		{
			if (DetectorRows[Index].bSwept && !DetectorRows[Index].bSweepDeferred)
			{
				SweepOrder.Add(Index);
			}
		}
	}

	const int32 NumToVisit = bUseSweepOrder ? SweepOrder.Num() : DetectorRows.Num();
	for (int32 Position = 0; Position < NumToVisit; ++Position)
	{
		FPerceptionSpatialDetectorRow& Det = DetectorRows[bUseSweepOrder ? SweepOrder[Position] : Position];
		// Query-only detectors take no part, which keeps sweep cost independent of their count.
		if (!Det.bSwept)
		{
			continue;
		}
		// The time limit counts every detector visited, because the settled check takes time too.
		if (!bOutOfTime && SliceSeconds > 0.0 && VisitedDetectors > 0 && (VisitedDetectors % CheckEvery) == 0 && FPlatformTime::Seconds() > SliceEnd)
		{
			bOutOfTime = true;
		}
		if (bOutOfTime)
		{
			Det.bSweepDeferred = true;
			++DeferredDetectors;
			continue;
		}
		++VisitedDetectors;
		const bool bSettled = IsDetectorSettled(Det);
		if (bSettled && GSpatialSettledParityCheck == 0)
		{
			// Its last sweep is still current.
			Det.LastCheckedRefresh = SweepRefresh;
			Det.bSweepDeferred = false;
			++SettledDetectors;
			continue;
		}
		++SweptDetectors;
		Det.bSweepDeferred = false;
		// A kept answer comes from this detector's previous sweep.
		const uint64 PreviousSweptRefresh = Det.LastSweptRefresh;
		// The settled parity check queries every pair again and reuses no kept answer.
		const bool bDetectorKeptSinceSweep = !bSettled && PreviousSweptRefresh != 0 && IsKeptSinceSweep(Det, PreviousSweptRefresh);
		Det.LastSweptRefresh = SweepRefresh;
		Det.LastCheckedRefresh = SweepRefresh;
		Det.bForceSweep = false;

		NewOverlap.Reset();

		// An unresolved detector contributes an empty overlap set, so the diff below ends any prior overlap.
		const bool bDetectorResolved = !EnumHasAnyFlags(Det.Flags, ESenseRowFlags::Unresolved);
		const bool bDetCanContain = IsVolume(Det.Flags) || IsRadius(Det.Flags);

		// The detector's values, copied into every SIMD lane once and then used for every block.
		const VectorRegister4Float DetMinX = VectorSetFloat1(Det.AabbMin.X);
		const VectorRegister4Float DetMinY = VectorSetFloat1(Det.AabbMin.Y);
		const VectorRegister4Float DetMinZ = VectorSetFloat1(Det.AabbMin.Z);
		const VectorRegister4Float DetMaxX = VectorSetFloat1(Det.AabbMax.X);
		const VectorRegister4Float DetMaxY = VectorSetFloat1(Det.AabbMax.Y);
		const VectorRegister4Float DetMaxZ = VectorSetFloat1(Det.AabbMax.Z);
		const VectorRegister4Float DetPointX = VectorSetFloat1(Det.Point.X);
		const VectorRegister4Float DetPointY = VectorSetFloat1(Det.Point.Y);
		const VectorRegister4Float DetPointZ = VectorSetFloat1(Det.Point.Z);

		for (const int32 SegmentId : bDetectorResolved ? Det.MatchingSegments : EmptySegmentList)
		{
			if (!EmitterSegments.IsValidIndex(SegmentId))
			{
				continue;
			}
			FPerceptionSpatialEmitterSegment& Segment = EmitterSegments[SegmentId];
			if (!Segment.bPackedForSweep)
			{
				PackSegment(Segment);
			}

			// Per segment: the cull tests every row with a valid region, whatever its scope or owner.
			PairsTested += Segment.ResolvedRows;

			for (int32 BlockIndex = 0; BlockIndex < Segment.CullBlocks.Num(); ++BlockIndex)
			{
				const FPerceptionSpatialCullBlock& Block = Segment.CullBlocks[BlockIndex];

				// Stage 1: bounding box test in both directions, four rows at a time.
				uint32 EmitPointInDet = 0;
				if (bDetCanContain)
				{
					const VectorRegister4Float X = VectorLoad(Block.PointX);
					const VectorRegister4Float Y = VectorLoad(Block.PointY);
					const VectorRegister4Float Z = VectorLoad(Block.PointZ);
					VectorRegister4Float In = VectorBitwiseAnd(VectorCompareGE(X, DetMinX), VectorCompareLE(X, DetMaxX));
					In = VectorBitwiseAnd(In, VectorBitwiseAnd(VectorCompareGE(Y, DetMinY), VectorCompareLE(Y, DetMaxY)));
					In = VectorBitwiseAnd(In, VectorBitwiseAnd(VectorCompareGE(Z, DetMinZ), VectorCompareLE(Z, DetMaxZ)));
					EmitPointInDet = static_cast<uint32>(VectorMaskBits(In)) & Block.PointLanes;
				}
				VectorRegister4Float In = VectorBitwiseAnd(
					VectorCompareGE(DetPointX, VectorLoad(Block.MinX)), VectorCompareLE(DetPointX, VectorLoad(Block.MaxX)));
				In = VectorBitwiseAnd(In, VectorBitwiseAnd(
					VectorCompareGE(DetPointY, VectorLoad(Block.MinY)), VectorCompareLE(DetPointY, VectorLoad(Block.MaxY))));
				In = VectorBitwiseAnd(In, VectorBitwiseAnd(
					VectorCompareGE(DetPointZ, VectorLoad(Block.MinZ)), VectorCompareLE(DetPointZ, VectorLoad(Block.MaxZ))));
				const uint32 DetPointInEmit = static_cast<uint32>(VectorMaskBits(In)) & Block.ContainLanes;

				// Go through the rows that passed in row order, so the exact tests and their warnings run in registration order.
				for (uint32 Survivors = EmitPointInDet | DetPointInEmit; Survivors != 0; Survivors &= Survivors - 1)
				{
					const uint32 Lane = FMath::CountTrailingZeros(Survivors);
					const FPerceptionSpatialEmitterRow& EmitterRow = Segment.Rows[BlockIndex * FPerceptionSpatialCullBlock::LaneCount + Lane];
					if (EmitterRow.Scope != Det.Scope)
					{
						continue;
					}
					// Skip a detector and emitter with the same owner; QueryDetectorsForRegion explains why.
					if (Det.Owner != FObjectKey() && Det.Owner == EmitterRow.Owner)
					{
						continue;
					}

					const bool bEmitPointMayBeInDet = ((EmitPointInDet >> Lane) & 1) != 0;
					const bool bDetPointMayBeInEmit = ((DetPointInEmit >> Lane) & 1) != 0;

					// Stage 2: exact containment test, in either direction. The region interface caches these answers.
					// If neither row has changed since this detector's last sweep, that sweep's answer is still correct. Skip the query.
					const bool bKeepVerdict = GSpatialKeepCleanVerdicts != 0 && bDetectorKeptSinceSweep
						&& IsKeptSinceSweep(EmitterRow, PreviousSweptRefresh);
					bool bDetected = false;
					if (bKeepVerdict && GSpatialKeptParityCheck == 0)
					{
						bDetected = Det.ComputedOverlap.Contains(EmitterRow.Target.GetId());
					}
					else
					{
						bDetected =
							(bEmitPointMayBeInDet && RegionContainsPoint(Det, EmitterRow.Point))
							|| (bDetPointMayBeInEmit && RegionContainsPoint(EmitterRow, Det.Point));
						if (bKeepVerdict && bDetected != Det.ComputedOverlap.Contains(EmitterRow.Target.GetId()))
						{
							UE_LOGF(LogAIPerceptionSpatial, Error,
								"KeptParityCheck: %ls and %ls kept their rows, but a fresh containment query says %ls where the "
								"kept verdict says %ls. A containment input changed without changing either stamp.",
								*GetNameSafe(Det.Target.GetObject()), *GetNameSafe(EmitterRow.Target.GetObject()),
								bDetected ? TEXT("contained") : TEXT("not contained"),
								bDetected ? TEXT("not contained") : TEXT("contained"));
						}
					}

					if (bDetected)
					{
						NewOverlap.Add(EmitterRow.Target.GetId());
					}
				}
			}
		}

		if (bSettled && (NewOverlap.Num() != Det.ComputedOverlap.Num() || !NewOverlap.Includes(Det.ComputedOverlap)))
		{
			UE_LOGF(LogAIPerceptionSpatial, Error,
				"SettledParityCheck: %ls was settled and kept %d overlapping emitter(s), but a fresh sweep finds %d. "
				"The settled check missed a change since its last check.",
				*GetNameSafe(Det.Target.GetObject()), Det.ComputedOverlap.Num(), NewOverlap.Num());
		}

		// Against the DELIVERED set, not the previous geometry, so a dropped transition re-queues.
		for (const FPerceptionTargetId& EmitterId : NewOverlap)
		{
			if (!Det.CurrentOverlap.Contains(EmitterId))
			{
				if (const FIntPoint* Loc = EmitterRows.Find(EmitterId))
				{
					if (const FPerceptionSpatialEmitterRow* Row = FindEmitterRow(EmitterSegments, *Loc))
					{
						// A transition already waiting is checked against the latest overlap when it is delivered.
						FSpatialTransition Transition{ Det.Target, Row->Target, /*bBegan*/ true };
						if (!PendingTransitionKeys.Contains(MakeTransitionKey(Transition)))
						{
							LastTransitions.Add(MoveTemp(Transition));
						}
					}
				}
			}
		}
		for (const FPerceptionTargetId& EmitterId : Det.CurrentOverlap)
		{
			if (!NewOverlap.Contains(EmitterId))
			{
				if (const FIntPoint* Loc = EmitterRows.Find(EmitterId))
				{
					if (const FPerceptionSpatialEmitterRow* Row = FindEmitterRow(EmitterSegments, *Loc))
					{
						FSpatialTransition Transition{ Det.Target, Row->Target, /*bBegan*/ false };
						if (!PendingTransitionKeys.Contains(MakeTransitionKey(Transition)))
						{
							LastTransitions.Add(MoveTemp(Transition));
						}
					}
				}
			}
		}

		// NewOverlap takes the old set and is reset before the next detector uses it.
		Swap(Det.ComputedOverlap, NewOverlap);
	}

	SET_DWORD_STAT(STAT_AIPS_PairsTested, PairsTested);
	SET_DWORD_STAT(STAT_AIPS_Transitions, LastTransitions.Num());
	// Separates the swept population from the query-only one, so a pairs-tested spike can be attributed.
	SET_DWORD_STAT(STAT_AIPS_SweptDetectors, SweptDetectors);
	SET_DWORD_STAT(STAT_AIPS_SettledDetectors, SettledDetectors);
	NumDeferredDetectors = DeferredDetectors;
	SET_DWORD_STAT(STAT_AIPS_DeferredDetectors, DeferredDetectors);

	UpdateChangedRowsSince();
}

void UAIPerceptionSpatialRegistry::DispatchTransitions(ESweepTimeLimit TimeLimit)
{
	SCOPE_CYCLE_COUNTER(STAT_AIPS_Dispatch);
	if (LastTransitions.Num() == 0 && PendingTransitions.Num() == 0)
	{
		SET_DWORD_STAT(STAT_AIPS_DeferredTransitions, 0);
		return;
	}

	// Into a local so the members are free for a nested drain: delivery re-enters this registry.
	// Transitions left by an earlier tick go first, which keeps each pair's transitions in order.
	// The waiting transitions keep their keys until they are processed. A nested sweep then does not queue them again.
	TArray<FSpatialTransition> Batch = MoveTemp(PendingTransitions);
	PendingTransitions.Reset();
	const int32 FirstWaiting = PendingTransitionsStart;
	PendingTransitionsStart = 0;
	const int32 NumWaiting = Batch.Num();
	Batch.Append(MoveTemp(LastTransitions));
	LastTransitions.Reset();

	const double SliceSeconds = TimeLimit == ESweepTimeLimit::PerTick ? FMath::Max(0.0f, GSpatialMaxDispatchTimePerTickMs) / 1000.0 : 0.0;
	const double SliceEnd = FPlatformTime::Seconds() + SliceSeconds;
	const int32 CheckEvery = FMath::Max(1, GSpatialMinWorkPerTimeSliceCheck);
	int32 NumDelivered = 0;

	for (int32 BatchIndex = FirstWaiting; BatchIndex < Batch.Num(); ++BatchIndex)
	{
		if (SliceSeconds > 0.0 && NumDelivered > 0 && (NumDelivered % CheckEvery) == 0 && FPlatformTime::Seconds() > SliceEnd)
		{
			// Only this tick's transitions need new keys. The sweep never queues one that is already waiting.
			for (int32 RemainingIndex = FMath::Max(BatchIndex, NumWaiting); RemainingIndex < Batch.Num(); ++RemainingIndex)
			{
				PendingTransitionKeys.Add(MakeTransitionKey(Batch[RemainingIndex]));
			}
			// Processed entries stay at the front until they are half the array. Each entry is then copied a fixed number of times.
			int32 Start = BatchIndex;
			if (Start > Batch.Num() / 2)
			{
				Batch.RemoveAt(0, Start, EAllowShrinking::No);
				Start = 0;
			}
			if (PendingTransitions.IsEmpty())
			{
				PendingTransitions = MoveTemp(Batch);
				PendingTransitionsStart = Start;
			}
			else
			{
				// A nested dispatch already left transitions waiting. These go after them.
				PendingTransitions.Append(Batch.GetData() + Start, Batch.Num() - Start);
			}
			break;
		}
		++NumDelivered;
		const FSpatialTransition& Transition = Batch[BatchIndex];
		const FPerceptionTargetId DetectorId = Transition.Detector.GetId();
		const FPerceptionTargetId EmitterId = Transition.Emitter.GetId();
		const bool bWasWaiting = BatchIndex < NumWaiting;
		bool bReachedDelivery = false;
		if (bWasWaiting)
		{
			PendingTransitionKeys.Remove(MakeTransitionKey(Transition));
		}
		// The key stopped the sweep from queuing this transition again. If it is dropped, force a sweep to find a newer one.
		ON_SCOPE_EXIT
		{
			if (bWasWaiting && !bReachedDelivery)
			{
				const int32* WaitingHandle = DetectorHandles.Find(DetectorId);
				if (WaitingHandle && DetectorRows.IsValidIndex(*WaitingHandle))
				{
					DetectorRows[*WaitingHandle].bForceSweep = true;
				}
			}
		};

		// A queued transition can go stale, so guard on geometry, delivered state and identity.
		if (FindDetectorRow(Transition.Detector) == nullptr)
		{
			continue;
		}
		const int32* DetHandle = DetectorHandles.Find(DetectorId);
		if (!DetHandle || !DetectorRows.IsValidIndex(*DetHandle))
		{
			continue;
		}
		{
			const FPerceptionSpatialDetectorRow& Row = DetectorRows[*DetHandle];
			const bool bInComputed = Row.ComputedOverlap.Contains(EmitterId);
			const bool bAlreadyDelivered = Row.CurrentOverlap.Contains(EmitterId);
			const bool bDeliverable = Transition.bBegan ? (bInComputed && !bAlreadyDelivered)
			                                            : (!bInComputed && bAlreadyDelivered);
			if (!bDeliverable)
			{
				continue;
			}
		}
		if (!Transition.Detector.IsValid() || !Transition.Emitter.IsValid())
		{
			// Nothing to hand the observer, so the delivery record stands and the next prune scrubs it.
			continue;
		}

		// Recorded before re-entering the observer, which may unregister and must see the in-flight state.
		if (Transition.bBegan)
		{
			DetectorRows[*DetHandle].CurrentOverlap.Add(EmitterId);
		}
		else
		{
			DetectorRows[*DetHandle].CurrentOverlap.Remove(EmitterId);
		}

		bReachedDelivery = true;
		if (!DispatchOne(Transition.Detector, Transition.Emitter, Transition.bBegan, /*bInstant*/ false))
		{
			// Re-resolved: a register or unregister in the handler rehashes the map and moves rows.
			const int32* PostDispatchHandle = DetectorHandles.Find(DetectorId);
			if (!PostDispatchHandle || !DetectorRows.IsValidIndex(*PostDispatchHandle))
			{
				continue;
			}
			// And still the same participant, or the rollback lands on whoever recycled the index.
			if (!DetectorRows[*PostDispatchHandle].Target.IsBackedBy(Transition.Detector.GetObject()))
			{
				continue;
			}
			// Roll the delivery record back and force the next sweep to retry.
			DetectorRows[*PostDispatchHandle].bForceSweep = true;
			if (Transition.bBegan)
			{
				DetectorRows[*PostDispatchHandle].CurrentOverlap.Remove(EmitterId);
			}
			else if (IsEmitterStill(EmitterId, Transition.Emitter.GetObject()))
			{
				// Only while the row is still that emitter, or the restore strands a detection either way.
				DetectorRows[*PostDispatchHandle].CurrentOverlap.Add(EmitterId);
			}
		}
	}
	SET_DWORD_STAT(STAT_AIPS_DeferredTransitions, PendingTransitions.Num() - PendingTransitionsStart);
}

bool UAIPerceptionSpatialRegistry::DispatchOne(const FPerceptionTarget& Detector, const FPerceptionTarget& Emitter, bool bBegan, bool bInstant) const
{
	IAIPerceptionSpatialObserverInterface* Observer = Cast<IAIPerceptionSpatialObserverInterface>(Detector.GetObject());
	if (!Observer)
	{
		// Reported once, then treated as delivered, so it is not retried every tick.
		if (!DispatchRefusedDetectors.Contains(Detector.GetId()))
		{
			DispatchRefusedDetectors.Add(Detector.GetId());
			UE_LOGF(LogAIPerceptionSpatial, Error,
				"%ls is registered as a detector but implements no observer interface, so no detection "
				"reaches it for the rest of the session.",
				*GetNameSafe(ResolveOwner(Detector).ResolveObjectPtr()));
		}
		return true;
	}

	return Observer->OnSpatialTransition(Emitter, bBegan, bInstant);
}

void UAIPerceptionSpatialRegistry::QueryDetectorsForEmitter(
	const FPerceptionTarget& Emitter,
	float Radius,
	const UClass* EmitterClass,
	TArray<FPerceptionTarget>& OutDetectors) const
{
	OutDetectors.Reset();

	FSenseRegion EmitRegion;
	if (!ComputeRegion(Emitter, Radius, EmitRegion))
	{
		return;
	}

	// A row, so the emitter side runs the same predicate the sweep applies, true shape included.
	FPerceptionSpatialRow EmitterRow;
	EmitterRow.Target = Emitter;
	EmitterRow.Radius = Radius;
	EmitterRow.RegionRadius = EmitRegion.Radius;
	EmitterRow.Point = EmitRegion.Point;
	EmitterRow.AabbMin = EmitRegion.AabbMin;
	EmitterRow.AabbMax = EmitRegion.AabbMax;
	EmitterRow.Flags = MakeRowFlags(/*bResolved*/ true, EmitRegion);
	EmitterRow.Scope = ResolveScope(GetWorld(), Emitter.GetObject());
	// Built fresh per pulse, so unlike a registered emitter it has no owner until resolved here.
	EmitterRow.Owner = ResolveOwner(Emitter);
	EmitterRow.RegionSource = Cast<IAIPerceptionSpatialRegionInterface>(Emitter.GetObject());

	// The emitter need not be registered, so its class comes from the caller or the object itself.
	const UClass* ResolvedClass = EmitterClass ? EmitterClass : (Emitter.GetObject() ? Emitter.GetObject()->GetClass() : nullptr);
	QueryDetectorsForRegion(EmitterRow, ResolvedClass, OutDetectors);
}

void UAIPerceptionSpatialRegistry::QueryDetectorsInRadius(
	const FVector3f& Point,
	float Radius,
	const UClass* EmitterClass,
	const FObjectKey& Scope,
	TArray<FPerceptionTarget>& OutDetectors) const
{
	OutDetectors.Reset();
	if (Radius <= 0.f)
	{
		return;
	}

	// A radius region, so the pulse's reach is a sphere the shared predicate can test like any other region.
	FPerceptionSpatialRow PulseRow;
	PulseRow.Radius = Radius;
	PulseRow.RegionRadius = Radius;
	PulseRow.Point = Point;
	PulseRow.AabbMin = Point - FVector3f(Radius);
	PulseRow.AabbMax = Point + FVector3f(Radius);
	PulseRow.Flags = ESenseRowFlags::Radius;
	PulseRow.Scope = Scope;

	QueryDetectorsForRegion(PulseRow, EmitterClass, OutDetectors);
}

int32 UAIPerceptionSpatialRegistry::GetDetectorOverlapCount(const FPerceptionTarget& Detector) const
{
	const FPerceptionSpatialDetectorRow* Row = FindDetectorRow(Detector);
	return Row ? Row->ComputedOverlap.Num() : 0;
}

bool UAIPerceptionSpatialRegistry::IsDetectorOverlapping(const FPerceptionTarget& Detector, const FPerceptionTarget& Emitter) const
{
	const FPerceptionSpatialDetectorRow* Row = FindDetectorRow(Detector);
	return Row && Row->ComputedOverlap.Contains(Emitter.GetId());
}

void UAIPerceptionSpatialRegistry::GetDetectorOverlappingEmitters(const FPerceptionTarget& Detector, TArray<FPerceptionTarget>& OutEmitters) const
{
	OutEmitters.Reset();

	const FPerceptionSpatialDetectorRow* DetectorRow = FindDetectorRow(Detector);
	if (!DetectorRow)
	{
		return;
	}

	const TSet<FPerceptionTargetId>& Overlap = DetectorRow->ComputedOverlap;
	OutEmitters.Reserve(Overlap.Num());
	for (const FPerceptionTargetId& EmitterId : Overlap)
	{
		// An emitter whose row has gone is dropped rather than handed on, so every element resolves.
		if (const FIntPoint* Loc = EmitterRows.Find(EmitterId))
		{
			const FPerceptionSpatialEmitterRow* Row = FindEmitterRow(EmitterSegments, *Loc);
			if (Row && Row->Target.IsValid())
			{
				OutEmitters.Add(Row->Target);
			}
		}
	}
}
