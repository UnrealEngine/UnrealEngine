// Copyright Epic Games, Inc. All Rights Reserved.

#include "RL5SharedRig.h"

#include "DNA3Asset.h"
#include "DNA3Image.h"
#include "DNA3Module.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreDelegates.h"
#include "RL5ImageExtension.h"
#include "RL5MeshMapping.h"
#include "RL5Configuration.h"
#include "RL5Module.h"
#include "RL5Residency.h"
#include "RL5RigLogic.h"
#include "RL5Settings.h"
#include "RL5StepSeconds.h"
#include "Engine/World.h"
#include "Stats/Stats.h"
#include "UObject/UObjectGlobals.h"

#if WITH_EDITOR
#include "AssetCompilingManager.h"
#include "AsyncCompilationHelpers.h"
#include "IAssetCompilingManager.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Internationalization/Text.h"
#endif

#include <atomic>

#include UE_INLINE_GENERATED_CPP_BY_NAME(RL5SharedRig)

DECLARE_CYCLE_STAT(TEXT("Residency Tick Time"), STAT_RigLogic5_ResidencyTickTime, STATGROUP_RigLogic5);
// As the last Advance of the residencies left them.
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Resident Rig Count"), STAT_RigLogic5_ResidentRigCount, STATGROUP_RigLogic5);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Task In Flight Count"), STAT_RigLogic5_TaskInFlightCount, STATGROUP_RigLogic5);
DECLARE_MEMORY_STAT(TEXT("Resident Image Bytes"), STAT_RigLogic5_ResidentImageBytes, STATGROUP_RigLogic5);

namespace UE::RL5Module::Private
{
	// Each read where a residency is made: a residency keeps the policy it was made with.
	static TAutoConsoleVariable<FString> CVarResidencyPolicy(
		TEXT("a.RigLogic5.ResidencyPolicy"),
		TEXT(""),
		TEXT("The residency policy of every DNA3 asset's rig made from here on; empty: each asset's own.\n")
		TEXT("OnDemand: the LOD in use and every coarser LOD; a finer LOD arrives when a character's mesh LOD comes in use.\n")
		TEXT("Eager: every LOD at the first use, whatever LOD is in use; no LOD arrives later."),
		ECVF_Default);

	static TAutoConsoleVariable<FString> CVarEvictionPolicy(
		TEXT("a.RigLogic5.EvictionPolicy"),
		TEXT(""),
		TEXT("The eviction policy of every DNA3 asset's rig made from here on, none under Eager; empty: each asset's own.\n")
		TEXT("Never: a rig's LODs stay resident while it stands.\n")
		TEXT("WhenUnused: the LODs finer than every LOD in use are evicted a.RigLogic5.ResidencyEvictionDelay seconds behind the last frame they were in use."),
		ECVF_Default);

	static int64 ResidencyPolicyOverride()
	{
		return EnumeratorValueOf(*StaticEnum<EDNA3ResidencyPolicy>(), CVarResidencyPolicy.GetValueOnGameThread());
	}

	static EDNA3ResidencyPolicy ResidencyPolicyOf(const UDNA3Asset& Asset)
	{
		const int64 Override = ResidencyPolicyOverride();
		return Override == INDEX_NONE ? Asset.ResidencyPolicy : static_cast<EDNA3ResidencyPolicy>(Override);
	}

	// Never where the residency policy resolves to Eager and a console variable has a say in either: none brings an
	// eviction beside Eager, so only a pair stored on the asset reaches the residency's ensure.
	static EDNA3EvictionPolicy EvictionPolicyOf(const UDNA3Asset& Asset)
	{
		const int64 Override = EnumeratorValueOf(*StaticEnum<EDNA3EvictionPolicy>(), CVarEvictionPolicy.GetValueOnGameThread());
		if (ResidencyPolicyOf(Asset) == EDNA3ResidencyPolicy::Eager && (Override != INDEX_NONE || ResidencyPolicyOverride() != INDEX_NONE))
		{
			return EDNA3EvictionPolicy::Never;
		}
		return Override == INDEX_NONE ? Asset.EvictionPolicy : static_cast<EDNA3EvictionPolicy>(Override);
	}
}

