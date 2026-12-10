// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "MetasoundOperatorCacheSubsystem.h"

#include "Async/Async.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "Engine/World.h"
#include "Interfaces/IPluginManager.h"
#include "MetasoundAssetBase.h"
#include "MetasoundAssetManager.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundGenerator.h"
#include "MetasoundGeneratorModule.h"
#include "MetasoundOperatorCache.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CsvProfiler.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetasoundOperatorCacheSubsystem)

namespace Metasound::OperatorCachePrivate
{
	void ReconcileAllCacheSubsystems();

	static FConsoleVariableDelegate MakeReconcileOnChangeDelegate()
	{
		return FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
			{
				ReconcileAllCacheSubsystems();
			});
	}

	static bool bOperatorPrecacheEnabled = true;
	static FAutoConsoleVariableRef CVarOperatorPrecacheEnabled(
		TEXT("au.MetaSound.OperatorCache.EnablePrecache"),
		bOperatorPrecacheEnabled,
		TEXT("If precaching metasound operators via the UMetaSoundCacheSubsystem is enabled."),
		MakeReconcileOnChangeDelegate()
	);

	static bool bRetainOperatorsEnabled = true;
	static FAutoConsoleVariableRef CVarRetainOperatorsEnabled(
		TEXT("au.MetaSound.OperatorCache.EnableRequests"),
		bRetainOperatorsEnabled,
		TEXT("If UMetaSoundCacheSubsystem::RetainOperators handles keep operators in the pool. Temporary: removed once the API leaves Experimental."),
		MakeReconcileOnChangeDelegate()
	);

	static int32 OperatorCacheMaxInstancesPerGraph = 0;
	static FAutoConsoleVariableRef CVarOperatorCacheMaxInstancesPerGraph(
		TEXT("au.MetaSound.OperatorCache.MaxInstancesPerGraph"),
		OperatorCacheMaxInstancesPerGraph,
		TEXT("Most instances RetainOperators handles keep in the pool for any one graph. 0 means no global cap. Temporary: removed once the API leaves Experimental."),
		MakeReconcileOnChangeDelegate()
	);

	CSV_DEFINE_CATEGORY(MetaSound_OperatorCacheRequests, true);

	struct FRetainedGraph
	{
		/** Requested count after caps. The pool retains this many pooled operators. */
		int32 NumRetained = 0;
	};

	/** A sound precached through PrecacheMetaSound or TouchOrPrecacheMetaSound. */
	struct FManualPrecache
	{
		/** Graph the sound plays. Invalid if it has none, or while it is unregistered. */
		Frontend::FGraphRegistryKey RegistryKey;
		TOptional<FOperatorSettings> OperatorSettings;

		/** Largest instance count any caller asked for. InvalidateGraph rebuilds this many. */
		int32 NumInstances = 0;
	};

	TOptional<FOperatorPoolEntryID> MakeEntryID(const Frontend::FGraphRegistryKey& InRegistryKey, const TOptional<FOperatorSettings>& InOperatorSettings)
	{
		// The graph's instance ID is its asset class ID, and the registry key's class name is that ID.
		FGuid GraphInstanceID;
		if (InRegistryKey.IsValid() && InOperatorSettings.IsSet() && FGuid::Parse(InRegistryKey.NodeKey.ClassName.Name.ToString(), GraphInstanceID))
		{
			return FOperatorPoolEntryID(GraphInstanceID, InOperatorSettings.GetValue());
		}

		return { };
	}

	bool IsAlive(const UObject* InObject)
	{
		return IsValid(InObject) && !InObject->IsUnreachable() && !InObject->HasAnyFlags(RF_BeginDestroyed | RF_FinishDestroyed);
	}

	struct FRequestState
	{
		TMap<FOperatorPoolEntryID, FRetainedGraph> RetainedGraphs;

		/** Soft paths only, so a precache record never keeps its sound loaded. */
		TMap<FSoftObjectPath, FManualPrecache> ManualPrecaches;

		/** Entries with requests waiting on a manual precache. Each entry is logged once. */
		TSet<FOperatorPoolEntryID> ManuallyOverriddenEntries;

		FDelegateHandle PluginUnmountedHandle;

		static void ReconcileAllSubsystems()
		{
			FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
			if (!DeviceManager)
			{
				return;
			}

			for (FAudioDevice* AudioDevice : DeviceManager->GetAudioDevices())
			{
				if (UMetaSoundCacheSubsystem* Subsystem = AudioDevice ? AudioDevice->GetSubsystem<UMetaSoundCacheSubsystem>() : nullptr)
				{
					Subsystem->ReconcileAllEntries();
				}
			}
		}
	};

	void ReconcileAllCacheSubsystems()
	{
		if (IsInGameThread())
		{
			FRequestState::ReconcileAllSubsystems();
		}
		else
		{
			AsyncTask(ENamedThreads::GameThread, []()
				{
					FRequestState::ReconcileAllSubsystems();
				});
		}
	}

	bool AreRetainedOperatorsEnabled()
	{
		return bOperatorPrecacheEnabled && bRetainOperatorsEnabled;
	}

	TOptional<FGeneratorInitParams> CreateInitParams(UMetaSoundSource& InMetaSound, const FSoundGeneratorInitParams& InParams)
	{
		using namespace Metasound::Frontend;
		using namespace Metasound::Engine;
		using namespace Metasound::SourcePrivate;

		// Dynamic MetaSounds cannot be precached
		if (InMetaSound.IsDynamic())
		{
			return { };
		}

		FOperatorSettings InSettings = InMetaSound.GetOperatorSettings(static_cast<FSampleRate>(InParams.SampleRate));
		FMetasoundEnvironment Environment = InMetaSound.CreateEnvironment(InParams);

		FOperatorBuilderSettings BuilderSettings = FOperatorBuilderSettings::GetDefaultSettings();
		// Graph analyzer currently only enabled for preview sounds (but can theoretically be supported for all sounds)
		BuilderSettings.bPopulateInternalDataReferences = InParams.bIsPreviewSound;

		// Resolve format and channel count via the centralized method on UMetaSoundSource.
		// Empty default parameters — precaching has no runtime parameter overrides.
		const UMetaSoundSource::FResolvedSourceFormat ResolvedFormat = InMetaSound.ResolveSourceFormatAndNumChannels(InParams, {}, Environment);
		if (ResolvedFormat.NumChannels == INDEX_NONE)
		{
			return {};
		}

		return FGeneratorInitParams
		{
			.OperatorSettings = InSettings,
			.BuilderSettings = MoveTemp(BuilderSettings),
			.Graph = { }, // Will be retrieved from the FrontEnd Registry in FOperatorPool::BuildAndAddOperator()
			.Environment = Environment,
			.AudioOutputNames = InMetaSound.GetOutputAudioChannelOrder(),
			.bBuildSynchronous = true,
			.AssetPath = FTopLevelAssetPath(&InMetaSound),
			.SourceFormatName = ResolvedFormat.SourceFormatName,
		};
	}

	UMetaSoundCacheSubsystem* FindCacheSubsystemForWorld(UWorld* InWorld)
	{
		if (!InWorld)
		{
			return nullptr;
		}

		const FAudioDeviceHandle AudioDevice = InWorld->GetAudioDevice();
		return AudioDevice.IsValid() ? AudioDevice->GetSubsystem<UMetaSoundCacheSubsystem>() : nullptr;
	}

