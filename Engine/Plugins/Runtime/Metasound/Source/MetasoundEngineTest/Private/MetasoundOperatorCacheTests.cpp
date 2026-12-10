// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Async/TaskGraphInterfaces.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioThread.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
#include "MetasoundAssetBase.h"
#include "MetasoundAssetManager.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFrontendRegistryContainer.h"
#include "MetasoundGenerator.h"
#include "MetasoundGeneratorModule.h"
#include "MetasoundGraph.h"
#include "MetasoundOperatorCache.h"
#include "MetasoundOperatorCacheSubsystem.h"
#include "MetasoundSource.h"
#include "Sound/SoundGenerator.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Tasks/Task.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

/** Gives the tests access to UMetaSoundCacheSubsystem internals. */
struct FMetaSoundCacheSubsystemTestAccess
{
	static const UMetaSoundSource* GetRequestedMetaSound(const UMetaSoundCacheSubsystem& InSubsystem, const UMetaSoundSource& InSource)
	{
		const FMetaSoundRetainRequest* Request = InSubsystem.Requests.Find(FSoftObjectPath(&InSource));
		return Request ? Request->MetaSound.Get() : nullptr;
	}

	static bool HasManualPrecache(const UMetaSoundCacheSubsystem& InSubsystem, const FSoftObjectPath& InSoundPath)
	{
		return InSubsystem.HasManualPrecacheForTests(InSoundPath);
	}

	static void ReleaseMetaSoundsInPath(UMetaSoundCacheSubsystem& InSubsystem, const FString& InMountedAssetPath)
	{
		InSubsystem.ReleaseMetaSoundsInPath(InMountedAssetPath);
	}

	static void ReconcileAllEntries(UMetaSoundCacheSubsystem& InSubsystem)
	{
		InSubsystem.ReconcileAllEntries();
	}
};

namespace Metasound::OperatorCacheTestPrivate
{
	constexpr double WaitTimeoutSeconds = 10.;