#if WITH_EDITOR
namespace UE::RL5Module::Private
{
	// The rigs whose task is in flight, as the engine's asset compiling manager counts and finishes them; game thread.
	// A pump takes every ended task that changes no standing rig, so pumping until none remain leaves the first rigs
	// standing. Only a first use is counted: an arrival changes a standing rig and an unload makes none, so no loop on the
	// count waits for a take a pump may not make. FinishAllCompilation finishes every residency, arrivals included where
	// no world is inside its tick; FinishCompilationForObjects is not overridden: a rig is no asset's compile state.
	class FRigCompilingManager final : public IAssetCompilingManager
	{
	public:
		explicit FRigCompilingManager(URL5SharedRigs& InRigs)
			: Rigs(InRigs)
			, Notification(GetAssetNameFormat())
		{
		}

		virtual FName GetAssetTypeName() const override
		{
			return TEXT("RigLogic5-Rig");
		}

		virtual FTextFormat GetAssetNameFormat() const override
		{
			return NSLOCTEXT("RL5SharedRigs", "RigNameFormat", "{0}|plural(one=RigLogic 5 Rig,other=RigLogic 5 Rigs)");
		}

		virtual TArrayView<FName> GetDependentTypeNames() const override
		{
			return TArrayView<FName>();
		}

		// Any thread, as the engine's own managers answer it: off the game thread (a stage monitor's frame provider asks
		// there) the count the game thread last recorded, with no walk of the residencies.
		virtual int32 GetNumRemainingAssets() const override
		{
			return IsInGameThread() ? CountFirstUsesInFlight() : NumRemainingAssets.load(std::memory_order_relaxed);
		}

		// At each frame's end and each pump and finish of the engine's.
		void RecordNumRemainingAssets()
		{
			NumRemainingAssets.store(CountFirstUsesInFlight(), std::memory_order_relaxed);
		}

		// The residencies are walked as they stood at the call: a load a task wait pumps may add one.
		virtual void FinishAllCompilation() override
		{
			check(IsInGameThread());
			const double NowSeconds = FPlatformTime::Seconds();
			const TOptional<FRL5FrameEnd> FrameEnd = Rigs.MakeFrameEnd();
			TArray<TSharedRef<FRL5Residency>> Residencies;
			Rigs.Residencies.GenerateValueArray(Residencies);
			for (const TSharedRef<FRL5Residency>& Each : Residencies)
			{
				Each->Finish(NowSeconds, FrameEnd.GetPtrOrNull());
			}
			RecordNumRemainingAssets();
			Notification.Update(NumRemainingAssets.load(std::memory_order_relaxed));
		}

		virtual void Shutdown() override
		{
			check(IsInGameThread());
			TArray<TSharedRef<FRL5Residency>> Residencies;
			Rigs.Residencies.GenerateValueArray(Residencies);
			Residencies.Append(Rigs.PendingRelease);
			for (const TSharedRef<FRL5Residency>& Each : Residencies)
			{
				Each->WaitForTask();
			}
		}

	protected:
		// bLimitExecutionTime is not read: a take is a move and a short walk, and the rigs are few.
		virtual void ProcessAsyncTasks(bool bLimitExecutionTime) override
		{
			check(IsInGameThread());
			const double NowSeconds = FPlatformTime::Seconds();
			for (const TPair<TObjectKey<const UDNA3Asset>, TSharedRef<FRL5Residency>>& Each : Rigs.Residencies)
			{
				Each.Value->TakeCompletedTask(NowSeconds, nullptr);
			}
			RecordNumRemainingAssets();
			Notification.Update(NumRemainingAssets.load(std::memory_order_relaxed));
		}