#if UE_METASOUND_OPERATOR_CACHE_DEBUG_ENABLED
	static FAutoConsoleCommandWithWorld CommandDumpRetainedOperators(
		TEXT("au.MetaSound.OperatorCache.Dump"),
		TEXT("Logs this world's audio device's retained MetaSound operators, manual precaches and every retained pool entry."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* InWorld)
			{
				if (const UMetaSoundCacheSubsystem* Subsystem = FindCacheSubsystemForWorld(InWorld))
				{
					Subsystem->DumpRetainedOperatorsToLog();
				}
			}));

	FSoftObjectPath ParseDebugSoundPath(const FString& InPath)
	{
		FSoftObjectPath SoundPath(InPath);
		if (SoundPath.GetAssetName().IsEmpty() && FPackageName::IsValidLongPackageName(InPath))
		{
			SoundPath = FSoftObjectPath(FString::Printf(TEXT("%s.%s"), *InPath, *FPackageName::GetShortName(InPath)));
		}
		return SoundPath;
	}

	static FAutoConsoleCommandWithWorldAndArgs CommandRetainOperators(
		TEXT("au.MetaSound.OperatorCache.Retain"),
		TEXT("Retains operators for a MetaSound, as a gameplay caller would. Repeating it for the same path replaces the handle. Args: <MetaSoundPath> [NumInstances, default 1] [MaxGraphInstances, default 0 for no cap]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& InArgs, UWorld* InWorld)
			{
				UMetaSoundCacheSubsystem* Subsystem = FindCacheSubsystemForWorld(InWorld);
				if (!Subsystem || InArgs.IsEmpty())
				{
					return;
				}

				const int32 NumInstances = InArgs.Num() > 1 ? FCString::Atoi(*InArgs[1]) : 1;
				const int32 MaxGraphInstances = InArgs.Num() > 2 ? FCString::Atoi(*InArgs[2]) : 0;
				Subsystem->AddDebugRetainHandle(ParseDebugSoundPath(InArgs[0]), NumInstances, MaxGraphInstances);
			}));

	static FAutoConsoleCommandWithWorldAndArgs CommandReleaseRetainedOperators(
		TEXT("au.MetaSound.OperatorCache.Release"),
		TEXT("Releases handles made with au.MetaSound.OperatorCache.Retain. Args: <MetaSoundPath>, or none to release all."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& InArgs, UWorld* InWorld)
			{
				if (UMetaSoundCacheSubsystem* Subsystem = FindCacheSubsystemForWorld(InWorld))
				{
					Subsystem->ReleaseDebugRetainHandles(InArgs.IsEmpty() ? FSoftObjectPath() : ParseDebugSoundPath(InArgs[0]));
				}
			}));
#endif // UE_METASOUND_OPERATOR_CACHE_DEBUG_ENABLED
} // namespace Metasound::OperatorCachePrivate

namespace Metasound
{
	FRetainedOperatorsHandle::~FRetainedOperatorsHandle()
	{
		ReleaseHandle();
	}

	void FRetainedOperatorsHandle::SetNumInstances(int32 InNumInstances)
	{
		const int32 NewNumInstances = FMath::Max(InNumInstances, 0);
		if (bIsReleased || NewNumInstances == NumInstances)
		{
			return;
		}

		const int32 NumInstancesDelta = NewNumInstances - NumInstances;
		NumInstances = NewNumInstances;

		if (UMetaSoundCacheSubsystem* SubsystemPtr = Subsystem.Get())
		{
			SubsystemPtr->ChangeRequestedInstances(SoundPath, NumInstancesDelta);
		}
	}

	int32 FRetainedOperatorsHandle::GetNumInstances() const
	{
		return bIsReleased ? 0 : NumInstances;
	}

	void FRetainedOperatorsHandle::ReleaseHandle()
	{
		if (bIsReleased)
		{
			return;
		}

		bIsReleased = true;

		if (UMetaSoundCacheSubsystem* SubsystemPtr = Subsystem.Get())
		{
			SubsystemPtr->ReleaseRequest(SoundPath, NumInstances, MaxGraphInstances);
		}
	}

	FRetainedOperatorsHandle::FRetainedOperatorsHandle(UMetaSoundCacheSubsystem& InSubsystem, const FSoftObjectPath& InSoundPath, int32 InNumInstances, int32 InMaxGraphInstances)
		: Subsystem(&InSubsystem)
		, SoundPath(InSoundPath)
		, NumInstances(InNumInstances)
		, MaxGraphInstances(InMaxGraphInstances)
	{
	}
} // namespace Metasound

bool UMetaSoundCacheSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return !IsRunningDedicatedServer();
}

void UMetaSoundCacheSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	using namespace Audio;
	using namespace Metasound;

	const FMixerDevice* MixerDevice = GetMixerDevice();

	if (ensure(MixerDevice))
	{
		BuildParams.AudioDeviceID = GetAudioDeviceHandle().GetDeviceID();
		BuildParams.SampleRate = MixerDevice->GetSampleRate();
		BuildParams.AudioMixerNumOutputFrames = MixerDevice->GetNumOutputFrames();
		BuildParams.NumChannels = MixerDevice->GetNumDeviceChannels();
		BuildParams.NumFramesPerCallback = 0;
		BuildParams.InstanceID = 0;
	}

	RequestState = MakePimpl<OperatorCachePrivate::FRequestState>();
	RequestState->PluginUnmountedHandle = IPluginManager::Get().OnPluginUnmounted().AddUObject(this, &UMetaSoundCacheSubsystem::HandlePluginUnmounted);
}