	/** Runs the game thread tasks a frame would. */
	void RunFrameWork()
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	}

	bool WaitUntil(TFunctionRef<bool()> InCondition)
	{
		const double EndTime = FPlatformTime::Seconds() + WaitTimeoutSeconds;
		while (FPlatformTime::Seconds() < EndTime)
		{
			RunFrameWork();
			if (InCondition())
			{
				return true;
			}

			FPlatformProcess::Sleep(0.005f);
		}

		RunFrameWork();
		return InCondition();
	}

	/** Runs frame work for InSeconds. Use it to check that something does not happen. */
	void PumpGameThread(double InSeconds)
	{
		const double EndTime = FPlatformTime::Seconds() + InSeconds;
		while (FPlatformTime::Seconds() < EndTime)
		{
			RunFrameWork();
			FPlatformProcess::Sleep(0.005f);
		}
	}

	UMetaSoundSource* CreateSineMetaSound(FAutomationTestBase& Test, FName InName)
	{
		FMetaSoundBuilderNodeOutputHandle OnPlayOutput;
		FMetaSoundBuilderNodeInputHandle OnFinishedInput;
		TArray<FMetaSoundBuilderNodeInputHandle> AudioOutNodeInputs;
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		constexpr bool bIsOneShot = false;
		UMetaSoundSourceBuilder* Builder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(FName(InName.ToString() + TEXT(" Builder")), OnPlayOutput, OnFinishedInput, AudioOutNodeInputs, Result, EMetaSoundOutputAudioFormat::Mono, bIsOneShot);
		if (!Test.TestTrue(TEXT("Created a mono MetaSound source builder"), Builder && Result == EMetaSoundBuilderResult::Succeeded && AudioOutNodeInputs.Num() == 1) || !Builder)
		{
			return nullptr;
		}

		const FMetaSoundNodeHandle Oscillator = Builder->AddNodeByClassName({ "UE", "Sine", "Audio" }, Result);
		if (!Test.TestTrue(TEXT("Added a sine oscillator"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return nullptr;
		}

		const FMetaSoundBuilderNodeOutputHandle OscillatorAudio = Builder->FindNodeOutputByName(Oscillator, "Audio", Result);
		Builder->ConnectNodes(OscillatorAudio, AudioOutNodeInputs[0], Result);
		if (!Test.TestTrue(TEXT("Connected the oscillator to the MetaSound's output"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return nullptr;
		}

		return Cast<UMetaSoundSource>(Builder->BuildNewMetaSound(InName).GetObject());
	}

	TSharedPtr<FOperatorPool> GetOperatorPool(Audio::FDeviceId InDeviceId)
	{
		return FModuleManager::GetModuleChecked<IMetasoundGeneratorModule>("MetasoundGenerator").GetOperatorPool(InDeviceId);
	}

	TSharedPtr<const IGraph, ESPMode::ThreadSafe> FindGraph(const UMetaSoundSource& InSource)
	{
		return FMetasoundFrontendRegistryContainer::Get()->GetGraph(InSource.GetGraphRegistryKey());
	}

	/** Returns the source's pool entry on the device. The entry pairs the current graph instance with the device's operator settings. */
	TOptional<FOperatorPoolEntryID> FindEntryID(const UMetaSoundSource& InSource, FAudioDevice& InDevice)
	{
		const TSharedPtr<const FGraph> Graph = FMetasoundFrontendRegistryContainer::Get()->GetGraph(InSource.GetGraphRegistryKey());
		if (!Graph.IsValid())
		{
			return { };
		}

		const Audio::FMixerDevice& MixerDevice = static_cast<const Audio::FMixerDevice&>(InDevice);
		return FOperatorPoolEntryID(Graph->GetInstanceID(), InSource.GetOperatorSettings(static_cast<FSampleRate>(MixerDevice.GetSampleRate())));
	}

	int32 GetNumPooled(const TSharedPtr<FOperatorPool>& InPool, const TOptional<FOperatorPoolEntryID>& InEntryID)
	{
		return (InPool && InEntryID.IsSet()) ? InPool->GetNumCachedOperatorsWithID(InEntryID.GetValue()) : 0;
	}

	FOperatorPoolEntryCounts GetCounts(const TSharedPtr<FOperatorPool>& InPool, const TOptional<FOperatorPoolEntryID>& InEntryID)
	{
		return (InPool && InEntryID.IsSet()) ? InPool->GetEntryCounts(InEntryID.GetValue()) : FOperatorPoolEntryCounts();
	}

	UMetaSoundCacheSubsystem* GetMainCacheSubsystem(FAudioDevice*& OutDevice)
	{
		OutDevice = FAudioDeviceManager::Get() ? FAudioDeviceManager::Get()->GetMainAudioDeviceRaw() : nullptr;
		return OutDevice ? OutDevice->GetSubsystem<UMetaSoundCacheSubsystem>() : nullptr;
	}

	void Register(UMetaSoundSource& InSource, bool bInForce = false)
	{
		FMetasoundAssetBase& AssetBase = InSource;
		Frontend::FMetaSoundAssetRegistrationOptions RegistrationOptions;
		RegistrationOptions.PageOrder = MakeArrayView(&Frontend::DefaultPageID, 1);
		RegistrationOptions.bForceReregister = bInForce;
		AssetBase.UpdateAndRegisterForExecution(RegistrationOptions);
	}

	/** Registers the graph again, as an edit in the editor does. */
	void ReRegister(UMetaSoundSource& InSource)
	{
		constexpr bool bForce = true;
		Register(InSource, bForce);
	}

	/** Claims a pooled operator of the entry built from InGraph. The instance info holds the claim. */
	FOperatorAndInputs ClaimFromPool(const TSharedPtr<FOperatorPool>& InPool, const FOperatorPoolEntryID& InEntryID, FOperatorPoolInstanceInfo& OutInstanceInfo, const TSharedPtr<const IGraph, ESPMode::ThreadSafe>& InGraph = nullptr)
	{
		OutInstanceInfo = FOperatorPoolInstanceInfo{ InEntryID };
		OutInstanceInfo.Graph = InGraph;
		return InPool->ClaimOperator(OutInstanceInfo, FOperatorContext());
	}

	/** Records whether the probe operator was destroyed, and on which thread. */
	struct FDestructionLog
	{
		std::atomic<bool> bDestroyed = false;
		std::atomic<bool> bDestroyedOnGameThread = false;
	};

	class FDestructionProbeOperator final : public FNoOpOperator
	{
	public:
		explicit FDestructionProbeOperator(TSharedRef<FDestructionLog> InLog)
		: Log(MoveTemp(InLog))
		{
		}

		virtual ~FDestructionProbeOperator()
		{
			Log->bDestroyedOnGameThread.store(IsInGameThread());
			Log->bDestroyed.store(true);
		}

	private:
		TSharedRef<FDestructionLog> Log;
	};

	/** The destructor blocks until the gate opens or the wait times out. */
	class FGateOperator final : public FNoOpOperator
	{
	public:
		explicit FGateOperator(TSharedRef<std::atomic<bool>> InGateOpen)
		: GateOpen(MoveTemp(InGateOpen))
		{
		}

		virtual ~FGateOperator()
		{
			const double EndTime = FPlatformTime::Seconds() + WaitTimeoutSeconds;
			while (!GateOpen->load() && FPlatformTime::Seconds() < EndTime)
			{
				FPlatformProcess::Sleep(0.001f);
			}
		}

	private:
		TSharedRef<std::atomic<bool>> GateOpen;
	};

	/** Evicts every pooled operator that LRU eviction may take, as a full pool would. */
	void EvictUnretained(const TSharedPtr<FOperatorPool>& InPool)
	{
		const FScopedCVar<int32> MaxNumOperators(TEXT("au.MetaSound.Experimental.OperatorPool.SetMaxNumOperators"), 0);

		// Adding an operator trims the pool, and evicts the probe with the rest.
		const TSharedRef<FDestructionLog> ProbeLog = MakeShared<FDestructionLog>();
		InPool->AddOperator(FOperatorPoolEntryID(FGuid::NewGuid(), FOperatorSettings(48000, 100)), MakeUnique<FDestructionProbeOperator>(ProbeLog), FInputVertexInterfaceData());
		WaitUntil([&ProbeLog]() { return ProbeLog->bDestroyed.load(); });
	}

	/** Waits until the pool's pipe finishes every task queued before this call. */
	void FlushPipe(const TSharedPtr<FOperatorPool>& InPool)
	{
		const TSharedRef<FDestructionLog> ProbeLog = MakeShared<FDestructionLog>();
		const FOperatorPoolEntryID ProbeEntryID(FGuid::NewGuid(), FOperatorSettings(48000, 100));
		InPool->AddOperator(ProbeEntryID, MakeUnique<FDestructionProbeOperator>(ProbeLog), FInputVertexInterfaceData());
		WaitUntil([&]() { return InPool->GetNumCachedOperatorsWithID(ProbeEntryID) == 1; });
		InPool->RemoveOperatorsWithID(ProbeEntryID);
		WaitUntil([&ProbeLog]() { return ProbeLog->bDestroyed.load(); });
	}

	/** Blocks the pool's pipe until the returned gate opens. */
	TSharedRef<std::atomic<bool>> BlockPipe(const TSharedPtr<FOperatorPool>& InPool)
	{
		const TSharedRef<std::atomic<bool>> GateOpen = MakeShared<std::atomic<bool>>(false);
		const FOperatorPoolEntryID GateEntryID(FGuid::NewGuid(), FOperatorSettings(48000, 100));
		InPool->AddOperator(GateEntryID, MakeUnique<FGateOperator>(GateOpen), FInputVertexInterfaceData());
		WaitUntil([&]() { return InPool->GetNumCachedOperatorsWithID(GateEntryID) == 1; });

		// RemoveOperatorsWithID destroys the gate operator on the pipe. The pipe then waits on the gate.
		InPool->RemoveOperatorsWithID(GateEntryID);
		return GateOpen;
	}

	float GetSampleRate(FAudioDevice& InDevice)
	{
		return static_cast<const Audio::FMixerDevice&>(InDevice).GetSampleRate();
	}

	/** Creates a voice's generator for InSource on InDevice, as playback does. The generator claims a pooled operator on a hit. */
	ISoundGeneratorPtr CreateGenerator(UMetaSoundSource& InSource, FAudioDevice& InDevice)
	{
		static uint64 NextInstanceID = 0x0CAC4E0000000000ull;

		FSoundGeneratorInitParams Params;
		Params.AudioDeviceID = InDevice.DeviceID;
		Params.SampleRate = GetSampleRate(InDevice);
		Params.AudioMixerNumOutputFrames = 256;
		Params.NumChannels = 1;
		Params.NumFramesPerCallback = 256;
		Params.InstanceID = NextInstanceID++;
		Params.GraphName = InSource.GetName();
		return InSource.CreateSoundGenerator(Params, { });
	}

	/** Ends the voice. Its generator returns a claimed operator to the pool it came from. */
	void EndGenerator(UMetaSoundSource& InSource, ISoundGeneratorPtr& InOutGenerator)
	{
		if (InOutGenerator.IsValid())
		{
			InSource.OnEndGenerate(InOutGenerator);
			InOutGenerator.Reset();
		}
	}

	TOptional<FGuid> FindAssetClassID(const UMetaSoundSource& InSource)
	{
		FGuid AssetClassID;
		const FMetasoundFrontendClassName& ClassName = InSource.GetConstDocument().RootGraph.Metadata.GetClassName();
		if (Frontend::IMetaSoundAssetManager::GetChecked().TryGetAssetIDFromClassName(ClassName, AssetClassID))
		{
			return AssetClassID;
		}

		return { };
	}

	FAudioDeviceHandle CreateDeterministicDevice()
	{
		FAudioDeviceParams Params;
		Params.Scope = EAudioDeviceScope::Unique;
		Params.RenderMode = Audio::EDeviceRenderMode::Deterministic;
		return FAudioDeviceManager::Get()->RequestAudioDevice(Params);
	}
} // namespace Metasound::OperatorCacheTestPrivate

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheRetainCountsTest, "Audio.Metasound.OperatorCache.RetainCounts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheRetainCountsTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Retain Counts Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	TSharedPtr<FRetainedOperatorsHandle> Handle = Subsystem->RetainOperators(Source.Get(), 2);
	const TOptional<FOperatorPoolEntryID> EntryID = FindEntryID(*Source, *AudioDevice);
	if (!TestTrue(TEXT("The test MetaSound's graph is registered"), EntryID.IsSet()))
	{
		return false;
	}

	TestTrue(TEXT("Retaining 2 instances caches 2"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 2; }));
	EvictUnretained(Pool);
	TestEqual(TEXT("Eviction leaves the 2 retained instances"), GetNumPooled(Pool, EntryID), 2);

	Handle->SetNumInstances(1);
	EvictUnretained(Pool);
	TestEqual(TEXT("Lowering the handle to 1 lets eviction take the other"), GetNumPooled(Pool, EntryID), 1);

	Handle->SetNumInstances(3);
	TestTrue(TEXT("Raising the handle to 3 builds back up to 3"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 3; }));

	// Lower then raise in one frame: nothing is lost or built.
	Handle->SetNumInstances(1);
	Handle->SetNumInstances(3);
	PumpGameThread(0.2);
	TestEqual(TEXT("Lowering and raising again keeps 3"), GetNumPooled(Pool, EntryID), 3);
	TestEqual(TEXT("Lowering and raising again builds nothing"), GetCounts(Pool, EntryID).NumBuilding, 0);

	Handle.Reset();
	EvictUnretained(Pool);
	TestEqual(TEXT("Releasing the handle lets eviction take everything"), GetNumPooled(Pool, EntryID), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheReRegistrationTest, "Audio.Metasound.OperatorCache.ReRegistration", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheReRegistrationTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Re-Registration Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	TSharedPtr<FRetainedOperatorsHandle> Handle = Subsystem->RetainOperators(Source.Get(), 1);
	const TOptional<FOperatorPoolEntryID> EntryID = FindEntryID(*Source, *AudioDevice);
	if (!TestTrue(TEXT("The test MetaSound's graph is registered"), EntryID.IsSet()))
	{
		return false;
	}

	TestTrue(TEXT("The handle caches 1 instance"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 1; }));

	// Precaching registers the graph only if it is unregistered. That registration leaves the graph's operators alone.
	Register(*Source);
	FlushPipe(Pool);
	TestEqual(TEXT("A registration that doesn't replace the graph keeps its operators"), GetNumPooled(Pool, EntryID), 1);

	const uint64 GenerationBeforeEdit = FOperatorPool::GetGeneration();
	const TSharedPtr<const IGraph, ESPMode::ThreadSafe> GraphBeforeEdit = FindGraph(*Source);
	ReRegister(*Source);
	TestTrue(TEXT("The graph keeps its instance ID"), FindEntryID(*Source, *AudioDevice) == EntryID);
	TestEqual(TEXT("Re-registering drops the old graph's operator before it returns"), GetCounts(Pool, EntryID).NumPooled, 0);

	TestTrue(TEXT("The handle rebuilds its instance after the graph registers again"), WaitUntil([&]() { const FOperatorPoolEntryCounts Counts = GetCounts(Pool, EntryID); return Counts.NumPooled == 1 && Counts.NumBuilding == 0; }));

	// A voice with the graph from before the edit misses. The rebuilt instance belongs to the new graph.
	FOperatorPoolInstanceInfo StaleInstanceInfo{ EntryID.GetValue() };
	FOperatorAndInputs StaleClaim = ClaimFromPool(Pool, EntryID.GetValue(), StaleInstanceInfo, GraphBeforeEdit);
	TestFalse(TEXT("A voice playing the graph from before the edit misses"), StaleClaim.Operator.IsValid() || StaleInstanceInfo.bClaimed);
	TestFalse(TEXT("Re-registering replaces the graph object"), GraphBeforeEdit == FindGraph(*Source));

	FOperatorPoolInstanceInfo InstanceInfo{ EntryID.GetValue() };
	FOperatorAndInputs Claim = ClaimFromPool(Pool, EntryID.GetValue(), InstanceInfo, FindGraph(*Source));
	TestTrue(TEXT("The pooled instance comes from after the graph registered again"), Claim.Operator.IsValid() && InstanceInfo.Generation > GenerationBeforeEdit);
	if (Claim.Operator.IsValid())
	{
		Pool->ReturnOperator(InstanceInfo, MoveTemp(Claim));
	}

	Handle.Reset();
	EvictUnretained(Pool);
	TestEqual(TEXT("Releasing the handle lets eviction take the rebuilt instance"), GetNumPooled(Pool, EntryID), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheTwoDevicesTest, "Audio.Metasound.OperatorCache.TwoDevices", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheTwoDevicesTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	// Creating and destroying a device must not overlap the audio thread. The audio thread runs in -game.
	FAudioThreadSuspendContext SuspendAudioThread;

	FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
	FAudioDevice* MainDevice = DeviceManager ? DeviceManager->GetMainAudioDeviceRaw() : nullptr;
	if (!TestNotNull(TEXT("A main audio device exists"), MainDevice) || !DeviceManager || !MainDevice)
	{
		return false;
	}

	FAudioDeviceParams Params;
	Params.Scope = EAudioDeviceScope::Unique;
	Params.RenderMode = Audio::EDeviceRenderMode::Deterministic;
	FAudioDeviceHandle SecondDevice = DeviceManager->RequestAudioDevice(Params);
	if (!TestTrue(TEXT("Created a second audio device"), SecondDevice.IsValid()))
	{
		return false;
	}

	UMetaSoundCacheSubsystem* SecondSubsystem = SecondDevice->GetSubsystem<UMetaSoundCacheSubsystem>();
	const TSharedPtr<FOperatorPool> MainPool = GetOperatorPool(MainDevice->DeviceID);
	TSharedPtr<FOperatorPool> SecondPool = GetOperatorPool(SecondDevice.GetDeviceID());
	TestNotNull(TEXT("The second device has a MetaSound cache subsystem"), SecondSubsystem);
	TestTrue(TEXT("Each device has its own operator pool"), MainPool.IsValid() && SecondPool.IsValid() && MainPool != SecondPool);
	if (!SecondSubsystem || !SecondPool)
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Two Devices Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	TSharedPtr<FRetainedOperatorsHandle> Handle = SecondSubsystem->RetainOperators(Source.Get(), 1);
	const TOptional<FOperatorPoolEntryID> SecondEntryID = FindEntryID(*Source, *SecondDevice.GetAudioDevice());
	const TOptional<FOperatorPoolEntryID> MainEntryID = FindEntryID(*Source, *MainDevice);

	TestTrue(TEXT("A handle on the second device caches in the second device's pool"), WaitUntil([&]() { return GetNumPooled(SecondPool, SecondEntryID) == 1; }));
	TestEqual(TEXT("A handle on the second device caches nothing in the main device's pool"), GetNumPooled(MainPool, MainEntryID), 0);

	Handle.Reset();
	EvictUnretained(SecondPool);
	TestEqual(TEXT("Releasing the handle lets the second pool evict its instance"), GetNumPooled(SecondPool, SecondEntryID), 0);

	const TWeakPtr<FOperatorPool> WeakSecondPool = SecondPool;
	SecondPool.Reset();
	SecondDevice.Reset();
	TestTrue(TEXT("Destroying the second device destroys its pool"), WaitUntil([&]() { return !WeakSecondPool.IsValid(); }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheInvalidateGraphTest, "Audio.Metasound.OperatorCache.InvalidateGraph", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheInvalidateGraphTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	const TSharedPtr<FOperatorPool> Pool = MakeShared<FOperatorPool>();
	ON_SCOPE_EXIT
	{
		// No task may hold the last reference: the pool waits on its own pipe when destroyed.
		Pool->StopAsyncTasks();
	};
	const FGuid GraphInstanceID = FGuid::NewGuid();
	const FOperatorPoolEntryID EntryID(GraphInstanceID, FOperatorSettings(48000, 100));
	const TOptional<FOperatorPoolEntryID> OptionalEntryID = EntryID;

	Pool->AddOperator(EntryID, MakeUnique<FNoOpOperator>(), FInputVertexInterfaceData());
	Pool->AddOperator(EntryID, MakeUnique<FNoOpOperator>(), FInputVertexInterfaceData());
	TestTrue(TEXT("The pool holds the added operators"), WaitUntil([&]() { return GetNumPooled(Pool, OptionalEntryID) == 2; }));

	FOperatorPoolInstanceInfo OldInstanceInfo{ EntryID };
	FOperatorAndInputs OldClaim = ClaimFromPool(Pool, EntryID, OldInstanceInfo);
	if (!TestTrue(TEXT("A voice claims a pooled operator"), OldClaim.Operator.IsValid() && OldInstanceInfo.bClaimed))
	{
		return false;
	}

	// MissedInstanceInfo stands in for a voice's pool miss before the invalidation.
	const FOperatorPoolInstanceInfo MissedInstanceInfo{ EntryID, FOperatorPool::GetGeneration() };

	Pool->InvalidateGraph(GraphInstanceID);
	TestEqual(TEXT("The invalidation empties the entry before it returns"), GetNumPooled(Pool, OptionalEntryID), 0);
	TestEqual(TEXT("A claim from before the invalidation doesn't count"), GetCounts(Pool, OptionalEntryID).NumClaimed, 0);

	Pool->AddOperator(EntryID, MakeUnique<FNoOpOperator>(), FInputVertexInterfaceData());
	TestTrue(TEXT("An operator added after the invalidation is pooled"), WaitUntil([&]() { return GetNumPooled(Pool, OptionalEntryID) == 1; }));

	Pool->ReturnOperator(OldInstanceInfo, MoveTemp(OldClaim));
	Pool->ReturnOperator(MissedInstanceInfo, FOperatorAndInputs{ MakeUnique<FNoOpOperator>(), FInputVertexInterfaceData(), nullptr });
	FlushPipe(Pool);
	TestEqual(TEXT("Operators from before the invalidation are destroyed, not pooled"), GetNumPooled(Pool, OptionalEntryID), 1);

	FOperatorPoolInstanceInfo NewInstanceInfo{ EntryID };
	FOperatorAndInputs NewClaim = ClaimFromPool(Pool, EntryID, NewInstanceInfo);
	if (!TestTrue(TEXT("Voices claim the operator added after the invalidation"), NewClaim.Operator.IsValid()))
	{
		return false;
	}

	TestEqual(TEXT("A claim from after the invalidation counts"), GetCounts(Pool, OptionalEntryID).NumClaimed, 1);
	Pool->ReturnOperator(NewInstanceInfo, MoveTemp(NewClaim));
	TestTrue(TEXT("An operator claimed after the invalidation goes back to the pool"), WaitUntil([&]() { const FOperatorPoolEntryCounts Counts = GetCounts(Pool, OptionalEntryID); return Counts.NumPooled == 1 && Counts.NumClaimed == 0; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheInvalidateGraphsInPathTest, "Audio.Metasound.OperatorCache.InvalidateGraphsInPath", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheInvalidateGraphsInPathTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	const TSharedPtr<FOperatorPool> Pool = MakeShared<FOperatorPool>();
	ON_SCOPE_EXIT
	{
		Pool->StopAsyncTasks();
	};

	// One graph is under the plugin's path, and one is outside it. Each operator enters through ReturnOperator after a miss, as auto-caching does.
	const FOperatorPoolEntryID PluginEntryID(FGuid::NewGuid(), FOperatorSettings(48000, 100));
	const FOperatorPoolEntryID OtherEntryID(FGuid::NewGuid(), FOperatorSettings(48000, 100));
	const FOperatorPoolInstanceInfo PluginInstanceInfo{ PluginEntryID, FOperatorPool::GetGeneration(), FTopLevelAssetPath(TEXT("/OperatorCacheTestPlugin/Sounds/Sine"), TEXT("Sine")) };
	const FOperatorPoolInstanceInfo OtherInstanceInfo{ OtherEntryID, FOperatorPool::GetGeneration(), FTopLevelAssetPath(TEXT("/Game/Sounds/Sine"), TEXT("Sine")) };
	Pool->ReturnOperator(PluginInstanceInfo, FOperatorAndInputs{ MakeUnique<FNoOpOperator>(), FInputVertexInterfaceData(), nullptr });
	Pool->ReturnOperator(OtherInstanceInfo, FOperatorAndInputs{ MakeUnique<FNoOpOperator>(), FInputVertexInterfaceData(), nullptr });
	TestTrue(TEXT("Both operators are pooled"), WaitUntil([&]() { return GetNumPooled(Pool, PluginEntryID) == 1 && GetNumPooled(Pool, OtherEntryID) == 1; }));

	// A voice still plays one of the plugin's operators when it unmounts.
	FOperatorPoolInstanceInfo ClaimInstanceInfo = PluginInstanceInfo;
	FOperatorAndInputs Claim = Pool->ClaimOperator(ClaimInstanceInfo, FOperatorContext());
	Pool->ReturnOperator(PluginInstanceInfo, FOperatorAndInputs{ MakeUnique<FNoOpOperator>(), FInputVertexInterfaceData(), nullptr });
	TestTrue(TEXT("The plugin's graph has one pooled and one claimed operator"), WaitUntil([&]() { const FOperatorPoolEntryCounts Counts = GetCounts(Pool, PluginEntryID); return Counts.NumPooled == 1 && Counts.NumClaimed == 1; }));

	Pool->InvalidateGraphsInPath(TEXT("/OperatorCacheTestPlugin/"));
	TestEqual(TEXT("Unmounting the plugin drops its graph's pooled operator"), GetNumPooled(Pool, PluginEntryID), 0);
	TestEqual(TEXT("Unmounting the plugin leaves other graphs alone"), GetNumPooled(Pool, OtherEntryID), 1);

	if (Claim.Operator.IsValid())
	{
		Pool->ReturnOperator(ClaimInstanceInfo, MoveTemp(Claim));
	}
	FlushPipe(Pool);
	TestEqual(TEXT("An operator returned after the unmount is destroyed, not pooled"), GetNumPooled(Pool, PluginEntryID), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheBuildFinishingAfterInvalidationTest, "Audio.Metasound.OperatorCache.BuildFinishingAfterInvalidation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheBuildFinishingAfterInvalidationTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Build Finishing After Invalidation Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	Register(*Source);
	const TOptional<FOperatorPoolEntryID> EntryID = FindEntryID(*Source, *AudioDevice);
	if (!TestTrue(TEXT("The test MetaSound's graph is registered"), EntryID.IsSet()))
	{
		return false;
	}

	// The build starts before the graph is invalidated, and finishes after.
	const TSharedRef<std::atomic<bool>> GateOpen = BlockPipe(Pool);
	ON_SCOPE_EXIT
	{
		GateOpen->store(true);
	};
	Subsystem->PrecacheMetaSound(Source.Get(), 1);
	TestEqual(TEXT("The precache is building"), GetCounts(Pool, EntryID).NumBuilding, 1);

	Pool->InvalidateGraph(EntryID->GetGraphInstanceID());
	TestEqual(TEXT("A build that started before the invalidation doesn't count"), GetCounts(Pool, EntryID).NumBuilding, 0);

	GateOpen->store(true);
	FlushPipe(Pool);
	TestEqual(TEXT("The operator it built from the old graph is destroyed, not pooled"), GetNumPooled(Pool, EntryID), 0);

	Subsystem->RemoveCachedOperatorsForMetaSound(Source.Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheRemoveDuringBuildTest, "Audio.Metasound.OperatorCache.RemoveDuringBuild", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheRemoveDuringBuildTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Remove During Build Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	Register(*Source);
	const TOptional<FOperatorPoolEntryID> EntryID = FindEntryID(*Source, *AudioDevice);
	if (!TestTrue(TEXT("The test MetaSound's graph is registered"), EntryID.IsSet()))
	{
		return false;
	}

	// The precache is still queued when its operators are removed.
	const TSharedRef<std::atomic<bool>> GateOpen = BlockPipe(Pool);
	ON_SCOPE_EXIT
	{
		GateOpen->store(true);
	};
	Subsystem->PrecacheMetaSound(Source.Get(), 1);
	Subsystem->RemoveCachedOperatorsForMetaSound(Source.Get());
	TestEqual(TEXT("A removed build doesn't count"), GetCounts(Pool, EntryID).NumBuilding, 0);

	GateOpen->store(true);
	FlushPipe(Pool);
	TestEqual(TEXT("A build queued before the removal doesn't refill the pool"), GetNumPooled(Pool, EntryID), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCachePoolReleasedOffGameThreadTest, "Audio.Metasound.OperatorCache.PoolReleasedOffGameThread", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCachePoolReleasedOffGameThreadTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	// Creating and destroying a device must not overlap the audio thread. The audio thread runs in -game.
	FAudioThreadSuspendContext SuspendAudioThread;

	FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
	if (!TestNotNull(TEXT("An audio device manager exists"), DeviceManager))
	{
		return false;
	}

	FAudioDeviceParams Params;
	Params.Scope = EAudioDeviceScope::Unique;
	Params.RenderMode = Audio::EDeviceRenderMode::Deterministic;
	FAudioDeviceHandle Device = DeviceManager->RequestAudioDevice(Params);
	if (!TestTrue(TEXT("Created an audio device"), Device.IsValid()))
	{
		return false;
	}

	TSharedPtr<FOperatorPool> Pool = GetOperatorPool(Device.GetDeviceID());
	if (!TestNotNull(TEXT("The device has an operator pool"), Pool.Get()))
	{
		return false;
	}

	// The pool destroys its pooled operators, so the probe shows which thread destroyed the pool.
	const FOperatorPoolEntryID ProbeEntryID(FGuid::NewGuid(), FOperatorSettings(48000, 100));
	const TSharedRef<FDestructionLog> ProbeLog = MakeShared<FDestructionLog>();
	Pool->AddOperator(ProbeEntryID, MakeUnique<FDestructionProbeOperator>(ProbeLog), FInputVertexInterfaceData());
	if (!TestTrue(TEXT("The probe operator is pooled"), WaitUntil([&]() { return Pool->GetNumCachedOperatorsWithID(ProbeEntryID) == 1; })))
	{
		return false;
	}

	// A worker holds the last reference when the device goes away, as a generator or pool task can.
	const TWeakPtr<FOperatorPool> WeakPool = Pool;
	std::atomic<bool> bDeviceReleased = false;
	std::atomic<bool> bWorkerReleased = false;
	UE::Tasks::FTask Worker = UE::Tasks::Launch(UE_SOURCE_LOCATION, [WorkerPool = MoveTemp(Pool), &bDeviceReleased, &bWorkerReleased]() mutable
		{
			while (!bDeviceReleased.load())
			{
				FPlatformProcess::Sleep(0.001f);
			}

			WorkerPool.Reset();
			bWorkerReleased.store(true);
		});
	ON_SCOPE_EXIT
	{
		bDeviceReleased.store(true);
		Worker.Wait();
	};

	Device.Reset();
	TestTrue(TEXT("The worker's reference keeps the pool alive after its device is destroyed"), WeakPool.IsValid() && !ProbeLog->bDestroyed.load());

	bDeviceReleased.store(true);
	TestTrue(TEXT("The pool is released from the worker and then destroyed"), WaitUntil([&]() { return bWorkerReleased.load() && ProbeLog->bDestroyed.load(); }));
	TestTrue(TEXT("The pool is destroyed on the game thread, not on the worker that released it"), ProbeLog->bDestroyedOnGameThread.load());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheManualPrecacheReRegisterTest, "Audio.Metasound.OperatorCache.ManualPrecacheReRegister", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheManualPrecacheReRegisterTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Manual Precache Re-Register Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	Subsystem->PrecacheMetaSound(Source.Get(), 2);
	const TOptional<FOperatorPoolEntryID> EntryID = FindEntryID(*Source, *AudioDevice);
	if (!TestTrue(TEXT("The test MetaSound's graph is registered"), EntryID.IsSet()))
	{
		return false;
	}

	TestTrue(TEXT("Precaching 2 instances caches 2"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 2; }));

	// The precache record keeps the largest count any caller asked for. TouchOrPrecacheMetaSound does the same.
	Subsystem->PrecacheMetaSound(Source.Get(), 1);
	TestTrue(TEXT("A second precache builds what it asks for"), WaitUntil([&]() { const FOperatorPoolEntryCounts Counts = GetCounts(Pool, EntryID); return Counts.NumPooled == 3 && Counts.NumBuilding == 0; }));

	// A voice holds one instance when the graph registers again.
	FOperatorPoolInstanceInfo InstanceInfo{ EntryID.GetValue() };
	FOperatorAndInputs Claim = ClaimFromPool(Pool, EntryID.GetValue(), InstanceInfo, FindGraph(*Source));
	if (!TestTrue(TEXT("A voice claims a precached instance"), Claim.Operator.IsValid()))
	{
		return false;
	}

	// Re-register twice. The second registration drops the builds of the first.
	ReRegister(*Source);
	ReRegister(*Source);
	TestTrue(TEXT("Re-registering rebuilds the most the callers asked for, 2"), WaitUntil([&]() { const FOperatorPoolEntryCounts Counts = GetCounts(Pool, EntryID); return Counts.NumPooled == 2 && Counts.NumBuilding == 0; }));
	FlushPipe(Pool);
	TestEqual(TEXT("Re-registering twice leaves 2"), GetNumPooled(Pool, EntryID), 2);

	Pool->ReturnOperator(InstanceInfo, MoveTemp(Claim));
	FlushPipe(Pool);
	TestEqual(TEXT("The instance from before re-registering is destroyed when its voice returns it"), GetNumPooled(Pool, EntryID), 2);

	Subsystem->RemoveCachedOperatorsForMetaSound(Source.Get());
	TestTrue(TEXT("Removing the precache empties the pool"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 0; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheRemovePrecacheKeepsRetainedTest, "Audio.Metasound.OperatorCache.RemovePrecacheKeepsRetained", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheRemovePrecacheKeepsRetainedTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Remove Precache Keeps Retained Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	TSharedPtr<FRetainedOperatorsHandle> Handle = Subsystem->RetainOperators(Source.Get(), 2);
	const TOptional<FOperatorPoolEntryID> EntryID = FindEntryID(*Source, *AudioDevice);
	TestTrue(TEXT("The handle caches 2 instances"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 2; }));

	// Removing the cached operators of a sound clears its entry, retained or not.
	Subsystem->PrecacheMetaSound(Source.Get(), 1);
	Subsystem->RemoveCachedOperatorsForMetaSound(Source.Get());
	TestTrue(TEXT("The held handle builds its 2 instances back"), WaitUntil([&]() { const FOperatorPoolEntryCounts Counts = GetCounts(Pool, EntryID); return Counts.NumPooled == 2 && Counts.NumBuilding == 0; }));

	Handle.Reset();
	EvictUnretained(Pool);
	TestEqual(TEXT("Releasing the handle lets eviction take everything"), GetNumPooled(Pool, EntryID), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheManualPrecacheDestroyedTest, "Audio.Metasound.OperatorCache.ManualPrecacheDestroyed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheManualPrecacheDestroyedTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Manual Precache Destroyed Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	const FSoftObjectPath SoundPath(Source.Get());
	Subsystem->PrecacheMetaSound(Source.Get(), 1);
	const TOptional<FOperatorPoolEntryID> EntryID = FindEntryID(*Source, *AudioDevice);
	TestTrue(TEXT("Precaching caches 1 instance"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 1; }));

	// A precache doesn't keep its asset loaded, so garbage collection can take it.
	const TWeakObjectPtr<UMetaSoundSource> WeakSource = Source.Get();
	Source.Reset();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	if (WeakSource.IsValid())
	{
		AddWarning(TEXT("Something other than the precache still references the test MetaSound, so its collection is not checked."));
		Subsystem->RemoveCachedOperatorsForMetaSound(WeakSource.Get());
		return true;
	}

	FMetaSoundCacheSubsystemTestAccess::ReconcileAllEntries(*Subsystem);
	TestFalse(TEXT("A collected asset's manual precache is forgotten, not rebuilt"), FMetaSoundCacheSubsystemTestAccess::HasManualPrecache(*Subsystem, SoundPath));
	EvictUnretained(Pool);
	TestEqual(TEXT("A collected asset's precached instances are not retained"), GetNumPooled(Pool, EntryID), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCachePluginUnmountReleasesRequestTest, "Audio.Metasound.OperatorCache.PluginUnmountReleasesRequest", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCachePluginUnmountReleasesRequestTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Plugin Unmount Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	TSharedPtr<FRetainedOperatorsHandle> Handle = Subsystem->RetainOperators(Source.Get(), 1);
	const TOptional<FOperatorPoolEntryID> EntryID = FindEntryID(*Source, *AudioDevice);
	TestTrue(TEXT("The handle caches 1 instance"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 1; }));
	TestTrue(TEXT("The handle holds the asset"), FMetaSoundCacheSubsystemTestAccess::GetRequestedMetaSound(*Subsystem, *Source) == Source.Get());

	// A plugin unmount calls ReleaseMetaSoundsInPath. The asset's package path stands in for the plugin's path.
	FMetaSoundCacheSubsystemTestAccess::ReleaseMetaSoundsInPath(*Subsystem, Source->GetPackage()->GetName());
	TestNull(TEXT("Unmounting the asset's path releases the handle's hold on it"), FMetaSoundCacheSubsystemTestAccess::GetRequestedMetaSound(*Subsystem, *Source));
	TestEqual(TEXT("Unmounting the asset's path drops its pooled operators"), GetNumPooled(Pool, EntryID), 0);
	PumpGameThread(0.1);
	TestEqual(TEXT("Nothing rebuilds for a released asset"), GetCounts(Pool, EntryID).NumBuilding + GetNumPooled(Pool, EntryID), 0);

	Handle.Reset();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheReleaseWhileClaimedTest, "Audio.Metasound.OperatorCache.ReleaseWhileClaimed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheReleaseWhileClaimedTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Release While Claimed Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	TSharedPtr<FRetainedOperatorsHandle> Handle = Subsystem->RetainOperators(Source.Get(), 2);
	const TOptional<FOperatorPoolEntryID> EntryID = FindEntryID(*Source, *AudioDevice);
	if (!TestTrue(TEXT("The test MetaSound's graph is registered"), EntryID.IsSet()))
	{
		return false;
	}
	TestTrue(TEXT("The handle caches 2 instances"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 2; }));

	FOperatorPoolInstanceInfo InstanceInfo{ EntryID.GetValue() };
	FOperatorAndInputs Claim = ClaimFromPool(Pool, EntryID.GetValue(), InstanceInfo, FindGraph(*Source));
	if (!TestTrue(TEXT("A voice claims a retained instance"), Claim.Operator.IsValid()))
	{
		return false;
	}

	TestEqual(TEXT("The claimed instance counts as claimed"), GetCounts(Pool, EntryID).NumClaimed, 1);
	Handle->SetNumInstances(1);
	Handle->SetNumInstances(2);
	PumpGameThread(0.1);
	TestEqual(TEXT("A claimed instance still counts, so reconciling builds nothing"), GetCounts(Pool, EntryID).NumBuilding, 0);

	Handle.Reset();
	EvictUnretained(Pool);
	TestEqual(TEXT("Releasing the handle lets eviction take the pooled instance"), GetNumPooled(Pool, EntryID), 0);

	Pool->ReturnOperator(InstanceInfo, MoveTemp(Claim));
	TestTrue(TEXT("The returned instance goes back to the pool"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 1; }));
	EvictUnretained(Pool);
	TestEqual(TEXT("Eviction can take the returned instance"), GetNumPooled(Pool, EntryID), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheSettingsChangeTest, "Audio.Metasound.OperatorCache.SettingsChange", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheSettingsChangeTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Settings Change Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	TSharedPtr<FRetainedOperatorsHandle> Handle = Subsystem->RetainOperators(Source.Get(), 1);
	const TOptional<FOperatorPoolEntryID> OldEntryID = FindEntryID(*Source, *AudioDevice);
	TestTrue(TEXT("The handle caches 1 instance"), WaitUntil([&]() { return GetNumPooled(Pool, OldEntryID) == 1; }));

	{
		// A new block rate gives the re-registered graph new operator settings.
		const FScopedCVar<float> BlockRate(TEXT("au.MetaSound.BlockRate"), 37.f);
		ReRegister(*Source);

		const TOptional<FOperatorPoolEntryID> NewEntryID = FindEntryID(*Source, *AudioDevice);
		if (!TestTrue(TEXT("The graph registers again with new operator settings"), NewEntryID.IsSet() && NewEntryID != OldEntryID))
		{
			return false;
		}

		TestTrue(TEXT("The handle rebuilds 1 instance with the new settings"), WaitUntil([&]() { return GetNumPooled(Pool, NewEntryID) == 1; }));

		Handle->SetNumInstances(2);
		TestTrue(TEXT("Raising the handle builds a second instance"), WaitUntil([&]() { return GetNumPooled(Pool, NewEntryID) == 2; }));

		Handle.Reset();
		EvictUnretained(Pool);
		TestEqual(TEXT("Releasing the handle lets eviction take everything"), GetNumPooled(Pool, NewEntryID), 0);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheSyncRetrievalChangeTest, "Audio.Metasound.OperatorCache.SyncRetrievalChange", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheSyncRetrievalChangeTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Sync Retrieval Change Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);

	// The gate holds the build on the pipe until the cvar switch.
	const TSharedRef<std::atomic<bool>> GateOpen = BlockPipe(Pool);
	ON_SCOPE_EXIT
	{
		GateOpen->store(true);
	};

	TSharedPtr<FRetainedOperatorsHandle> Handle;
	TOptional<FOperatorPoolEntryID> EntryID;
	{
		// Queue the build to fetch its graph on the pipe, then switch to fetching on the caller before it runs.
		const FScopedCVar<bool> AsyncRetrieval(TEXT("au.MetaSound.OperatorPoolSyncGraphRetrieval"), false);
		Handle = Subsystem->RetainOperators(Source.Get(), 2);
		const FScopedCVar<bool> SyncRetrieval(TEXT("au.MetaSound.OperatorPoolSyncGraphRetrieval"), true);
		GateOpen->store(true);

		EntryID = FindEntryID(*Source, *AudioDevice);
		TestTrue(TEXT("The handle caches 2 instances"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 2; }));
	}

	// A build still counted as building would block this one.
	Handle->SetNumInstances(3);
	TestTrue(TEXT("Raising the handle builds a third instance"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 3; }));

	Handle.Reset();
	EvictUnretained(Pool);
	TestEqual(TEXT("Releasing the handle lets eviction take everything"), GetNumPooled(Pool, EntryID), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheBlueprintHandlesTest, "Audio.Metasound.OperatorCache.BlueprintHandles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheBlueprintHandlesTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Blueprint Handles Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	// Blueprint compares structs by their reflected properties.
	const UScriptStruct* HandleStruct = FMetaSoundRetainedOperatorsHandle::StaticStruct();
	FMetaSoundRetainedOperatorsHandle First = Subsystem->K2_RetainOperators(Source.Get(), 1);
	FMetaSoundRetainedOperatorsHandle Second = Subsystem->K2_RetainOperators(Source.Get(), 1);
	const FMetaSoundRetainedOperatorsHandle CopyOfFirst = First;

	TestFalse(TEXT("Two handles for one MetaSound compare unequal"), HandleStruct->CompareScriptStruct(&First, &Second, PPF_None));
	TestTrue(TEXT("A copy of a handle compares equal to it"), HandleStruct->CompareScriptStruct(&First, &CopyOfFirst, PPF_None));
	TestEqual(TEXT("Both handles count"), UMetaSoundCacheSubsystem::GetRequestedOperatorInstances(First) + UMetaSoundCacheSubsystem::GetRequestedOperatorInstances(Second), 2);

	UMetaSoundCacheSubsystem::ReleaseRetainedOperators(First);
	UMetaSoundCacheSubsystem::ReleaseRetainedOperators(Second);
	TestTrue(TEXT("A released handle still compares equal to its copy"), HandleStruct->CompareScriptStruct(&First, &CopyOfFirst, PPF_None));
	TestEqual(TEXT("A copy of a released handle requests nothing"), UMetaSoundCacheSubsystem::GetRequestedOperatorInstances(CopyOfFirst), 0);

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	const TOptional<FOperatorPoolEntryID> EntryID = FindEntryID(*Source, *AudioDevice);
	WaitUntil([&]() { return GetCounts(Pool, EntryID).NumBuilding == 0; });
	EvictUnretained(Pool);
	TestEqual(TEXT("Releasing both handles lets eviction take everything"), GetNumPooled(Pool, EntryID), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheAddAndClaimTest, "Audio.Metasound.OperatorCache.AddAndClaim", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheAddAndClaimTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	const TSharedPtr<FOperatorPool> Pool = MakeShared<FOperatorPool>();
	ON_SCOPE_EXIT
	{
		Pool->StopAsyncTasks();
	};

	const FOperatorPoolEntryID EntryID(FGuid::NewGuid(), FOperatorSettings(48000, 100));
	const FOperatorPoolEntryID OtherSettingsEntryID(EntryID.GetGraphInstanceID(), FOperatorSettings(44100, 100));

	TestFalse(TEXT("An empty pool misses"), Pool->ClaimOperator(EntryID, FOperatorContext()).Operator.IsValid());

	Pool->AddOperator(EntryID, MakeUnique<FNoOpOperator>(), FInputVertexInterfaceData());
	Pool->AddOperator(EntryID, MakeUnique<FNoOpOperator>(), FInputVertexInterfaceData());
	TestTrue(TEXT("The pool holds both added operators"), WaitUntil([&]() { return Pool->GetNumCachedOperatorsWithID(EntryID) == 2; }));
	TestEqual(TEXT("Added operators count as pooled"), Pool->GetEntryCounts(EntryID).NumPooled, 2);

	TestFalse(TEXT("A claim with other operator settings misses"), Pool->ClaimOperator(OtherSettingsEntryID, FOperatorContext()).Operator.IsValid());

	FOperatorAndInputs Claim = Pool->ClaimOperator(EntryID, FOperatorContext());
	TestTrue(TEXT("A claim by entry ID takes a pooled operator"), Claim.Operator.IsValid());
	TestEqual(TEXT("The claim leaves one pooled operator"), Pool->GetNumCachedOperatorsWithID(EntryID), 1);

	if (Claim.Operator.IsValid())
	{
		Pool->AddOperator(EntryID, MoveTemp(Claim));
		TestTrue(TEXT("Adding the claimed operator back pools it"), WaitUntil([&]() { return Pool->GetNumCachedOperatorsWithID(EntryID) == 2; }));
	}

	Pool->RemoveOperatorsWithID(EntryID);
	TestEqual(TEXT("Removing the entry empties it before it returns"), Pool->GetNumCachedOperatorsWithID(EntryID), 0);
	TestFalse(TEXT("A removed entry misses"), Pool->ClaimOperator(EntryID, FOperatorContext()).Operator.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheLeastRecentlyUsedTest, "Audio.Metasound.OperatorCache.LeastRecentlyUsed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheLeastRecentlyUsedTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	// -1 leaves the limit to SetMaxNumOperators.
	const FScopedCVar<int32> MaxNumOperators(TEXT("au.MetaSound.Experimental.OperatorPool.SetMaxNumOperators"), -1);

	const TSharedPtr<FOperatorPool> Pool = MakeShared<FOperatorPool>();
	ON_SCOPE_EXIT
	{
		Pool->StopAsyncTasks();
	};
	Pool->SetMaxNumOperators(2);

	const FOperatorPoolEntryID EntryA(FGuid::NewGuid(), FOperatorSettings(48000, 100));
	const FOperatorPoolEntryID EntryB(FGuid::NewGuid(), FOperatorSettings(48000, 100));
	const FOperatorPoolEntryID EntryC(FGuid::NewGuid(), FOperatorSettings(48000, 100));
	const TSharedRef<FDestructionLog> LogA = MakeShared<FDestructionLog>();
	const TSharedRef<FDestructionLog> LogB = MakeShared<FDestructionLog>();
	const TSharedRef<FDestructionLog> LogC = MakeShared<FDestructionLog>();

	Pool->AddOperator(EntryA, MakeUnique<FDestructionProbeOperator>(LogA), FInputVertexInterfaceData());
	Pool->AddOperator(EntryB, MakeUnique<FDestructionProbeOperator>(LogB), FInputVertexInterfaceData());
	TestTrue(TEXT("A pool under its limit keeps both operators"), WaitUntil([&]() { return Pool->GetNumCachedOperatorsWithID(EntryA) == 1 && Pool->GetNumCachedOperatorsWithID(EntryB) == 1; }));

	// Touching A makes B the least recently used.
	Pool->TouchOperators(EntryA);
	Pool->AddOperator(EntryC, MakeUnique<FDestructionProbeOperator>(LogC), FInputVertexInterfaceData());
	TestTrue(TEXT("Going over the limit evicts the least recently used operator"), WaitUntil([&]() { return LogB->bDestroyed.load(); }));
	TestEqual(TEXT("The touched operator stays"), Pool->GetNumCachedOperatorsWithID(EntryA), 1);
	TestEqual(TEXT("The newest operator stays"), Pool->GetNumCachedOperatorsWithID(EntryC), 1);
	TestEqual(TEXT("The evicted entry is empty"), Pool->GetNumCachedOperatorsWithID(EntryB), 0);
	TestFalse(TEXT("Eviction destroys only what it evicts"), LogA->bDestroyed.load() || LogC->bDestroyed.load());

	// The cvar overrides the pool's own limit.
	{
		const FScopedCVar<int32> OverrideLimit(TEXT("au.MetaSound.Experimental.OperatorPool.SetMaxNumOperators"), 1);
		const FOperatorPoolEntryID EntryD(FGuid::NewGuid(), FOperatorSettings(48000, 100));
		Pool->AddOperator(EntryD, MakeUnique<FNoOpOperator>(), FInputVertexInterfaceData());
		TestTrue(TEXT("A cvar limit of 1 evicts down to the newest operator"), WaitUntil([&]() { return LogA->bDestroyed.load() && LogC->bDestroyed.load(); }));
		TestEqual(TEXT("The newest operator stays under the cvar limit"), Pool->GetNumCachedOperatorsWithID(EntryD), 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheAssetClassIDTest, "Audio.Metasound.OperatorCache.AssetClassID", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheAssetClassIDTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Asset Class ID Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	Subsystem->PrecacheMetaSound(Source.Get(), 2);
	const TOptional<FOperatorPoolEntryID> EntryID = FindEntryID(*Source, *AudioDevice);
	const TOptional<FGuid> AssetClassID = FindAssetClassID(*Source);
	if (!TestTrue(TEXT("The test MetaSound is registered and has an asset class ID"), EntryID.IsSet() && AssetClassID.IsSet()))
	{
		return false;
	}

	TestTrue(TEXT("Precaching 2 instances caches 2"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 2; }));
	TestEqual(TEXT("The asset class ID finds the precached operators"), Pool->GetNumCachedOperatorsWithAssetClassID(AssetClassID.GetValue()), 2);

	Pool->TouchOperatorsViaAssetClassID(AssetClassID.GetValue(), 2);
	TestEqual(TEXT("Touching by asset class ID keeps the operators"), Pool->GetNumCachedOperatorsWithAssetClassID(AssetClassID.GetValue()), 2);

	Subsystem->RemoveCachedOperatorsForMetaSound(Source.Get());
	TestTrue(TEXT("Removing the cached operators empties the entry"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 0; }));
	TestEqual(TEXT("The asset class ID finds nothing after the removal"), Pool->GetNumCachedOperatorsWithAssetClassID(AssetClassID.GetValue()), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheTouchOrPrecacheTest, "Audio.Metasound.OperatorCache.TouchOrPrecache", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheTouchOrPrecacheTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Touch Or Precache Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	Subsystem->TouchOrPrecacheMetaSound(Source.Get(), 2);
	const TOptional<FOperatorPoolEntryID> EntryID = FindEntryID(*Source, *AudioDevice);
	if (!TestTrue(TEXT("The test MetaSound's graph is registered"), EntryID.IsSet()))
	{
		return false;
	}

	TestTrue(TEXT("Touching an uncached MetaSound precaches it"), WaitUntil([&]() { const FOperatorPoolEntryCounts Counts = GetCounts(Pool, EntryID); return Counts.NumPooled == 2 && Counts.NumBuilding == 0; }));

	Subsystem->TouchOrPrecacheMetaSound(Source.Get(), 2);
	FlushPipe(Pool);
	TestEqual(TEXT("Touching a cached MetaSound builds nothing"), GetNumPooled(Pool, EntryID), 2);

	Subsystem->TouchOrPrecacheMetaSound(Source.Get(), 3);
	TestTrue(TEXT("Touching for more instances builds the missing one"), WaitUntil([&]() { const FOperatorPoolEntryCounts Counts = GetCounts(Pool, EntryID); return Counts.NumPooled >= 3 && Counts.NumBuilding == 0; }));
	FlushPipe(Pool);
	TestEqual(TEXT("Touching for 3 instances leaves 3"), GetNumPooled(Pool, EntryID), 3);

	Subsystem->RemoveCachedOperatorsForMetaSound(Source.Get());
	TestTrue(TEXT("Removing the precache empties the pool"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 0; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheGeneratorClaimTest, "Audio.Metasound.OperatorCache.GeneratorClaim", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheGeneratorClaimTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	FAudioDevice* AudioDevice = nullptr;
	UMetaSoundCacheSubsystem* Subsystem = GetMainCacheSubsystem(AudioDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), Subsystem))
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Generator Claim Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> Pool = GetOperatorPool(AudioDevice->DeviceID);
	TSharedPtr<FRetainedOperatorsHandle> Handle = Subsystem->RetainOperators(Source.Get(), 1);
	const TOptional<FOperatorPoolEntryID> EntryID = FindEntryID(*Source, *AudioDevice);
	if (!TestTrue(TEXT("The handle caches 1 instance"), WaitUntil([&]() { return GetNumPooled(Pool, EntryID) == 1; })))
	{
		return false;
	}

	ISoundGeneratorPtr FirstVoice = CreateGenerator(*Source, *AudioDevice);
	TestTrue(TEXT("A voice claims the pooled instance when its generator is created"), FirstVoice.IsValid() && GetCounts(Pool, EntryID).NumClaimed == 1 && GetNumPooled(Pool, EntryID) == 0);

	// The pool is empty, so the second voice builds its own operator.
	ISoundGeneratorPtr SecondVoice = CreateGenerator(*Source, *AudioDevice);
	TestTrue(TEXT("A voice that misses doesn't claim"), SecondVoice.IsValid() && GetCounts(Pool, EntryID).NumClaimed == 1);

	EndGenerator(*Source, FirstVoice);
	TestTrue(TEXT("Ending the voice returns its operator to the pool"), WaitUntil([&]() { const FOperatorPoolEntryCounts Counts = GetCounts(Pool, EntryID); return Counts.NumPooled == 1 && Counts.NumClaimed == 0; }));

	ISoundGeneratorPtr ThirdVoice = CreateGenerator(*Source, *AudioDevice);
	TestTrue(TEXT("A later voice claims the returned operator"), ThirdVoice.IsValid() && GetCounts(Pool, EntryID).NumClaimed == 1);

	EndGenerator(*Source, SecondVoice);
	EndGenerator(*Source, ThirdVoice);
	TestTrue(TEXT("Ending the voices returns the claimed operator"), WaitUntil([&]() { const FOperatorPoolEntryCounts Counts = GetCounts(Pool, EntryID); return Counts.NumPooled >= 1 && Counts.NumClaimed == 0; }));

	Handle.Reset();
	EvictUnretained(Pool);
	TestEqual(TEXT("Releasing the handle lets eviction take everything"), GetNumPooled(Pool, EntryID), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioMetasoundOperatorCacheTwoDevicesPlaybackTest, "Audio.Metasound.OperatorCache.TwoDevicesPlayback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FAudioMetasoundOperatorCacheTwoDevicesPlaybackTest::RunTest(const FString& Parameters)
{
	using namespace Metasound;
	using namespace Metasound::OperatorCacheTestPrivate;

	// Creating and destroying a device must not overlap the audio thread. The audio thread runs in -game.
	FAudioThreadSuspendContext SuspendAudioThread;

	FAudioDevice* MainDevice = nullptr;
	UMetaSoundCacheSubsystem* MainSubsystem = GetMainCacheSubsystem(MainDevice);
	if (!TestNotNull(TEXT("Main audio device has a MetaSound cache subsystem"), MainSubsystem) || !MainDevice)
	{
		return false;
	}

	FAudioDeviceHandle SecondDevice = CreateDeterministicDevice();
	UMetaSoundCacheSubsystem* SecondSubsystem = SecondDevice.IsValid() ? SecondDevice->GetSubsystem<UMetaSoundCacheSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("A second audio device has a MetaSound cache subsystem"), SecondSubsystem) || !SecondSubsystem)
	{
		return false;
	}

	const TStrongObjectPtr<UMetaSoundSource> Source(CreateSineMetaSound(*this, "Operator Cache Two Devices Playback Test"));
	if (!TestNotNull(TEXT("Built a test MetaSound"), Source.Get()))
	{
		return false;
	}

	const TSharedPtr<FOperatorPool> MainPool = GetOperatorPool(MainDevice->DeviceID);
	const TSharedPtr<FOperatorPool> SecondPool = GetOperatorPool(SecondDevice.GetDeviceID());
	TSharedPtr<FRetainedOperatorsHandle> MainHandle = MainSubsystem->RetainOperators(Source.Get(), 1);
	TSharedPtr<FRetainedOperatorsHandle> SecondHandle = SecondSubsystem->RetainOperators(Source.Get(), 2);
	const TOptional<FOperatorPoolEntryID> MainEntryID = FindEntryID(*Source, *MainDevice);
	const TOptional<FOperatorPoolEntryID> SecondEntryID = FindEntryID(*Source, *SecondDevice.GetAudioDevice());

	TestTrue(TEXT("Each device caches the count its own handle asks for"), WaitUntil([&]() { return GetNumPooled(MainPool, MainEntryID) == 1 && GetNumPooled(SecondPool, SecondEntryID) == 2; }));

	// A voice claims from the pool of the device it plays on.
	ISoundGeneratorPtr SecondVoice = CreateGenerator(*Source, *SecondDevice.GetAudioDevice());
	TestTrue(TEXT("A voice on the second device claims from the second device's pool"), SecondVoice.IsValid() && GetCounts(SecondPool, SecondEntryID).NumClaimed == 1 && GetNumPooled(SecondPool, SecondEntryID) == 1);
	TestTrue(TEXT("A voice on the second device leaves the main device's pool alone"), GetNumPooled(MainPool, MainEntryID) == 1 && GetCounts(MainPool, MainEntryID).NumClaimed == 0);

	ISoundGeneratorPtr MainVoice = CreateGenerator(*Source, *MainDevice);
	TestTrue(TEXT("A voice on the main device claims from the main device's pool"), MainVoice.IsValid() && GetCounts(MainPool, MainEntryID).NumClaimed == 1 && GetNumPooled(MainPool, MainEntryID) == 0);
	TestEqual(TEXT("A voice on the main device leaves the second device's pool alone"), GetNumPooled(SecondPool, SecondEntryID), 1);

	EndGenerator(*Source, SecondVoice);
	EndGenerator(*Source, MainVoice);
	TestTrue(TEXT("Each voice returns its operator to its own device's pool"), WaitUntil([&]() { return GetNumPooled(MainPool, MainEntryID) == 1 && GetNumPooled(SecondPool, SecondEntryID) == 2; }));

	// Re-registering invalidates the graph on every device. Each handle rebuilds its own count.
	ReRegister(*Source);
	TestTrue(TEXT("Re-registering empties the graph's entry on both devices"), GetNumPooled(MainPool, MainEntryID) == 0 && GetNumPooled(SecondPool, SecondEntryID) == 0);
	TestTrue(TEXT("Each device rebuilds its handle's count"), WaitUntil([&]() { return GetNumPooled(MainPool, MainEntryID) == 1 && GetNumPooled(SecondPool, SecondEntryID) == 2; }));

	SecondHandle.Reset();
	EvictUnretained(SecondPool);
	TestEqual(TEXT("Releasing the second device's handle lets its pool evict"), GetNumPooled(SecondPool, SecondEntryID), 0);
	TestEqual(TEXT("The main device's handle still retains its instance"), GetNumPooled(MainPool, MainEntryID), 1);

	MainHandle.Reset();
	EvictUnretained(MainPool);
	TestEqual(TEXT("Releasing the main device's handle lets its pool evict"), GetNumPooled(MainPool, MainEntryID), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