	private:
		int32 CountFirstUsesInFlight() const
		{
			check(IsInGameThread());
			int32 NumTasks = 0;
			for (const TPair<TObjectKey<const UDNA3Asset>, TSharedRef<FRL5Residency>>& Each : Rigs.Residencies)
			{
				NumTasks += Each.Value->HasFirstUseInFlight() ? 1 : 0;
			}
			return NumTasks;
		}

		URL5SharedRigs& Rigs;
		FAsyncCompilationNotification Notification;
		// Atomic, as a thread the engine owns reads it while the game thread, its one writer, records it.
		std::atomic<int32> NumRemainingAssets{0};
	};
}
#endif

TValueOrError<TSharedRef<FRL5SharedRig>, rl5::Result> FRL5SharedRig::Create(const FDNA3LockedImage& Locked, const FRL5Configuration& Configuration, FRL5RigLOD FirstLOD, TArray<FFragmentLODs>&& FragmentLODs, const FDNA3LODLimit* LODLimit, TFunction<void(double CreateSeconds, double NamesSeconds)> OnTimed)
{
	using namespace UE::RL5Module::Private;

	const uint64 CreateCycles = FPlatformTime::Cycles64();
	TValueOrError<TSharedRef<FRL5RigLogic>, rl5::Result> Made = FRL5RigLogic::Create(Locked, Configuration);
	const double CreateSeconds = SecondsSince(CreateCycles);
	if (Made.HasError())
	{
		if (OnTimed)
		{
			OnTimed(CreateSeconds, 0.0);
		}
		return MakeError(Made.StealError());
	}
	const TSharedRef<FRL5RigLogic> Rig = Made.StealValue();
	// The library's verdict, within the window, as an arrival takes it: a LOD with no plan evaluates nothing. None of the
	// window resident: no rig, NotResident. The window ends at the limit's coarsest: no coarser LOD's own units are fetched.
	const uint32 NumLODs = Rig->GetLibraryRig().lods();
	const FDNA3LODLimit Limit = (LODLimit != nullptr ? *LODLimit : FDNA3LODLimit()).HeldTo(NumLODs);
	const uint32 EndLOD = FMath::Min(Limit.Coarsest + 1u, NumLODs);
	const uint32 WindowFirstLOD = FMath::Min(FirstLOD.Value, Limit.Coarsest);
	uint32 RigFirstLOD = EndLOD;
	while (RigFirstLOD > WindowFirstLOD && Rig->GetLibraryRig().resident(RigFirstLOD - 1u))
	{
		--RigFirstLOD;
	}
	if (RigFirstLOD == EndLOD)
	{
		if (OnTimed)
		{
			OnTimed(CreateSeconds, 0.0);
		}
		return MakeError(rl5::Result(rl5::Status::NotResident));
	}
	const uint64 NamesCycles = FPlatformTime::Cycles64();
	FRL5RigNames Names = FRL5RigNames::Read(Locked, NumLODs, Configuration.Composition);
	if (OnTimed)
	{
		OnTimed(CreateSeconds, SecondsSince(NamesCycles));
	}
	return MakeValue(TSharedRef<FRL5SharedRig>(new FRL5SharedRig(Rig, MoveTemp(Names), RigFirstLOD, Limit, MoveTemp(FragmentLODs))));
}

FRL5SharedRig::FRL5SharedRig(const TSharedRef<FRL5RigLogic>& InRig, FRL5RigNames&& InNames, uint32 InFirstLOD, const FDNA3LODLimit& InLODLimit, TArray<FFragmentLODs>&& InFragmentLODs)
	: Rig(InRig)
	, Names(MoveTemp(InNames))
	, FirstLOD(InFirstLOD)
	, LODLimit(InLODLimit)
	, FragmentLODs(MoveTemp(InFragmentLODs))
{
}

FRL5SharedRig::~FRL5SharedRig()
{
	ForTestRecord([](const TSharedRef<FRL5ReleaseCounts>& Record) { Record->NumRigsDestroyedOnTheGameThread += IsInGameThread() ? 1u : 0u; });
}

const FRL5RigLogic& FRL5SharedRig::GetRigLogic() const
{
	return *Rig;
}