void UMetaSoundCacheSubsystem::Deinitialize()
{
	using namespace Metasound;
	using namespace Metasound::OperatorCachePrivate;

#if UE_METASOUND_OPERATOR_CACHE_DEBUG_ENABLED
	DebugRetainHandles.Empty();
#endif // UE_METASOUND_OPERATOR_CACHE_DEBUG_ENABLED

	for (TPair<FSoftObjectPath, FMetaSoundRetainRequest>& Pair : Requests)
	{
		if (Pair.Value.LoadHandle.IsValid())
		{
			Pair.Value.LoadHandle->CancelHandle();
		}
	}

	if (RequestState)
	{
		IPluginManager::Get().OnPluginUnmounted().Remove(RequestState->PluginUnmountedHandle);

		if (const TSharedPtr<FOperatorPool> OperatorPool = GetOperatorPool())
		{
			for (const TPair<FOperatorPoolEntryID, FRetainedGraph>& Pair : RequestState->RetainedGraphs)
			{
				OperatorPool->SetRetainedCount(Pair.Key, 0);
			}
		}
	}

	Requests.Empty();
	RequestState.Reset();

	Super::Deinitialize();
}

void UMetaSoundCacheSubsystem::Update()
{
#if METASOUND_OPERATORCACHEPROFILER_ENABLED
	using namespace Metasound;
	if (TSharedPtr<FOperatorPool> OperatorPool = GetOperatorPool())
	{
		OperatorPool->UpdateHitRateTracker();
	}
#endif // #if METASOUND_OPERATORCACHEPROFILER_ENABLED

	using namespace Metasound::OperatorCachePrivate;

	const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
	if (DeviceManager && DeviceManager->GetMainAudioDeviceID() == BuildParams.AudioDeviceID)
	{
		CSV_CUSTOM_STAT(MetaSound_OperatorCacheRequests, Requests, NumRequestsStat.load(), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(MetaSound_OperatorCacheRequests, RequestedInstances, NumRequestedInstancesStat.load(), ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT(MetaSound_OperatorCacheRequests, CachedInstances, NumCachedInstancesStat.load(), ECsvCustomStatOp::Set);
	}
#if CSV_PROFILER
	else if (FCsvProfiler* CsvProfiler = FCsvProfiler::Get())
	{
		// Every device shares the stat names, so other devices append their ID.
		const auto RecordDeviceStat = [this, CsvProfiler](const TCHAR* InStatName, int32 InValue)
		{
			CsvProfiler->RecordCustomStat(FName(*FString::Printf(TEXT("%s@Device%u"), InStatName, BuildParams.AudioDeviceID)), CSV_CATEGORY_INDEX(MetaSound_OperatorCacheRequests), InValue, ECsvCustomStatOp::Set);
		};
		RecordDeviceStat(TEXT("Requests"), NumRequestsStat.load());
		RecordDeviceStat(TEXT("RequestedInstances"), NumRequestedInstancesStat.load());
		RecordDeviceStat(TEXT("CachedInstances"), NumCachedInstancesStat.load());
	}
#endif // CSV_PROFILER
}

TOptional<Metasound::Frontend::FGraphRegistryKey> UMetaSoundCacheSubsystem::PrecacheMetaSoundInternal(UMetaSoundSource* InMetaSound, int32 InNumInstances, bool bTouchExisting)
{
	using namespace Audio;
	using namespace Metasound;
	using namespace Metasound::Frontend;

	if (!OperatorCachePrivate::bOperatorPrecacheEnabled)
	{
		UE_LOGF(LogMetaSound, Log, "Ignoring PrecacheMetaSound request since au.MetaSound.OperatorCache.EnablePrecache is false.");
		return {};
	}

	TSharedPtr<FOperatorPool> OperatorPool = GetOperatorPool();
	if (!ensure(OperatorPool))
	{
		return {};
	}

	if (!InMetaSound)
	{
		UE_LOGF(LogMetaSound, Error, "PrecacheMetaSound called without being provided a MetaSound, ignoring request");
		return {};
	}

	if (InNumInstances < 1)
	{
		UE_LOGF(LogMetaSound, Error, "PrecacheMetaSound called with invalid NumInstances %i, ignoring request", InNumInstances);
		return {};
	}

	InMetaSound->InitResources();

	BuildParams.GraphName = InMetaSound->GetOwningAssetName();
	TOptional<FGeneratorInitParams> InitParams = OperatorCachePrivate::CreateInitParams(*InMetaSound, BuildParams);
	if (!InitParams.IsSet())
	{
		return {};
	}

	// Graph inflation may interact with cache. Need to find the same graph registry key
	// that is found when a MetaSound generator is created.
	const UMetaSoundSource&	NoninflatableSource = InMetaSound->FindFirstNoninflatableSource(InitParams->Environment, [](const UMetaSoundSource&){});

	FGuid AssetID;
	const FMetasoundFrontendClassName& ClassName = InMetaSound->GetConstDocument().RootGraph.Metadata.GetClassName();
	if (!IMetaSoundAssetManager::GetChecked().TryGetAssetIDFromClassName(ClassName, AssetID))
	{
		UE_LOGF(LogMetaSound, Warning, "Failed to retrieve MetaSoundClassName when precaching operator for MetaSound '%ls'", *InMetaSound->GetPathName());
		return {};
	}

	const FGraphRegistryKey RegistryKey = NoninflatableSource.GetGraphRegistryKey();
	TUniquePtr<FOperatorBuildData> Data = MakeUnique<FOperatorBuildData>(
		  MoveTemp(InitParams.GetValue())
		, RegistryKey
		, AssetID
		, InNumInstances
		, bTouchExisting
	);

	OperatorPool->BuildAndAddOperator(MoveTemp(Data));
	return RegistryKey;
}

void UMetaSoundCacheSubsystem::PrecacheMetaSound(UMetaSoundSource* InMetaSound, int32 InNumInstances)
{
	using namespace Metasound;

	if (InMetaSound && InNumInstances > 0 && OperatorCachePrivate::bOperatorPrecacheEnabled && RequestState)
	{
		OperatorCachePrivate::FManualPrecache& Precache = RequestState->ManualPrecaches.FindOrAdd(FSoftObjectPath(InMetaSound));
		ResolveGraph(*InMetaSound, Precache.RegistryKey, Precache.OperatorSettings);
		Precache.NumInstances = FMath::Max(Precache.NumInstances, InNumInstances);
		if (const TOptional<FOperatorPoolEntryID> EntryID = OperatorCachePrivate::MakeEntryID(Precache.RegistryKey, Precache.OperatorSettings))
		{
			ReconcileEntry(EntryID.GetValue());
		}
	}

	constexpr bool bTouchExisting = false;
	PrecacheMetaSoundInternal(InMetaSound, InNumInstances, bTouchExisting);
}

void UMetaSoundCacheSubsystem::TouchOrPrecacheMetaSound(UMetaSoundSource* InMetaSound, int32 InNumInstances)
{
	using namespace Metasound;

	if (InMetaSound && InNumInstances > 0 && OperatorCachePrivate::bOperatorPrecacheEnabled && RequestState)
	{
		OperatorCachePrivate::FManualPrecache& Precache = RequestState->ManualPrecaches.FindOrAdd(FSoftObjectPath(InMetaSound));
		ResolveGraph(*InMetaSound, Precache.RegistryKey, Precache.OperatorSettings);
		Precache.NumInstances = FMath::Max(Precache.NumInstances, InNumInstances);
		if (const TOptional<FOperatorPoolEntryID> EntryID = OperatorCachePrivate::MakeEntryID(Precache.RegistryKey, Precache.OperatorSettings))
		{
			ReconcileEntry(EntryID.GetValue());
		}
	}

	constexpr bool bTouchExisting = true;
	PrecacheMetaSoundInternal(InMetaSound, InNumInstances, bTouchExisting);
}

void UMetaSoundCacheSubsystem::RemoveCachedOperatorsForMetaSound(UMetaSoundSource* InMetaSound)
{
	using namespace Metasound;
	using namespace Metasound::Frontend;

	// Note: we're not checking the bOperatorPrecacheEnabled cvar here in case it was disable after some sounds had already been cached.
	// If nothing is cached this will do very little.

	if (!InMetaSound)
	{
		UE_LOGF(LogMetaSound, Warning, "Remove Cached Operators called without being provided a MetaSound, ignoring request");
		return;
	}

	OperatorCachePrivate::FManualPrecache RemovedPrecache;
	if (RequestState)
	{
		RequestState->ManualPrecaches.RemoveAndCopyValue(FSoftObjectPath(InMetaSound), RemovedPrecache);
	}

	if (TSharedPtr<FOperatorPool> OperatorPool = GetOperatorPool())
	{
		FGuid AssetID;
		const FMetasoundFrontendClassName& ClassName = InMetaSound->GetConstDocument().RootGraph.Metadata.GetClassName();
		if (IMetaSoundAssetManager::GetChecked().TryGetAssetIDFromClassName(ClassName, AssetID))
		{
			OperatorPool->RemoveOperatorsWithAssetClassID(AssetID);
		}
		else
		{
			UE_LOGF(LogMetaSound, Warning, "Failed to retrieve MetaSoundClassName when removing cached operator for MetaSound '%ls'", *InMetaSound->GetPathName());
		}
	}

	// RemoveOperatorsWithAssetClassID ignores retained counts. Reconciling rebuilds retained entries and resumes requests waiting on the removed precache.
	if (const TOptional<FOperatorPoolEntryID> EntryID = OperatorCachePrivate::MakeEntryID(RemovedPrecache.RegistryKey, RemovedPrecache.OperatorSettings))
	{
		ReconcileEntry(EntryID.GetValue());
	}
	ReconcileAllEntries();
}

TSharedPtr<Metasound::FRetainedOperatorsHandle> UMetaSoundCacheSubsystem::RetainOperators(const TSoftObjectPtr<UMetaSoundSource>& InMetaSound, int32 InNumInstances, int32 InMaxGraphInstances)
{
	using namespace Metasound;

	if (InMetaSound.IsNull())
	{
		return nullptr;
	}

	const int32 NumInstances = FMath::Max(InNumInstances, 0);
	const int32 MaxGraphInstances = FMath::Max(InMaxGraphInstances, 0);
	const FSoftObjectPath SoundPath = InMetaSound.ToSoftObjectPath();
	FMetaSoundRetainRequest& Request = Requests.FindOrAdd(SoundPath);
	++Request.NumHandles;
	Request.NumRequestedInstances += NumInstances;
	if (MaxGraphInstances > 0)
	{
		Request.MaxGraphInstanceLimits.Add(MaxGraphInstances);
	}

	LoadRequestedMetaSound(SoundPath, Request);
	ReconcileRequest(Request);

	return MakeShareable(new FRetainedOperatorsHandle(*this, SoundPath, NumInstances, MaxGraphInstances));
}

FMetaSoundRetainedOperatorsHandle UMetaSoundCacheSubsystem::K2_RetainOperators(UMetaSoundSource* InMetaSound, int32 InNumInstances, int32 InMaxGraphInstances)
{
	FMetaSoundRetainedOperatorsHandle Handle;
	Handle.Handle = RetainOperators(TSoftObjectPtr<UMetaSoundSource>(InMetaSound), InNumInstances, InMaxGraphInstances);
	if (Handle.Handle)
	{
		Handle.HandleID = FGuid::NewGuid();
	}
	return Handle;
}

void UMetaSoundCacheSubsystem::SetRequestedOperatorInstances(FMetaSoundRetainedOperatorsHandle& InOutHandle, int32 InNumInstances)
{
	if (InOutHandle.Handle.IsValid())
	{
		InOutHandle.Handle->SetNumInstances(InNumInstances);
	}
}

void UMetaSoundCacheSubsystem::ReleaseRetainedOperators(FMetaSoundRetainedOperatorsHandle& InOutHandle)
{
	if (InOutHandle.Handle.IsValid())
	{
		InOutHandle.Handle->ReleaseHandle();
		InOutHandle.Handle.Reset();
	}
}

int32 UMetaSoundCacheSubsystem::GetRequestedOperatorInstances(const FMetaSoundRetainedOperatorsHandle& InHandle)
{
	return InHandle.Handle.IsValid() ? InHandle.Handle->GetNumInstances() : 0;
}

#if UE_METASOUND_OPERATOR_CACHE_DEBUG_ENABLED
void UMetaSoundCacheSubsystem::DumpRetainedOperatorsToLog() const
{
	using namespace Metasound;
	using namespace Metasound::OperatorCachePrivate;

	const TSharedPtr<FOperatorPool> OperatorPool = GetOperatorPool();

	UE_LOGF(LogMetaSound, Display, "Retained MetaSound operators: %ls, %d requests, %d manual precaches, %d retained entries on audio device %u.",
		AreRetainedOperatorsEnabled() ? TEXT("enabled") : TEXT("disabled"),
		Requests.Num(),
		RequestState ? RequestState->ManualPrecaches.Num() : 0,
		RequestState ? RequestState->RetainedGraphs.Num() : 0,
		BuildParams.AudioDeviceID);

	for (const TPair<FSoftObjectPath, FMetaSoundRetainRequest>& Pair : Requests)
	{
		const FMetaSoundRetainRequest& Request = Pair.Value;
		const int32 MaxGraphInstances = Request.MaxGraphInstanceLimits.IsEmpty() ? 0 : FMath::Min(Request.MaxGraphInstanceLimits);
		UE_LOGF(LogMetaSound, Display, "  Request %ls: handles %d, requested %d, graph cap %d, loaded %ls, graph %ls",
			*Pair.Key.ToString(),
			Request.NumHandles,
			Request.NumRequestedInstances,
			MaxGraphInstances,
			Request.MetaSound ? TEXT("yes") : TEXT("no"),
			Request.GraphRegistryKey.IsValid() ? *Request.GraphRegistryKey.ToString() : TEXT("unresolved"));
	}

	if (!RequestState)
	{
		return;
	}

	for (const TPair<FOperatorPoolEntryID, FRetainedGraph>& Pair : RequestState->RetainedGraphs)
	{
		const FOperatorPoolEntryCounts Counts = OperatorPool ? OperatorPool->GetEntryCounts(Pair.Key) : FOperatorPoolEntryCounts();
		UE_LOGF(LogMetaSound, Display, "  Entry %ls: retained %d, in pool %d, in use %d, building %d",
			*Pair.Key.ToString(),
			Pair.Value.NumRetained,
			Counts.NumPooled,
			Counts.NumClaimed,
			Counts.NumBuilding);
	}

	for (const FOperatorPoolEntryID& EntryID : RequestState->ManuallyOverriddenEntries)
	{
		UE_LOGF(LogMetaSound, Display, "  Entry %ls: manually precached, its requests wait until RemoveCachedOperatorsForMetaSound", *EntryID.ToString());
	}

	for (const TPair<FSoftObjectPath, FManualPrecache>& Pair : RequestState->ManualPrecaches)
	{
		UE_LOGF(LogMetaSound, Display, "  Manual precache %ls: %d instances, graph %ls", *Pair.Key.ToString(), Pair.Value.NumInstances, Pair.Value.RegistryKey.IsValid() ? *Pair.Value.RegistryKey.ToString() : TEXT("unresolved"));
	}
}

void UMetaSoundCacheSubsystem::AddDebugRetainHandle(const FSoftObjectPath& InSoundPath, int32 InNumInstances, int32 InMaxGraphInstances)
{
	DebugRetainHandles.Remove(InSoundPath);
	DebugRetainHandles.Add(InSoundPath, RetainOperators(TSoftObjectPtr<UMetaSoundSource>(InSoundPath), InNumInstances, InMaxGraphInstances));
}

void UMetaSoundCacheSubsystem::ReleaseDebugRetainHandles(const FSoftObjectPath& InSoundPath)
{
	if (InSoundPath.IsNull())
	{
		DebugRetainHandles.Empty();
	}
	else
	{
		DebugRetainHandles.Remove(InSoundPath);
	}
}
#endif // UE_METASOUND_OPERATOR_CACHE_DEBUG_ENABLED

bool UMetaSoundCacheSubsystem::ResolveGraph(UMetaSoundSource& InMetaSound, Metasound::Frontend::FGraphRegistryKey& OutRegistryKey, TOptional<Metasound::FOperatorSettings>& OutOperatorSettings)
{
	using namespace Metasound;

	OutRegistryKey = { };
	OutOperatorSettings.Reset();

	InMetaSound.InitResources();

	BuildParams.GraphName = InMetaSound.GetOwningAssetName();
	TOptional<FGeneratorInitParams> InitParams = OperatorCachePrivate::CreateInitParams(InMetaSound, BuildParams);
	if (!InitParams.IsSet())
	{
		return false;
	}

	const UMetaSoundSource& NoninflatableSource = InMetaSound.FindFirstNoninflatableSource(InitParams->Environment, [](const UMetaSoundSource&){});
	OutRegistryKey = NoninflatableSource.GetGraphRegistryKey();
	OutOperatorSettings = InitParams->OperatorSettings;
	return OutRegistryKey.IsValid();
}

TSharedPtr<Metasound::FOperatorPool> UMetaSoundCacheSubsystem::GetOperatorPool() const
{
	using namespace Metasound;

	IMetasoundGeneratorModule* Module = FModuleManager::GetModulePtr<IMetasoundGeneratorModule>("MetasoundGenerator");
	return Module ? Module->GetOperatorPool(BuildParams.AudioDeviceID) : nullptr;
}

void UMetaSoundCacheSubsystem::ChangeRequestedInstances(const FSoftObjectPath& InSoundPath, int32 InNumInstancesDelta)
{
	FMetaSoundRetainRequest* Request = Requests.Find(InSoundPath);
	if (!Request)
	{
		return;
	}

	Request->NumRequestedInstances = FMath::Max(Request->NumRequestedInstances + InNumInstancesDelta, 0);
	LoadRequestedMetaSound(InSoundPath, *Request);
	ReconcileRequest(*Request);
}

void UMetaSoundCacheSubsystem::ReleaseRequest(const FSoftObjectPath& InSoundPath, int32 InNumInstances, int32 InMaxGraphInstances)
{
	using namespace Metasound;

	FMetaSoundRetainRequest* Request = Requests.Find(InSoundPath);
	if (!Request)
	{
		return;
	}

	const TOptional<FOperatorPoolEntryID> EntryID = OperatorCachePrivate::MakeEntryID(Request->GraphRegistryKey, Request->OperatorSettings);
	Request->NumHandles = FMath::Max(Request->NumHandles - 1, 0);
	Request->NumRequestedInstances = FMath::Max(Request->NumRequestedInstances - InNumInstances, 0);
	if (InMaxGraphInstances > 0)
	{
		Request->MaxGraphInstanceLimits.RemoveSingleSwap(InMaxGraphInstances);
	}

	if (Request->NumHandles == 0)
	{
		if (Request->LoadHandle.IsValid())
		{
			Request->LoadHandle->CancelHandle();
		}

		Requests.Remove(InSoundPath);
	}

	if (EntryID.IsSet())
	{
		ReconcileEntry(EntryID.GetValue());
	}
}

void UMetaSoundCacheSubsystem::LoadRequestedMetaSound(const FSoftObjectPath& InSoundPath, FMetaSoundRetainRequest& InOutRequest)
{
	if (InOutRequest.MetaSound || InOutRequest.LoadHandle.IsValid())
	{
		return;
	}

	if (UMetaSoundSource* LoadedMetaSound = Cast<UMetaSoundSource>(InSoundPath.ResolveObject()))
	{
		SetRequestedMetaSound(InOutRequest, LoadedMetaSound);
	}
	else
	{
		InOutRequest.LoadHandle = StreamableManager.RequestAsyncLoad(InSoundPath, FStreamableDelegate::CreateWeakLambda(this, [this, InSoundPath]()
			{
				HandleRequestedMetaSoundLoaded(InSoundPath);
			}));
	}
}

void UMetaSoundCacheSubsystem::HandleRequestedMetaSoundLoaded(const FSoftObjectPath& InSoundPath)
{
	FMetaSoundRetainRequest* Request = Requests.Find(InSoundPath);
	if (!Request)
	{
		return;
	}

	Request->LoadHandle.Reset();
	SetRequestedMetaSound(*Request, Cast<UMetaSoundSource>(InSoundPath.ResolveObject()));

	if (!Request->MetaSound)
	{
		UE_LOGF(LogMetaSound, Warning, "RetainOperators for '%ls' did not load a MetaSound source; it will not be cached.", *InSoundPath.ToString());
	}

	ReconcileRequest(*Request);
}

void UMetaSoundCacheSubsystem::SetRequestedMetaSound(FMetaSoundRetainRequest& InOutRequest, UMetaSoundSource* InMetaSound)
{
	InOutRequest.MetaSound = InMetaSound;
	InOutRequest.GraphRegistryKey = { };
	InOutRequest.OperatorSettings.Reset();
	if (!InMetaSound)
	{
		return;
	}

	if (!ResolveGraph(*InMetaSound, InOutRequest.GraphRegistryKey, InOutRequest.OperatorSettings))
	{
		if (InMetaSound->IsDynamic())
		{
			UE_LOGF(LogMetaSound, Log, "RetainOperators for '%ls' can't be cached: dynamic MetaSounds have no cached operators.", *InMetaSound->GetPathName());
		}
		else if (!InOutRequest.bWarnedUnresolved)
		{
			UE_LOGF(LogMetaSound, Warning, "RetainOperators for '%ls' has no registered graph yet; caching starts once it registers.", *InMetaSound->GetPathName());
			InOutRequest.bWarnedUnresolved = true;
		}
	}
}

void UMetaSoundCacheSubsystem::ResolveUnresolvedRequests()
{
	for (TPair<FSoftObjectPath, FMetaSoundRetainRequest>& Pair : Requests)
	{
		FMetaSoundRetainRequest& Request = Pair.Value;
		// Resolving registers the graph, so resolve only registered graphs. An unregistered graph waits for its own registration.
		if (Request.MetaSound && !Request.MetaSound->IsDynamic() && !Request.GraphRegistryKey.IsValid() && Request.MetaSound->IsRegistered())
		{
			SetRequestedMetaSound(Request, Request.MetaSound);
		}
	}
}

void UMetaSoundCacheSubsystem::ReconcileRequest(const FMetaSoundRetainRequest& InRequest)
{
	if (const TOptional<Metasound::FOperatorPoolEntryID> EntryID = Metasound::OperatorCachePrivate::MakeEntryID(InRequest.GraphRegistryKey, InRequest.OperatorSettings))
	{
		ReconcileEntry(EntryID.GetValue());
	}
}

void UMetaSoundCacheSubsystem::ReconcileEntry(const Metasound::FOperatorPoolEntryID& InEntryID)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCachePrivate;

	if (!RequestState)
	{
		return;
	}

	const TSharedPtr<FOperatorPool> OperatorPool = GetOperatorPool();
	const FOperatorPoolEntryID EntryID = InEntryID;

	int32 NumRequestedInstances = 0;
	int32 MaxInstances = 0;
	UMetaSoundSource* BuildingMetaSound = nullptr;
	for (const TPair<FSoftObjectPath, FMetaSoundRetainRequest>& Pair : Requests)
	{
		const FMetaSoundRetainRequest& Request = Pair.Value;
		const TOptional<FOperatorPoolEntryID> RequestEntryID = MakeEntryID(Request.GraphRegistryKey, Request.OperatorSettings);
		if (!Request.MetaSound || !RequestEntryID.IsSet() || !(RequestEntryID.GetValue() == EntryID))
		{
			continue;
		}

		NumRequestedInstances += Request.NumRequestedInstances;
		for (const int32 Limit : Request.MaxGraphInstanceLimits)
		{
			MaxInstances = (MaxInstances > 0) ? FMath::Min(MaxInstances, Limit) : Limit;
		}

		if (!BuildingMetaSound)
		{
			BuildingMetaSound = Request.MetaSound;
		}
	}

	if (IsManuallyPrecached(EntryID))
	{
		if (BuildingMetaSound && !RequestState->ManuallyOverriddenEntries.Contains(EntryID))
		{
			UE_LOGF(LogMetaSound, Display, "Retained operators for %ls wait: the graph is manually precached, which takes priority until RemoveCachedOperatorsForMetaSound.", *GetPathNameSafe(BuildingMetaSound));
			RequestState->ManuallyOverriddenEntries.Add(EntryID);
		}

		if (RequestState->RetainedGraphs.Remove(EntryID) > 0 && OperatorPool)
		{
			OperatorPool->SetRetainedCount(EntryID, 0);
		}
	}
	else
	{
		RequestState->ManuallyOverriddenEntries.Remove(EntryID);

		if (!BuildingMetaSound)
		{
			if (RequestState->RetainedGraphs.Remove(EntryID) > 0 && OperatorPool)
			{
				OperatorPool->SetRetainedCount(EntryID, 0);
			}
		}
		else
		{
			if (OperatorCacheMaxInstancesPerGraph > 0)
			{
				MaxInstances = (MaxInstances > 0) ? FMath::Min(MaxInstances, OperatorCacheMaxInstancesPerGraph) : OperatorCacheMaxInstancesPerGraph;
			}

			int32 NumRetained = AreRetainedOperatorsEnabled() ? NumRequestedInstances : 0;
			if (MaxInstances > 0)
			{
				NumRetained = FMath::Min(NumRetained, MaxInstances);
			}

			RequestState->RetainedGraphs.FindOrAdd(EntryID).NumRetained = NumRetained;

			if (OperatorPool)
			{
				OperatorPool->SetRetainedCount(EntryID, NumRetained);

				// Claimed operators return to the pool, so they count toward NumRetained.
				const FOperatorPoolEntryCounts Counts = OperatorPool->GetEntryCounts(EntryID);
				const int32 NumMissingInstances = NumRetained - (Counts.NumPooled + Counts.NumClaimed + Counts.NumBuilding);
				if (NumMissingInstances > 0)
				{
					UE_LOGF(LogMetaSound, Verbose, "Retained operators: building %d instances of %ls (%ls), %d retained.", NumMissingInstances, *GetPathNameSafe(BuildingMetaSound), *EntryID.ToString(), NumRetained);
					constexpr bool bTouchExisting = false;
					PrecacheMetaSoundInternal(BuildingMetaSound, NumMissingInstances, bTouchExisting);
				}
			}
		}
	}

	int32 TotalRequestedInstances = 0;
	int32 TotalCachedInstances = 0;
	for (const TPair<FOperatorPoolEntryID, FRetainedGraph>& Pair : RequestState->RetainedGraphs)
	{
		TotalRequestedInstances += Pair.Value.NumRetained;
		if (OperatorPool)
		{
			const FOperatorPoolEntryCounts Counts = OperatorPool->GetEntryCounts(Pair.Key);
			TotalCachedInstances += FMath::Min(Counts.NumPooled + Counts.NumClaimed, Pair.Value.NumRetained);
		}
	}

	NumRequestsStat.store(Requests.Num());
	NumRequestedInstancesStat.store(TotalRequestedInstances);
	NumCachedInstancesStat.store(TotalCachedInstances);
}

void UMetaSoundCacheSubsystem::ReconcileAllEntries()
{
	using namespace Metasound;
	using namespace Metasound::OperatorCachePrivate;

	if (!RequestState)
	{
		return;
	}

	ResolveUnresolvedRequests();

	// A precache record never keeps its sound loaded. Remove the records of collected sounds.
	for (auto It = RequestState->ManualPrecaches.CreateIterator(); It; ++It)
	{
		if (!IsAlive(It->Key.ResolveObject()))
		{
			It.RemoveCurrent();
		}
	}

	TSet<FOperatorPoolEntryID> EntryIDs;
	for (const TPair<FOperatorPoolEntryID, FRetainedGraph>& Pair : RequestState->RetainedGraphs)
	{
		EntryIDs.Add(Pair.Key);
	}

	for (const TPair<FSoftObjectPath, FMetaSoundRetainRequest>& Pair : Requests)
	{
		if (const TOptional<FOperatorPoolEntryID> EntryID = MakeEntryID(Pair.Value.GraphRegistryKey, Pair.Value.OperatorSettings))
		{
			EntryIDs.Add(EntryID.GetValue());
		}
	}

	for (const FOperatorPoolEntryID& EntryID : EntryIDs)
	{
		ReconcileEntry(EntryID);
	}
}

bool UMetaSoundCacheSubsystem::IsManuallyPrecached(const Metasound::FOperatorPoolEntryID& InEntryID) const
{
	using namespace Metasound::OperatorCachePrivate;

	if (RequestState)
	{
		for (const TPair<FSoftObjectPath, FManualPrecache>& Pair : RequestState->ManualPrecaches)
		{
			// The record of a collected sound does not hold back its graph's requests.
			const TOptional<Metasound::FOperatorPoolEntryID> PrecacheEntryID = MakeEntryID(Pair.Value.RegistryKey, Pair.Value.OperatorSettings);
			if (PrecacheEntryID.IsSet() && PrecacheEntryID.GetValue() == InEntryID && IsAlive(Pair.Key.ResolveObject()))
			{
				return true;
			}
		}
	}

	return false;
}

#if WITH_EDITOR
void UMetaSoundCacheSubsystem::InvalidateCachedOperators(UMetaSoundSource& InMetaSound)
{
	using namespace Metasound;
	using namespace Metasound::Frontend;

	check(IsInGameThread());

	// The graph's instance ID is its asset class ID, and the registry key's class name is that ID.
	const FGraphRegistryKey& RegistryKey = InMetaSound.GetGraphRegistryKey();
	FGuid GraphInstanceID;
	if (!RegistryKey.IsValid() || !FGuid::Parse(RegistryKey.NodeKey.ClassName.Name.ToString(), GraphInstanceID))
	{
		return;
	}

	// Finish registration first. A voice must not get the previous graph after the invalidation, or its operator counts as current.
	if (INodeClassRegistry* Registry = INodeClassRegistry::Get())
	{
		Registry->WaitForAsyncGraphRegistration(RegistryKey);
	}

	if (FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
	{
		const FSoftObjectPath SoundPath(&InMetaSound);
		for (FAudioDevice* AudioDevice : DeviceManager->GetAudioDevices())
		{
			if (UMetaSoundCacheSubsystem* Subsystem = AudioDevice ? AudioDevice->GetSubsystem<UMetaSoundCacheSubsystem>() : nullptr)
			{
				Subsystem->InvalidateGraph(GraphInstanceID, SoundPath);
			}
		}
	}
}
#endif // WITH_EDITOR

void UMetaSoundCacheSubsystem::InvalidateGraph(const FGuid& InGraphInstanceID, const FSoftObjectPath& InSoundPath)
{
	using namespace Metasound;
	using namespace Metasound::Frontend;
	using namespace Metasound::OperatorCachePrivate;

	if (!RequestState)
	{
		return;
	}

	if (const TSharedPtr<FOperatorPool> OperatorPool = GetOperatorPool())
	{
		OperatorPool->InvalidateGraph(InGraphInstanceID);

		// A preset's operators live in its base graph's entry. RemoveOperatorsWithAssetClassID finds them by the preset's asset class ID.
		OperatorPool->RemoveOperatorsWithAssetClassID(InGraphInstanceID);
	}

	const auto PlaysGraph = [&InGraphInstanceID, &InSoundPath](const FSoftObjectPath& InPath, const FGraphRegistryKey& InRegistryKey, const TOptional<FOperatorSettings>& InOperatorSettings)
	{
		const TOptional<FOperatorPoolEntryID> EntryID = MakeEntryID(InRegistryKey, InOperatorSettings);
		return InPath == InSoundPath || (EntryID.IsSet() && EntryID->GetGraphInstanceID() == InGraphInstanceID);
	};

	// Resolve the graph's requests and precaches again. The invalidated graph can have different operator settings.
	TSet<FOperatorPoolEntryID> AffectedEntries;
	for (TPair<FSoftObjectPath, FMetaSoundRetainRequest>& Pair : Requests)
	{
		FMetaSoundRetainRequest& Request = Pair.Value;
		if (!PlaysGraph(Pair.Key, Request.GraphRegistryKey, Request.OperatorSettings))
		{
			continue;
		}

		if (const TOptional<FOperatorPoolEntryID> OldEntryID = MakeEntryID(Request.GraphRegistryKey, Request.OperatorSettings))
		{
			AffectedEntries.Add(OldEntryID.GetValue());
		}

		SetRequestedMetaSound(Request, IsAlive(Request.MetaSound) ? Request.MetaSound.Get() : nullptr);
		if (const TOptional<FOperatorPoolEntryID> NewEntryID = MakeEntryID(Request.GraphRegistryKey, Request.OperatorSettings))
		{
			AffectedEntries.Add(NewEntryID.GetValue());
		}
	}

	// Rebuild each precache to its NumInstances. Drop the precaches of collected sounds.
	TArray<TPair<UMetaSoundSource*, int32>> PrecachesToRebuild;
	for (auto It = RequestState->ManualPrecaches.CreateIterator(); It; ++It)
	{
		FManualPrecache& Precache = It->Value;
		if (!PlaysGraph(It->Key, Precache.RegistryKey, Precache.OperatorSettings))
		{
			continue;
		}

		if (const TOptional<FOperatorPoolEntryID> OldEntryID = MakeEntryID(Precache.RegistryKey, Precache.OperatorSettings))
		{
			AffectedEntries.Add(OldEntryID.GetValue());
		}

		UMetaSoundSource* MetaSound = Cast<UMetaSoundSource>(It->Key.ResolveObject());
		if (!IsAlive(MetaSound))
		{
			It.RemoveCurrent();
			continue;
		}

		ResolveGraph(*MetaSound, Precache.RegistryKey, Precache.OperatorSettings);
		if (const TOptional<FOperatorPoolEntryID> NewEntryID = MakeEntryID(Precache.RegistryKey, Precache.OperatorSettings))
		{
			AffectedEntries.Add(NewEntryID.GetValue());
		}

		PrecachesToRebuild.Emplace(MetaSound, Precache.NumInstances);
	}

	for (const TPair<UMetaSoundSource*, int32>& Precache : PrecachesToRebuild)
	{
		constexpr bool bTouchExisting = true;
		PrecacheMetaSoundInternal(Precache.Key, Precache.Value, bTouchExisting);
	}

	for (const FOperatorPoolEntryID& EntryID : AffectedEntries)
	{
		ReconcileEntry(EntryID);
	}
}

void UMetaSoundCacheSubsystem::HandlePluginUnmounted(IPlugin& InPlugin)
{
	ReleaseMetaSoundsInPath(InPlugin.GetMountedAssetPath());
}

void UMetaSoundCacheSubsystem::ReleaseMetaSoundsInPath(const FString& InMountedAssetPath)
{
	using namespace Metasound;

	if (InMountedAssetPath.IsEmpty() || !RequestState)
	{
		return;
	}

	for (TPair<FSoftObjectPath, FMetaSoundRetainRequest>& Pair : Requests)
	{
		FMetaSoundRetainRequest& Request = Pair.Value;
		if (!Pair.Key.GetLongPackageName().StartsWith(InMountedAssetPath))
		{
			continue;
		}

		if (Request.LoadHandle.IsValid())
		{
			Request.LoadHandle->CancelHandle();
			Request.LoadHandle.Reset();
		}

		Request.MetaSound = nullptr;
		Request.GraphRegistryKey = { };
		Request.OperatorSettings.Reset();
		Request.bWarnedUnresolved = false;
	}

	for (auto It = RequestState->ManualPrecaches.CreateIterator(); It; ++It)
	{
		if (It->Key.GetLongPackageName().StartsWith(InMountedAssetPath))
		{
			It.RemoveCurrent();
		}
	}

	// The plugin's graphs can have different content when the plugin mounts again.
	if (const TSharedPtr<FOperatorPool> OperatorPool = GetOperatorPool())
	{
		OperatorPool->InvalidateGraphsInPath(InMountedAssetPath);
	}

	// Reconcile the entries of the released requests and precaches, and of other sounds with graphs from the plugin.
	ReconcileAllEntries();
}

#if WITH_DEV_AUTOMATION_TESTS
bool UMetaSoundCacheSubsystem::HasManualPrecacheForTests(const FSoftObjectPath& InSoundPath) const
{
	return RequestState && RequestState->ManualPrecaches.Contains(InSoundPath);
}
#endif // WITH_DEV_AUTOMATION_TESTS
