// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MHTechTrackerModels.h"

#include "Engine/StreamableManager.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "MHTechModelLoad.h"
#include "MHTechLandmarkTracker.h"
#include "MHTechTrackerTestRuntime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Notifications/SNotificationList.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
namespace
{
	class FTestTrackerInstance : public UE::NNE::IModelInstanceCPU
	{
	public:
		virtual TConstArrayView<UE::NNE::FTensorDesc> GetInputTensorDescs() const override
		{
			return {};
		}

		virtual TConstArrayView<UE::NNE::FTensorDesc> GetOutputTensorDescs() const override
		{
			return {};
		}

		virtual TConstArrayView<UE::NNE::FTensorShape> GetInputTensorShapes() const override
		{
			return {};
		}

		virtual TConstArrayView<UE::NNE::FTensorShape> GetOutputTensorShapes() const override
		{
			return {};
		}

		virtual ESetInputTensorShapesStatus SetInputTensorShapes(TConstArrayView<UE::NNE::FTensorShape>) override
		{
			return ESetInputTensorShapesStatus::Ok;
		}

		virtual ERunSyncStatus RunSync(TConstArrayView<UE::NNE::FTensorBindingCPU>, TConstArrayView<UE::NNE::FTensorBindingCPU>) override
		{
			return ERunSyncStatus::Ok;
		}
	};

	struct FInstanceControl
	{
		FEvent* Gate = FPlatformProcess::GetSynchEventFromPool(true);
		std::atomic<bool> bStarted{ false };
		std::atomic<bool> bFinished{ false };
		std::atomic<bool> bRanOnGameThread{ false };
		std::atomic<bool> bWaitSucceeded{ true };
		bool bBlock = false;
		bool bFail = false;

		~FInstanceControl()
		{
			FPlatformProcess::ReturnSynchEventToPool(Gate);
		}
	};

	class FTestTrackerModel : public UE::NNE::IModelCPU
	{
	public:
		explicit FTestTrackerModel(TSharedRef<FInstanceControl> InControl) : Control(InControl)
		{
		}

		virtual TSharedPtr<UE::NNE::IModelInstanceCPU> CreateModelInstanceCPU() override
		{
			Control->bRanOnGameThread.store(IsInGameThread());
			Control->bStarted.store(true);
			if (Control->bBlock)
			{
				Control->bWaitSucceeded.store(Control->Gate->Wait(10000));
			}
			Control->bFinished.store(true);
			if (Control->bFail)
			{
				return nullptr;
			}
			return MakeShared<FTestTrackerInstance>();
		}

	private:
		TSharedRef<FInstanceControl> Control;
	};

	struct FAsyncLoadTestState
	{
		TStrongObjectPtr<UMHTechTrackerModels> Asset{ NewObject<UMHTechTrackerModels>() };
		TStrongObjectPtr<UNNEModelData> Data{ NewObject<UNNEModelData>() };
		TStrongObjectPtr<UMHTechTrackerTestRuntime> Runtime{ NewObject<UMHTechTrackerTestRuntime>() };
		TSharedRef<FInstanceControl> Control = MakeShared<FInstanceControl>();
		TSharedPtr<FInstanceControl> OldControl;
		TSharedPtr<FStreamableHandle> LastHandle;
		TSharedPtr<FStreamableHandle> RetryHandle;
		int32 InlineFailures = 0;
		int32 RetryCallbacks = 0;
		int32 Callbacks = 0;
		int32 CancelledCallbacks = 0;
		bool bSuccess = false;
		bool bReadyInCallback = false;
		bool bCallbackOnGameThread = false;
		bool bHandleResetInCallback = false;
		int32 Phase = 0;
		double StartedAt = FPlatformTime::Seconds();

		void UseControl(TSharedRef<FInstanceControl> InControl)
		{
			Control = InControl;
			Runtime->ModelFactory = [InControl]()
			{
				return MakeShared<FTestTrackerModel>(InControl);
			};
		}

		void Invalidate()
		{
			Asset->SetNNEBackend(TEXT("UnavailableRuntime"));
			Asset->SetNNEBackend(Runtime->GetRuntimeName());
		}