FRL5RigLOD FRL5SharedRig::GetFirstLOD() const
{
	return FRL5RigLOD{FirstLOD};
}

const FDNA3LODLimit& FRL5SharedRig::GetLODLimit() const
{
	return LODLimit;
}

FRL5PublishedMapping FRL5SharedRig::GetMapping(const USkeletalMesh& Mesh, ERL5NameCheck NameCheck)
{
	check(IsInGameThread());
	if (const FRL5PublishedMapping* Found = Holders.Find(TObjectKey<const USkeletalMesh>(&Mesh)); Found != nullptr && Found->Mesh->IsCurrent(Mesh, NameCheck))
	{
		return *Found;
	}
	return AddHolder(Mesh, FRL5MeshCapture::Read(Mesh), nullptr);
}

FRL5PublishedMapping& FRL5SharedRig::AddHolder(const USkeletalMesh& Mesh, const TSharedRef<const FRL5MeshCapture>& Capture, const TSharedPtr<const FRL5MeshMapping>& Mapping)
{
	check(IsInGameThread());
	FRL5PublishedMapping& Holder = Holders.FindOrAdd(TObjectKey<const USkeletalMesh>(&Mesh));
	FRL5Residency::ReleaseOnAWorker(*this, MoveTemp(Holder.Mesh), MoveTemp(Holder.Mapping));
	Holder.Mapping = Mapping;
	Holder.Mesh = Capture;
	Holder.SkeletonFrame.Reset();
	if (!Mapping.IsValid())
	{
		bHolderAddedUnmapped = true;
	}
	return Holder;
}

bool FRL5SharedRig::Purge()
{
	bool bDropped = false;
	for (auto It = Holders.CreateIterator(); It; ++It)
	{
		if (It->Key.ResolveObjectPtr() == nullptr)
		{
			FRL5Residency::ReleaseOnAWorker(*this, MoveTemp(It->Value.Mesh), MoveTemp(It->Value.Mapping));
			It.RemoveCurrent();
			bDropped = true;
		}
	}
	return bDropped;
}

FRL5RigLogic& FRL5SharedRig::GetRigLogic(const FRL5FrameEnd&)
{
	check(IsInGameThread());
	return *Rig;
}

void URL5SharedRigs::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	PostGarbageCollect = FCoreUObjectDelegates::GetPostGarbageCollect().AddUObject(this, &URL5SharedRigs::OnPostGarbageCollect);
	EndFrame = FCoreDelegates::OnEndFrame.AddUObject(this, &URL5SharedRigs::OnEndFrame);
	WorldTickStart = FWorldDelegates::OnWorldTickStart.AddUObject(this, &URL5SharedRigs::OnWorldTickStart);
	WorldTickEnd = FWorldDelegates::OnWorldTickEnd.AddUObject(this, &URL5SharedRigs::OnWorldTickEnd);
#if STATS
	MemoryResources = FDNA3Module::Get().GetMemoryResources();
	ImageAllocatedBytesStat = FDynamicStats::CreateMemoryStatId<FStatGroup_STATGROUP_RigLogic5>(FName(TEXT("Image Allocated Bytes")));
	RigAllocatedBytesStat = FDynamicStats::CreateMemoryStatId<FStatGroup_STATGROUP_RigLogic5>(FName(TEXT("Rig Allocated Bytes")));
	InstanceAllocatedBytesStat = FDynamicStats::CreateMemoryStatId<FStatGroup_STATGROUP_RigLogic5>(FName(TEXT("Instance Allocated Bytes")));
#endif
#if WITH_EDITOR
	CompilingManager = MakePimpl<UE::RL5Module::Private::FRigCompilingManager>(*this);
	FAssetCompilingManager::Get().RegisterManager(CompilingManager.Get());
#endif
}

void URL5SharedRigs::Deinitialize()
{
#if WITH_EDITOR
	FAssetCompilingManager::Get().UnregisterManager(CompilingManager.Get());
	CompilingManager.Reset();
#endif
	FWorldDelegates::OnWorldTickEnd.Remove(WorldTickEnd);
	FWorldDelegates::OnWorldTickStart.Remove(WorldTickStart);
	FCoreDelegates::OnEndFrame.Remove(EndFrame);
	FCoreUObjectDelegates::GetPostGarbageCollect().Remove(PostGarbageCollect);
	// At exit the game thread waits for each task in flight, its reads included, and ends its result here: the game
	// thread runs no batch's callback at exit, and a task a residency's end hands it would run at no later frame.
	TArray<TSharedRef<FRL5Residency>> Ending;
	Residencies.GenerateValueArray(Ending);
	Ending.Append(PendingRelease);
	// An arrival's reservations are discarded under it: no world ticks at exit.
	const TOptional<FRL5FrameEnd> FrameEnd = MakeFrameEnd();
	for (const TSharedRef<FRL5Residency>& Each : Ending)
	{
		Each->WaitForTask();
		// Joined here, so the join inside the release finds no task and the arrival's result is released.
		Each->JoinEvaluations();
		Each->ReleaseCompletedTask(FrameEnd.GetPtrOrNull());
	}
	Ending.Empty();
	Residencies.Empty();
	PendingRelease.Empty();
	FRL5Residency::WaitForReleases();
#if STATS
	MemoryResources.Reset();
#endif
	Super::Deinitialize();
}

TSharedPtr<FRL5Residency> URL5SharedRigs::GetResidency(UDNA3Asset& Asset)
{
#if WITH_EDITOR
	return GetResidency(Asset, GetTargetPlatformManagerRef().GetRunningTargetPlatform());
#else
	return GetResidency(Asset, nullptr);
#endif
}

TSharedPtr<FRL5Residency> URL5SharedRigs::GetResidency(UDNA3Asset& Asset, const ITargetPlatform* Running)
{
	check(IsInGameThread());
	ForTestRecord([](FTestRecord& Record) { ++Record.NumResidencyLookups; });
	const TSharedPtr<FDNA3Image> Image = Asset.GetImage();
	const TObjectKey<const UDNA3Asset> Key(&Asset);
	if (const TSharedRef<FRL5Residency>* Found = Residencies.Find(Key))
	{
		if ((*Found)->GetImage() == Image && (*Found)->GetComposition() == Asset.GetComposition())
		{
			return *Found;
		}
		QueueForRelease(*Found);
		Residencies.Remove(Key);
	}
	// No residency stands for no image.
	if (!Image.IsValid())
	{
		return nullptr;
	}
	const TOptional<FRL5Configuration> Configuration = FRL5Configuration::OfAsset(Asset, Running);
	if (!Configuration.IsSet())
	{
		UE_LOGF(LogRL5, Error, "%ls: no rig is made: the asset carries no configuration a cook resolved for its platform: cook it again", *Asset.GetPathName());
		return nullptr;
	}
	// Compiled units cooked under other DNA3 unit declarations are not restored: the designed path is the rig compiled
	// from the source units the package holds, so a Log line, not a warning.
	rl5::UnitRepresentation Representation = UE::RL5Module::Private::RepresentationPolicy();
	const TOptional<uint64> CookedDeclarations = Asset.GetSchemaFingerprint();
	const uint64 Declarations = UE::DNA3Module::SchemaFingerprint();
	if (Representation == rl5::UnitRepresentation::Compiled && CookedDeclarations.IsSet() && CookedDeclarations.GetValue() != Declarations)
	{
		UE_LOGF(LogRL5, Log, "%ls: cooked under other DNA3 unit declarations (schema fingerprint %llu) than this build reads (%llu): no compiled unit is restored, the rig compiles from source",
			*Asset.GetPathName(), static_cast<unsigned long long>(CookedDeclarations.GetValue()), static_cast<unsigned long long>(Declarations));
		Representation = rl5::UnitRepresentation::Source;
	}
	const FDNA3LODLimit LODLimit = Asset.GetLODLimit();
	return Residencies.Add(Key, FRL5Residency::Create(Image.ToSharedRef(), Configuration.GetValue(), UE::RL5Module::Private::ResidencyPolicyOf(Asset),
		UE::RL5Module::Private::EvictionPolicyOf(Asset), Representation, Asset.GetPathName(), &LODLimit));
}