		~FAsyncLoadTestState()
		{
			Control->Gate->Trigger();
			if (OldControl)
			{
				OldControl->Gate->Trigger();
			}
			Asset->CancelLoadTrackers();
			UE::NNE::UnregisterRuntime(TWeakInterfacePtr<INNERuntime>(Runtime.Get()));
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMHTechTrackerAsyncLoadTest, "MetaHuman.TechLandmarkTracking.AsyncInitialization", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechTrackerAsyncLoadTest::RunTest(const FString&)
{
	// The native operation is independently usable by synchronous and asynchronous callers.
	FMHTechModelLoad Failed;
	Failed.Factories.Add([]() -> FMHTechModelLoad::FInstance { return MakeShared<FTestTrackerInstance>(); });
	Failed.Factories.Add([]() -> FMHTechModelLoad::FInstance { return {}; });
	TestFalse(TEXT("Null instance fails initialization"), Failed.CreateInstances());
	TestTrue(TEXT("Failure discards partial models"), Failed.Instances.IsEmpty());
	FMHTechModelLoad Cancelled;
	Cancelled.Factories.Add(
		[&Cancelled]() -> FMHTechModelLoad::FInstance
		{
			Cancelled.bCancelled.store(true);
			return MakeShared<FTestTrackerInstance>();
		});
	TestFalse(TEXT("Cancellation discards the result"), Cancelled.CreateInstances());
	TestTrue(TEXT("Cancellation leaves no partial models"), Cancelled.Instances.IsEmpty());

	const TSharedRef<FAsyncLoadTestState> State = MakeShared<FAsyncLoadTestState>();
	UMHTechTrackerModels* Asset = State->Asset.Get();
	Asset->FaceDetectorModelData = State->Data.Get();
	Asset->FullFaceTrackerModelData = State->Data.Get();
	Asset->BrowsDenseTrackerModelData = State->Data.Get();
	Asset->EyesDenseTrackerModelData = State->Data.Get();
	Asset->MouthDenseTrackerModelData = State->Data.Get();
	Asset->LipzipDenseTrackerModelData = State->Data.Get();
	Asset->NasioLabialsDenseTrackerModelData = State->Data.Get();
	Asset->ChinDenseTrackerModelData = State->Data.Get();
	Asset->TeethDenseTrackerModelData = State->Data.Get();
	Asset->TeethConfidenceTrackerModelData = State->Data.Get();
	if (!TestTrue(
			TEXT("Register fixture backend"), UE::NNE::RegisterRuntime(TWeakInterfacePtr<INNERuntime>(State->Runtime.Get())) == UE::NNE::EResultStatus::Ok))
	{
		return false;
	}
	Asset->SetNNEBackend(State->Runtime->GetRuntimeName());
	State->Control->bBlock = true;
	State->UseControl(State->Control);
	const TWeakPtr<FAsyncLoadTestState> WeakState = State;
	auto Load = [WeakState]()
	{
		if (const TSharedPtr<FAsyncLoadTestState> Pinned = WeakState.Pin())
		{
			Pinned->Asset->LoadTrackers(false,
				[WeakState](bool bSucceeded)
				{
					if (const TSharedPtr<FAsyncLoadTestState> Current = WeakState.Pin())
					{
						++Current->Callbacks;
						Current->bSuccess = bSucceeded;
						Current->bReadyInCallback = Current->Asset->AreTrackerModelsLoaded();
						Current->bCallbackOnGameThread = IsInGameThread();
						Current->bHandleResetInCallback = !Current->Asset->TrackersLoadHandle.IsValid();
					}
				});
			Pinned->LastHandle = Pinned->Asset->TrackersLoadHandle;
		}
	};
	Load();
	Load();
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(
		[this, State, Load, WeakState]()
		{
			if (FPlatformTime::Seconds() - State->StartedAt > 25.0)
			{
				AddError(FString::Printf(TEXT("Tracker load phase %d timed out"), State->Phase));
				return true;
			}
			switch (State->Phase)
			{
				case 0:
					if (!State->Control->bStarted.load())
					{
						return false;
					}
					TestFalse(TEXT("Instance creation runs off the game thread"), State->Control->bRanOnGameThread.load());
					TestTrue(TEXT("Loading includes the blocked instance phase"), State->Asset->IsLoadingTrackers());
					TestFalse(TEXT("No readiness before all instances exist"), State->Asset->AreTrackerModelsLoaded());
					TestEqual(TEXT("Callbacks wait for instances"), State->Callbacks, 0);
					State->Control->Gate->Trigger();
					break;
				case 1:
					if (State->Callbacks < 2)
					{
						return false;
					}
					TestEqual(TEXT("Both consumers receive exactly one completion"), State->Callbacks, 2);
					TestTrue(TEXT("Editor continued while worker waited"), State->Control->bWaitSucceeded.load());
					TestTrue(TEXT("Ready during successful callback"), State->bSuccess && State->bReadyInCallback && State->bCallbackOnGameThread);
					TestFalse(TEXT("Loading finishes before notification"), State->Asset->IsLoadingTrackers());
					TestTrue(TEXT("Successful load keeps its asset handle active"), State->LastHandle.IsValid() && State->LastHandle->IsActive());
					Load();
					TestTrue(TEXT("Synchronous takeover uses cached models"), State->Asset->LoadTrackersSynchronous());
					TestEqual(TEXT("Takeover notifies the waiting consumer once"), State->Callbacks, 3);
					State->Invalidate();
					TestFalse(TEXT("Backend change invalidates readiness"), State->Asset->AreTrackerModelsLoaded());
					State->UseControl(MakeShared<FInstanceControl>());
					State->Control->bBlock = true;
					State->Asset->LoadTrackers(false,
						[WeakState](bool)
						{
							if (const TSharedPtr<FAsyncLoadTestState> Pinned = WeakState.Pin())
							{
								++Pinned->CancelledCallbacks;
							}
						});
					break;
				case 2:
					if (!State->Control->bStarted.load())
					{
						return false;
					}
					State->OldControl = State->Control;
					State->Asset->CancelLoadTrackers();
					TestFalse(TEXT("Cancel clears loading state"), State->Asset->IsLoadingTrackers());
					State->UseControl(MakeShared<FInstanceControl>());
					State->Control->bBlock = true;
					Load();
					State->OldControl->Gate->Trigger();
					break;
				case 3:
					if (!State->OldControl->bFinished.load() || !State->Control->bStarted.load())
					{
						return false;
					}
					// Give the old worker's completion a game-thread turn before releasing the new request.
					break;
				case 4:
					TestEqual(TEXT("Cancelled request does not notify"), State->CancelledCallbacks, 0);
					TestTrue(TEXT("Stale completion cannot finish the new load"), State->Asset->IsLoadingTrackers());
					TestEqual(TEXT("New callback still waits"), State->Callbacks, 3);
					State->Control->Gate->Trigger();
					break;
				case 5:
					if (State->Callbacks < 4)
					{
						return false;
					}
					TestTrue(TEXT("New load succeeds after cancellation"), State->bSuccess && State->bReadyInCallback);
					State->Invalidate();
					State->UseControl(MakeShared<FInstanceControl>());
					State->Control->bFail = true;
					Load();
					break;
				case 6:
					if (State->Callbacks < 5)
					{
						return false;
					}
					TestFalse(TEXT("Instance failure reports failure"), State->bSuccess);
					TestFalse(TEXT("Failed reload is not ready during its callback"), State->bReadyInCallback);
					TestFalse(TEXT("Failed reload has no published first model"), State->Asset->FaceDetectorModel.IsValid());
					TestFalse(TEXT("Failed reload has no published last model"), State->Asset->TeethConfidenceTrackerModel.IsValid());
					TestTrue(TEXT("Instance failure resets the handle before notifying callers"), State->bHandleResetInCallback);
					TestTrue(TEXT("Instance failure releases the asset pin even with another handle reference"),
						State->LastHandle.IsValid() && !State->LastHandle->IsActive());
					State->UseControl(MakeShared<FInstanceControl>());
					Load();
					break;
				case 7:
					if (State->Callbacks < 6)
					{
						return false;
					}
					TestTrue(TEXT("A later successful load restores readiness"), State->bSuccess && State->bReadyInCallback);
					State->Invalidate();
					State->Runtime->ModelFactory = []() -> TSharedPtr<UE::NNE::IModelCPU>
					{
						return {};
					};
					Load();
					break;
				case 8:
				{
					if (State->Callbacks < 7)
					{
						return false;
					}
					TestFalse(TEXT("Preparation failure reports failure"), State->bSuccess);
					TestFalse(TEXT("Failed preparation cannot retain readiness"), State->bReadyInCallback);
					TestTrue(TEXT("Preparation failure resets the handle before notifying callers"), State->bHandleResetInCallback);
					TestTrue(TEXT("Preparation failure releases the asset pin even with another handle reference"),
						State->LastHandle.IsValid() && !State->LastHandle->IsActive());
					TestEqual(TEXT("Cancelled request never calls back"), State->CancelledCallbacks, 0);
					IConsoleVariable* Delay = IConsoleManager::Get().FindConsoleVariable(TEXT("s.StreamableDelegateDelayFrames"));
					if (!Delay)
					{
						AddError(TEXT("Streamable delegate delay must be available"));
						return true;
					}
					const int32 PreviousDelay = Delay->GetInt();
					ON_SCOPE_EXIT { Delay->Set(PreviousDelay, ECVF_SetByCode); };
					Delay->Set(0, ECVF_SetByCode);
					State->Runtime->ModelFactory = [WeakState]() -> TSharedPtr<UE::NNE::IModelCPU>
					{
						if (const TSharedPtr<FAsyncLoadTestState> Current = WeakState.Pin())
						{
							// Observe the handle during preparation, before the inline failure releases it.
							Current->LastHandle = Current->Asset->TrackersLoadHandle;
						}
						return {};
					};
					State->Asset->LoadTrackers(false,
						[this, WeakState](bool bSucceeded)
						{
							if (const TSharedPtr<FAsyncLoadTestState> Current = WeakState.Pin())
							{
								++Current->InlineFailures;
								TestFalse(TEXT("Inline preparation reports failure"), bSucceeded);
								TestFalse(TEXT("Inline failure clears the loader handle before notifying"), Current->Asset->TrackersLoadHandle.IsValid());
								TestTrue(TEXT("Inline failure releases the handle published before preparation"),
									Current->LastHandle.IsValid() && !Current->LastHandle->IsActive());

							}
						});
					TestEqual(TEXT("Resident assets with zero delay complete preparation inline"), State->InlineFailures, 1);
					TestFalse(TEXT("Returning from an inline failure does not restore the released handle"), State->Asset->TrackersLoadHandle.IsValid());
					TestFalse(TEXT("Inline failure clears active loading state"), State->Asset->IsLoadingTrackers());
					State->UseControl(MakeShared<FInstanceControl>());
					State->Asset->LoadTrackers(false,
						[WeakState](bool bRetrySucceeded)
						{
							if (const TSharedPtr<FAsyncLoadTestState> Retry = WeakState.Pin())
							{
								++Retry->RetryCallbacks;
								Retry->bSuccess = bRetrySucceeded;
							}
						});
					State->RetryHandle = State->Asset->TrackersLoadHandle;
					TestTrue(TEXT("Retry has an active handle"), State->RetryHandle.IsValid() && State->RetryHandle->IsActive());
					break;
				}
				case 9:
				{
					if (State->RetryCallbacks < 1)
					{
						return false;
					}
					TestEqual(TEXT("Retry after inline failure completes once"), State->RetryCallbacks, 1);
					TestTrue(TEXT("Retry after inline failure publishes ready models"), State->bSuccess && State->Asset->AreTrackerModelsLoaded());
					TestTrue(TEXT("Retry after inline failure retains its own handle"), State->Asset->TrackersLoadHandle == State->RetryHandle);
					const TSharedRef<SNotificationList> Notifications = SNew(SNotificationList);
					for (bool bFail : { false, true })
					{
						State->Invalidate();
						FNotificationInfo Info(FText::FromString(TEXT("Loading trackers...")));
						Info.bFireAndForget = false;
						const TSharedRef<SNotificationItem> Notification = Notifications->AddNotification(Info);
						Notification->SetCompletionState(SNotificationItem::CS_Pending);
						State->UseControl(MakeShared<FInstanceControl>());
						State->Control->bFail = bFail;
						State->Runtime->ModelFactory = [this, Notification, Control = State->Control]()
						{
							TestTrue(TEXT("Notification remains pending during synchronous takeover"),
								Notification->GetCompletionState() == SNotificationItem::CS_Pending);
							return MakeShared<FTestTrackerModel>(Control);
						};
						// Keep the async request pending until the synchronous consumer takes over.
						IConsoleVariable* Delay = IConsoleManager::Get().FindConsoleVariable(TEXT("s.StreamableDelegateDelayFrames"));
						if (!Delay)
						{
							AddError(TEXT("Streamable delegate delay must be available"));
							return true;
						}
						const int32 PreviousDelay = Delay->GetInt();
						ON_SCOPE_EXIT { Delay->Set(PreviousDelay, ECVF_SetByCode); };
						Delay->Set(1, ECVF_SetByCode);
						int32 TakeoverCallbacks = 0;
						State->Asset->LoadTrackers(false, [this, Notification, bFail, &TakeoverCallbacks](bool bSucceeded)
							{
								++TakeoverCallbacks;
								TestEqual(TEXT("Takeover callback receives the actual result"), bSucceeded, !bFail);
								TestTrue(TEXT("Notification matches the result before callbacks run"),
									Notification->GetCompletionState() == (bFail ? SNotificationItem::CS_Fail : SNotificationItem::CS_None));
							});
						State->Asset->LoadNotification = Notification;
						TestTrue(TEXT("Takeover starts with a pending async load"), State->Asset->IsLoadingTrackers());
						TestEqual(TEXT("Synchronous takeover returns the actual result"), State->Asset->LoadTrackersSynchronous(), !bFail);
						TestEqual(TEXT("Synchronous takeover notifies once"), TakeoverCallbacks, 1);
						TestFalse(TEXT("Completed notification is detached from the loader"), State->Asset->LoadNotification.IsValid());
					}
					return true;
				}
			}
			++State->Phase;
			return false;
		}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechTrackerBackendCacheTest, "MetaHuman.TechLandmarkTracking.BackendCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechTrackerBackendCacheTest::RunTest(const FString&)
{
	IConsoleVariable* Backend = IConsoleManager::Get().FindConsoleVariable(TEXT("mh.TechTools.FaceTracker.Backend"));
	if (!TestNotNull(TEXT("Backend console variable is available"), Backend))
	{
		return false;
	}
	struct FBackendTestState : FAsyncLoadTestState
	{
		TStrongObjectPtr<UMHTechTrackerTestRuntime> SecondRuntime{ NewObject<UMHTechTrackerTestRuntime>() };
		IConsoleVariable* Backend = nullptr;
		FString PreviousBackend;
		TSharedPtr<UE::NNE::IModelInstanceRunSync> PreviousInstance;
		int32 FirstModelsCreated = 0;
		int32 SecondModelsCreated = 0;

		~FBackendTestState()
		{
			Backend->SetWithCurrentPriority(*PreviousBackend);
			UE::NNE::UnregisterRuntime(TWeakInterfacePtr<INNERuntime>(SecondRuntime.Get()));
		}
	};
	const TSharedRef<FBackendTestState> State = MakeShared<FBackendTestState>();
	State->Backend = Backend;
	State->PreviousBackend = Backend->GetString();
	UMHTechTrackerModels* Asset = State->Asset.Get();
	for (TSoftObjectPtr<UNNEModelData>* ModelData : { &Asset->FaceDetectorModelData, &Asset->FullFaceTrackerModelData,
		&Asset->BrowsDenseTrackerModelData, &Asset->EyesDenseTrackerModelData, &Asset->MouthDenseTrackerModelData,
		&Asset->LipzipDenseTrackerModelData, &Asset->NasioLabialsDenseTrackerModelData, &Asset->ChinDenseTrackerModelData,
		&Asset->TeethDenseTrackerModelData, &Asset->TeethConfidenceTrackerModelData })
	{
		*ModelData = State->Data.Get();
	}
	const TWeakPtr<FBackendTestState> WeakState = State;
	State->Runtime->ModelFactory = [WeakState]() -> TSharedPtr<UE::NNE::IModelCPU>
	{
		if (const TSharedPtr<FBackendTestState> Current = WeakState.Pin())
		{
			++Current->FirstModelsCreated;
			return MakeShared<FTestTrackerModel>(Current->Control);
		}
		return {};
	};
	State->SecondRuntime->ModelFactory = [WeakState]() -> TSharedPtr<UE::NNE::IModelCPU>
	{
		if (const TSharedPtr<FBackendTestState> Current = WeakState.Pin())
		{
			++Current->SecondModelsCreated;
			return MakeShared<FTestTrackerModel>(Current->Control);
		}
		return {};
	};
	if (!TestTrue(TEXT("Register first backend"),
		UE::NNE::RegisterRuntime(TWeakInterfacePtr<INNERuntime>(State->Runtime.Get())) == UE::NNE::EResultStatus::Ok)
		|| !TestTrue(TEXT("Register second backend"),
			UE::NNE::RegisterRuntime(TWeakInterfacePtr<INNERuntime>(State->SecondRuntime.Get())) == UE::NNE::EResultStatus::Ok))
	{
		return false;
	}

	Backend->SetWithCurrentPriority(*State->Runtime->GetRuntimeName());
	TestTrue(TEXT("Initial synchronous load follows the console variable"), Asset->LoadTrackersSynchronous());
	TestEqual(TEXT("First backend creates all models"), State->FirstModelsCreated, 10);
	TStrongObjectPtr<UMHTechLandmarkTracker> Tracker(NewObject<UMHTechLandmarkTracker>());
	Tracker->Initialize(Asset);
	TestTrue(TEXT("Shared published models enable tracking without a wrapper load callback"), Tracker->IsReady());
	const TSharedPtr<UE::NNE::IModelInstanceRunSync> LastModel = Asset->TeethConfidenceTrackerModel;
	Asset->TeethConfidenceTrackerModel.Reset();
	TestFalse(TEXT("Losing a published model disables wrapper readiness"), Tracker->IsReady());
	Asset->TeethConfidenceTrackerModel = LastModel;
	TestTrue(TEXT("Restoring the published model restores wrapper readiness"), Tracker->IsReady());
	State->PreviousInstance = Asset->FaceDetectorModel;
	TestTrue(TEXT("Unchanged backend can reuse the synchronous cache"), Asset->LoadTrackersSynchronous());
	TestTrue(TEXT("Synchronous cache retains the same instance"), Asset->FaceDetectorModel == State->PreviousInstance);
	TestEqual(TEXT("Synchronous cache creates no new models"), State->FirstModelsCreated, 10);

	Backend->SetWithCurrentPriority(*State->SecondRuntime->GetRuntimeName());
	TestFalse(TEXT("Console-variable change immediately invalidates readiness"), Asset->AreTrackerModelsLoaded());
	TestFalse(TEXT("Console-variable change also invalidates wrapper readiness"), Tracker->IsReady());
	TestTrue(TEXT("Synchronous reload succeeds on the second backend"), Asset->LoadTrackersSynchronous());
	TestEqual(TEXT("Second backend creates all models"), State->SecondModelsCreated, 10);
	TestTrue(TEXT("Synchronous reload replaces the old instance"), Asset->FaceDetectorModel != State->PreviousInstance);
	State->PreviousInstance = Asset->FaceDetectorModel;

	Backend->SetWithCurrentPriority(*State->Runtime->GetRuntimeName());
	TestFalse(TEXT("Switching back also invalidates readiness"), Asset->AreTrackerModelsLoaded());
	auto Load = [WeakState]()
	{
		if (const TSharedPtr<FBackendTestState> Current = WeakState.Pin())
		{
			Current->Asset->LoadTrackers(false, [WeakState](bool bSucceeded)
				{
					if (const TSharedPtr<FBackendTestState> Pinned = WeakState.Pin())
					{
						++Pinned->Callbacks;
						Pinned->bSuccess = bSucceeded;
						Pinned->bReadyInCallback = Pinned->Asset->AreTrackerModelsLoaded();
					}
				});
		}
	};
	Load();
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Load]()
		{
			if (FPlatformTime::Seconds() - State->StartedAt > 25.0)
			{
				AddError(TEXT("Backend cache test timed out"));
				return true;
			}
			if (State->Callbacks < State->Phase + 1)
			{
				return false;
			}
			TestTrue(TEXT("Async callback reports success and current-backend readiness"), State->bSuccess && State->bReadyInCallback);
			TestEqual(TEXT("Async reload creates new models on the first backend"), State->FirstModelsCreated, 20);
			if (State->Phase == 0)
			{
				TestTrue(TEXT("Async reload replaces the second backend instance"), State->Asset->FaceDetectorModel != State->PreviousInstance);
				State->PreviousInstance = State->Asset->FaceDetectorModel;
				++State->Phase;
				Load();
				return false;
			}
			TestEqual(TEXT("Both async requests complete once"), State->Callbacks, 2);
			TestTrue(TEXT("Unchanged backend reuses the async cache"), State->Asset->FaceDetectorModel == State->PreviousInstance);

			State->Asset->SetNNEBackend(State->Runtime->GetRuntimeName());
			TestTrue(TEXT("Explicit backend loads successfully"), State->Asset->LoadTrackersSynchronous());
			State->PreviousInstance = State->Asset->FaceDetectorModel;
			State->Backend->SetWithCurrentPriority(*State->SecondRuntime->GetRuntimeName());
			TestTrue(TEXT("Explicit backend ignores console-variable changes"), State->Asset->AreTrackerModelsLoaded());
			TestTrue(TEXT("Explicit backend still reuses its cache"), State->Asset->LoadTrackersSynchronous());
			TestTrue(TEXT("Explicit backend retains its instance"), State->Asset->FaceDetectorModel == State->PreviousInstance);

			State->Asset->SetNNEBackend(TEXT(""));
			TestTrue(TEXT("Clearing the override loads the console-variable backend"), State->Asset->LoadTrackersSynchronous());
			State->Backend->SetWithCurrentPriority(TEXT("UnavailableBackendCacheTestRuntime"));
			TestFalse(TEXT("Unavailable backend invalidates readiness"), State->Asset->AreTrackerModelsLoaded());
			TestFalse(TEXT("Reload cannot report cached success for an unavailable backend"), State->Asset->LoadTrackersSynchronous());
			TestFalse(TEXT("Failed reload clears old instances"), State->Asset->FaceDetectorModel.IsValid());
			TestFalse(TEXT("Failed reload remains unready"), State->Asset->AreTrackerModelsLoaded());
			return true;
		}));
	return true;
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FMHTechTrackerInstalledModelsTest, "MetaHuman.TechLandmarkTracking.InstalledModels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FMHTechTrackerInstalledModelsTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	Names.Add(TEXT("CPU"));
	Commands.Add(TEXT("NNERuntimeORTCpu"));
#if PLATFORM_WINDOWS
	Names.Add(TEXT("DirectML"));
	Commands.Add(TEXT("NNERuntimeORTDml"));
#endif
}

bool FMHTechTrackerInstalledModelsTest::RunTest(const FString& Backend)
{
	UMHTechTrackerModels* DefaultTracker = NewObject<UMHTechTrackerModels>();
	if (!DefaultTracker || !DefaultTracker->CanProcess())
	{
		AddError(TEXT("This integration test requires installed MetaHuman tracker assets."));
		return false;
	}

	struct FState
	{
		TStrongObjectPtr<UMHTechTrackerModels> Asset;
		double Start = FPlatformTime::Seconds();
		double PreviousTick = Start;
		double LongestTick = 0;
		int32 TickCount = 0;
		bool bFinished = false;
	};

	const TSharedRef<FState> State = MakeShared<FState>();
	State->Asset.Reset(DuplicateObject<UMHTechTrackerModels>(DefaultTracker, GetTransientPackage()));
	State->Asset->SetNNEBackend(Backend);
	const TWeakPtr<FState> WeakState = State;
	State->Asset->LoadTrackers(false,
		[this, WeakState](bool bSucceeded)
		{
			TestTrue(TEXT("Installed models initialize successfully"), bSucceeded);
			TestTrue(TEXT("Completion is on the game thread"), IsInGameThread());
			if (const TSharedPtr<FState> Pinned = WeakState.Pin())
			{
				Pinned->bFinished = true;
			}
		});
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(
		[this, State]()
		{
			const double Now = FPlatformTime::Seconds();
			State->LongestTick = FMath::Max(State->LongestTick, Now - State->PreviousTick);
			State->PreviousTick = Now;
			++State->TickCount;
			if (!State->bFinished && Now - State->Start < 120.0)
			{
				return false;
			}
			TestTrue(TEXT("Load completes before timeout"), State->bFinished);
			TestTrue(TEXT("First model is published"), State->Asset->FaceDetectorModel.IsValid());
			TestTrue(TEXT("Last model is published"), State->Asset->TeethConfidenceTrackerModel.IsValid());
			AddInfo(FString::Printf(
				TEXT("Initialization: %.2fs, %d editor updates, longest update interval %.3fs"), Now - State->Start, State->TickCount, State->LongestTick));
			State->Asset->CancelLoadTrackers();
			return true;
		}));
	return true;
}
#endif