const FRL5Residency* URL5SharedRigs::FindResidency(const UDNA3Asset& Asset) const
{
	check(IsInGameThread());
	const TSharedRef<FRL5Residency>* Found = Residencies.Find(TObjectKey<const UDNA3Asset>(&Asset));
	return Found != nullptr ? &Found->Get() : nullptr;
}

void URL5SharedRigs::ListResidencies(FOutputDevice& Output) const
{
	check(IsInGameThread());
	const auto ListOne = [&Output](const FRL5Residency& Residency, const TCHAR* State)
	{
		const int32 FinestInUse = Residency.GetStats().FinestMeshLODInUse;
		const FString InUse = FinestInUse == INDEX_NONE ? FString(TEXT("none"))
			: FinestInUse == FRL5Residency::CoarsestLOD ? FString(TEXT("the coarsest")) : FString::FromInt(FinestInUse);
		const TSharedPtr<FRL5SharedRig> Rig = Residency.GetRig().Rig;
		FString Resident(TEXT("no rig"));
		if (Rig.IsValid())
		{
			const rl5::Stats Kernels = Rig->GetRigLogic().GetStats(nullptr);
			Resident = FString::Printf(TEXT("from LOD %u, instruction set %s, floating point type %s"), Rig->GetFirstLOD().Value,
				*StaticEnum<ERL5InstructionSet>()->GetNameStringByValue(static_cast<int64>(Kernels.instructionSet)),
				static_cast<int64>(Kernels.floatingPointType) == static_cast<int64>(ERL5FloatingPointType::Float) ? TEXT("Float") : TEXT("HalfFloat"));
		}
		Output.Logf(TEXT("%s%s: policy %s, eviction %s, representation %s, finest LOD in use %s, resident %s"), *Residency.GetName(), State,
			*StaticEnum<EDNA3ResidencyPolicy>()->GetNameStringByValue(static_cast<int64>(Residency.GetPolicy())),
			*StaticEnum<EDNA3EvictionPolicy>()->GetNameStringByValue(static_cast<int64>(Residency.GetEviction())),
			Residency.GetRepresentation() == rl5::UnitRepresentation::Compiled ? TEXT("Compiled") : TEXT("Source"), *InUse, *Resident);
	};
	for (const TPair<TObjectKey<const UDNA3Asset>, TSharedRef<FRL5Residency>>& Each : Residencies)
	{
		ListOne(*Each.Value, TEXT(""));
	}
	for (const TSharedRef<FRL5Residency>& Each : PendingRelease)
	{
		ListOne(*Each, TEXT(" (pending release)"));
	}
}

void URL5SharedRigs::AdvanceFrameEnd(double NowSeconds)
{
	SCOPE_CYCLE_COUNTER(STAT_RigLogic5_ResidencyTickTime);
	const TOptional<FRL5FrameEnd> FrameEnd = MakeFrameEnd();
	AdvanceResidencies(NowSeconds, FrameEnd.GetPtrOrNull());
	// Behind every Advance, over the live map, a residency added during the walk included: no game code runs from here to
	// the return.
	for (const TPair<TObjectKey<const UDNA3Asset>, TSharedRef<FRL5Residency>>& Each : Residencies)
	{
		Each.Value->OnEndFrame(NowSeconds);
	}
#if WITH_EDITOR
	CompilingManager.Get()->RecordNumRemainingAssets();
#endif
}

TOptional<FRL5FrameEnd> URL5SharedRigs::MakeFrameEnd() const
{
	check(IsInGameThread());
	return WorldsInTick == 0 ? TOptional<FRL5FrameEnd>(FRL5FrameEnd()) : TOptional<FRL5FrameEnd>();
}

void URL5SharedRigs::OnWorldTickStart(UWorld*, ELevelTick, float)
{
	++WorldsInTick;
}

void URL5SharedRigs::OnWorldTickEnd(UWorld*, ELevelTick, float)
{
	// A tick that started before the subsystem listened ends with nothing counted.
	WorldsInTick = FMath::Max(WorldsInTick - 1, 0);
}

void URL5SharedRigs::AdvanceResidencies(double NowSeconds, const FRL5FrameEnd* FrameEnd)
{
	check(IsInGameThread());
	// A residency pending release hands its locked image back at the first frame's end behind its task, ahead of the
	// moves of a residency waiting for it, and with no frame end where nothing else holds its rig. Both walks are over
	// copies, as the post-evaluation a move's join runs may bind a component, and a Bind may add a residency.
	const TArray<TSharedRef<FRL5Residency>, TInlineAllocator<32>> Pending(PendingRelease);
	for (const TSharedRef<FRL5Residency>& Each : Pending)
	{
		if (FrameEnd != nullptr || !Each->IsRigHeld())
		{
			Each->ReleaseCompletedTask(FrameEnd);
		}
	}
	TArray<TSharedRef<FRL5Residency>, TInlineAllocator<32>> Standing;
	Residencies.GenerateValueArray(Standing);
	for (const TSharedRef<FRL5Residency>& Each : Standing)
	{
		Each->Advance(NowSeconds, FrameEnd);
	}
	PendingRelease.RemoveAll([](const TSharedRef<FRL5Residency>& Residency)
	{
		// A rig a task made and nothing took is the task's alone.
		return (!Residency->HasTaskInFlight() || Residency->IsTaskComplete()) && !Residency->GetImage()->HasFetchInFlight() && !Residency->IsRigHeld();
	});
#if STATS
	int32 NumRigs = 0;
	int32 NumTasks = 0;
	uint64 NumBytes = 0;
	for (const TPair<TObjectKey<const UDNA3Asset>, TSharedRef<FRL5Residency>>& Each : Residencies)
	{
		NumRigs += Each.Value->GetRig().Rig.IsValid() ? 1 : 0;
		NumTasks += Each.Value->HasTaskInFlight() ? 1 : 0;
		NumBytes += Each.Value->GetResidentSize();
	}
	// A residency pending release whose image is locked adds the count it last took.
	for (const TSharedRef<FRL5Residency>& Each : PendingRelease)
	{
		Each->RecordResidentSize();
		NumBytes += Each->GetResidentSize();
	}
	SET_DWORD_STAT(STAT_RigLogic5_ResidentRigCount, NumRigs);
	SET_DWORD_STAT(STAT_RigLogic5_TaskInFlightCount, NumTasks);
	SET_MEMORY_STAT(STAT_RigLogic5_ResidentImageBytes, NumBytes);
	SET_MEMORY_STAT_FName(ImageAllocatedBytesStat.GetName(), MemoryResources->Get(EDNA3MemoryCategory::Image)->GetCount().LiveBytes);
	SET_MEMORY_STAT_FName(RigAllocatedBytesStat.GetName(), MemoryResources->Get(EDNA3MemoryCategory::Rig)->GetCount().LiveBytes);
	SET_MEMORY_STAT_FName(InstanceAllocatedBytesStat.GetName(), MemoryResources->Get(EDNA3MemoryCategory::Instance)->GetCount().LiveBytes);
#endif
}

void URL5SharedRigs::OnEndFrame()
{
	AdvanceFrameEnd(FPlatformTime::Seconds());
}

void URL5SharedRigs::OnPostGarbageCollect()
{
	for (auto It = Residencies.CreateIterator(); It; ++It)
	{
		if (It->Key.ResolveObjectPtr() == nullptr)
		{
			QueueForRelease(It->Value);
			It.RemoveCurrent();
		}
		else
		{
			It->Value->Purge();
		}
	}
}

void URL5SharedRigs::QueueForRelease(const TSharedRef<FRL5Residency>& Residency)
{
	Residency->AdvanceBindGeneration();
	PendingRelease.Add(Residency);
}
