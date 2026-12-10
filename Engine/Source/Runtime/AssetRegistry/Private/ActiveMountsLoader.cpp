// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ActiveMountsLoader.h"

#include "Algo/Count.h"
#include "AssetRegistry.h"
#include "AssetRegistryPrivate.h"
#include "Async/Async.h"
#include "Misc/ConfigCacheIni.h"
#include "Containers/DirectoryTree.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProperties.h"
#include "Interfaces/IPluginManager.h"
#include "IPlatformFilePak.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Misc/StringBuilder.h"
#include "Stats/Stats.h"

/**
 * Assume ActiveMounts is enabled during startup, and read the enabled flag as late as possible
 * (OnActiveMountsInitialize) and call Shutdown if disabled.
 */
#ifndef UE_ASSETREGISTRY_ACTIVEMOUNTS_SUPPORT_DEFERRED_ENABLE
#define UE_ASSETREGISTRY_ACTIVEMOUNTS_SUPPORT_DEFERRED_ENABLE 0
#endif

namespace UE::AssetRegistry::Impl
{

template <typename ContainerType>
void ConditionalShrinkUsuallyEmptyContainer(ContainerType& Container)
{
	if (Container.Num() == 0 ||
		(Container.Max() > 8 && Container.Max() > 2 * Container.Num()))
	{
		Container.Shrink();
	}
}

void FActiveMountEvents::AddCompletion(TFunction<void()> InOnComplete)
{
	if (!InOnComplete)
	{
		return;
	}
	CompletionEvents.Add(MoveTemp(InOnComplete));
}

void FActiveMountEvents::AddCompletionWithCancelParam(TFunction<void(bool bCanceled)> InOnComplete, bool bCanceled)
{
	if (!InOnComplete)
	{
		return;
	}
	CompletionEvents.Add([InnerComplete = MoveTemp(InOnComplete), bCanceled]()
		{
			InnerComplete(bCanceled);
		});
}

void FActiveMountEvents::AddCompletionWithSuccessParam(TFunction<void(bool bSucceeded)> InOnComplete, bool bSucceeded)
{
	// Identical implementation to AddCompletionWithCancelParam, but duplicated for readability.
	if (!InOnComplete)
	{
		return;
	}
	CompletionEvents.Add([InnerComplete = MoveTemp(InOnComplete), bSucceeded]()
		{
			InnerComplete(bSucceeded);
		});
}

void FActiveMountEvents::Broadcast()
{
	for (TFunction<void()>& OnComplete : CompletionEvents)
	{
		check(OnComplete);
		OnComplete();
	}
	CompletionEvents.Empty();
}

bool FActiveMountsLoaderWrapper::IsEnabled()
{
	return Inner.load(std::memory_order_relaxed) != nullptr;
}

bool FActiveMountsLoaderWrapper::IsEnabledInExecutable()
{
	return FPlatformProperties::RequiresCookedData() && IsRunningGame() && !IsRunningDedicatedServer();
}

bool FActiveMountsLoaderWrapper::IsEnabledByConfig()
{
	static bool bEnabled = []()
		{
			bool bLocalEnabled = false;
			if (IsEnabledInExecutable())
			{
				if (!FParse::Bool(FCommandLine::Get(), TEXT("-ActiveMountsLoading="), bLocalEnabled))
				{
					// We need the value from Config to calculate the proper value, so assert that GConfig is
					// available by the time we first call IsEnabledByConfig.
					check(GConfig);
					GConfig->GetBool(TEXT("AssetRegistry"), TEXT("bActiveMountsLoadingEnabled_Client"),
						bLocalEnabled, GEngineIni);
				}
			}
			return bLocalEnabled;
		}();
	return bEnabled;
}

bool FActiveMountsLoaderWrapper::IsEnabledDuringStartup()
{
#if UE_ASSETREGISTRY_ACTIVEMOUNTS_SUPPORT_DEFERRED_ENABLE
	return IsEnabledInExecutable();
#else
	return IsEnabledByConfig();
#endif
}

void FActiveMountsLoaderWrapper::InitializeConfig()
{
	check(GConfig); // Required below and possibly by IsEnabledDuringStartup
	if (!IsEnabledDuringStartup())
	{
		LogEnabledDecision(false);
		return;
	}

	bool bAutoUnload = false;
	if (!FParse::Bool(FCommandLine::Get(), TEXT("-ActiveMountsLoadingAuto="), bAutoUnload))
	{
		GConfig->GetBool(TEXT("AssetRegistry"), TEXT("bActiveMountsLoadingAuto_Client"),
			bAutoUnload, GEngineIni);
	}

	Lock();
	ON_SCOPE_EXIT
	{
		Unlock();
	};
	// Races during initialization are unexpected but are also not a problem.
	if (!Inner.load(std::memory_order_relaxed))
	{
		FActiveMountsLoader* LocalInner = new FActiveMountsLoader();
		LocalInner->bAutoUnload = bAutoUnload;
		Inner.store(LocalInner, std::memory_order_relaxed);

		// Confirm to the Game that we are enabled, but only if we are not supporting deferred enabled.
		// If enable is deferred, we will log the enabled (or disabled) status when we choose between
		// keeping the activation or shutting down.
#if !UE_ASSETREGISTRY_ACTIVEMOUNTS_SUPPORT_DEFERRED_ENABLE
		LogEnabledDecision(true);
#endif
	}
}

void FActiveMountsLoaderWrapper::LogEnabledDecision(bool bEnabled)
{
	if (bEnabled)
	{
		UE_LOGFMT(LogAssetRegistry, Log, "ActiveMountsLoading is enabled.");
	}
	else
	{
		UE_LOGFMT(LogAssetRegistry, Log, "ActiveMountsLoading is disabled.");
	}
}

void FActiveMountsLoaderWrapper::Shutdown(UAssetRegistryImpl& UARI)
{
	UE::AssetRegistry::Impl::FActiveMountEvents BeforeEventContext;
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		LocalInner->StartShutdown(UARI, BeforeEventContext);
	}
	else
	{
		return;
	}

	BeforeEventContext.Broadcast();
	WaitJoin(UARI, TFunction<bool()>(), true /* bWaitDuringShutdown */);

	UE::AssetRegistry::Impl::FActiveMountEvents AfterEventContext;
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};

		LocalInner->FinishShutdown(UARI, AfterEventContext);
		delete LocalInner;
		Inner.store(nullptr, std::memory_order_relaxed);
	}
	AfterEventContext.Broadcast();
}

FActiveMountsLoader* FActiveMountsLoaderWrapper::LockIfEnabled()
{
	if (!Inner.load(std::memory_order_relaxed))
	{
		return nullptr;
	}
	ActiveMountsLock.Lock();
	FActiveMountsLoader* LocalInner = Inner.load(std::memory_order_relaxed);
	if (!LocalInner)
	{
		ActiveMountsLock.Unlock();
		return nullptr;
	}
	// Caller is responsible for calling Unlock.
	return LocalInner;
}

void FActiveMountsLoaderWrapper::Lock()
{
	ActiveMountsLock.Lock();
}

void FActiveMountsLoaderWrapper::Unlock()
{
	ActiveMountsLock.Unlock();
}

void FActiveMountsLoaderWrapper::LoadAsync(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	TConstArrayView<TRefCountPtr<UE::PackageName::IMountPoint>> InMountPoints,
	TFunction<void(bool bCanceled)>&& OnComplete)
{
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			LocalInner->LoadAsync(UARI, EventContext, InMountPoints, MoveTemp(OnComplete));
			return;
		}
	}
	EventContext.AddCompletionWithCancelParam(MoveTemp(OnComplete), true /* bCanceled */);
}

void FActiveMountsLoaderWrapper::ReloadAllAsync(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	TFunction<void(bool bCanceled)>&& OnComplete)
{
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			LocalInner->ReloadAllAsync(UARI, EventContext, MoveTemp(OnComplete));
			return;
		}
	}
	EventContext.AddCompletionWithCancelParam(MoveTemp(OnComplete), true /* bCanceled */);
}

void FActiveMountsLoaderWrapper::UnloadAsync(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	TConstArrayView<TRefCountPtr<UE::PackageName::IMountPoint>> InMountPoints,
	TFunction<void(bool bCanceled)>&& OnComplete)
{
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			LocalInner->UnloadAsync(UARI, EventContext, InMountPoints, MoveTemp(OnComplete));
			return;
		}
	}
	EventContext.AddCompletionWithCancelParam(MoveTemp(OnComplete), true /* bCanceled */);
}

void FActiveMountsLoaderWrapper::UnloadAllUnmountedAsync(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	TFunction<void(bool bCanceled)>&& OnComplete)
{
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			LocalInner->UnloadAllUnmountedAsync(UARI, EventContext, MoveTemp(OnComplete));
			return;
		}
	}
	EventContext.AddCompletionWithCancelParam(MoveTemp(OnComplete), true /* bCanceled */);
}

bool FActiveMountsLoaderWrapper::IsLoaded(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	const TRefCountPtr<UE::PackageName::IMountPoint>& MountPoint)
{
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			return LocalInner->IsLoaded(UARI, EventContext, MountPoint);
		}
	}
	return false;
}

bool FActiveMountsLoaderWrapper::IsInProgress(UAssetRegistryImpl& UARI)
{
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			return LocalInner->IsInProgress(UARI);
		}
	}
	return false;
}

void FActiveMountsLoaderWrapper::ReportWhenIdle(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	TFunction<void()> OnIdle)
{
	if (!OnIdle)
	{
		return;
	}
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			return LocalInner->ReportWhenIdle(UARI, EventContext, MoveTemp(OnIdle));
		}
	}
	EventContext.AddCompletion(MoveTemp(OnIdle));
}

void FActiveMountsLoaderWrapper::OnActiveMountsInitialize(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext)
{
#if UE_ASSETREGISTRY_ACTIVEMOUNTS_SUPPORT_DEFERRED_ENABLE
	bool bShouldShutdown = false;
	// We read IsEnabledByConfig outside of the locks for better performance. We only use it
	// on the first call to OnActiveMountsInitialize, on later calls we ignore it, we can't disable at that point.
	// It's cheap to call on later calls, it has an internal cache.
	bool bEnabled = IsEnabledByConfig();
#endif

	{
		// LocalInner->OnActiveMountsInitialize must be called within the AssetRegistry's interfaceLock, and we have
		// to enter the AR Lock before entering the ActiveMountLock. So enter it here unconditionally before
		// attempting to lock.
		UE::AssetRegistry::FInterfaceWriteScopeLock InterfaceScopeLock(UARI.InterfaceLock);

		if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
		{
			ON_SCOPE_EXIT
			{
				Unlock();
			};
			if (!LocalInner->bShutdown)
			{
#if UE_ASSETREGISTRY_ACTIVEMOUNTS_SUPPORT_DEFERRED_ENABLE
				if (!LocalInner->bLoaderIsActive)
				{
					// First call to initialize, test for whether we should be enabled and shutdown if not.
					bShouldShutdown = !bEnabled;
					LogEnabledDecision(bEnabled);
				}
				if (!bShouldShutdown)
#endif
				{
					LocalInner->OnActiveMountsInitialize(UARI, EventContext, InterfaceScopeLock);
				}
			}
		}
	}

#if UE_ASSETREGISTRY_ACTIVEMOUNTS_SUPPORT_DEFERRED_ENABLE
	// Note that Shutdown must be called outside of the AssetRegistry and ActiveMount's locks.
	if (bShouldShutdown)
	{
		Shutdown(UARI);
	}
#endif
}

void FActiveMountsLoaderWrapper::TryRegisterAssetProviderAndAppendStateOutsideARLock(UAssetRegistryImpl& UARI,
	FStringView InStateFilePath, TFunction<void(bool bSucceeded)> OnComplete,
	UE::Tasks::FTask* OutWaitTask)
{
	if (OutWaitTask)
	{
		*OutWaitTask = UE::Tasks::FTask();
	}
	FString StateFilePath = UE::AssetRegistry::CreateStandardFilename(InStateFilePath);
	bool bNeedsFallback = true;
	FActiveMountEvents EventContext;
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		bNeedsFallback = false;
		if (!LocalInner->bShutdown)
		{
			LocalInner->TryRegisterAssetProviderAndAppendStateOutsideARLock(UARI, EventContext,
				StateFilePath, MoveTemp(OnComplete));
		}
		else
		{
			EventContext.AddCompletionWithSuccessParam(MoveTemp(OnComplete), false /* bSucceeded */);
		}
		// Call OnComplete outside of the lock
	}
	EventContext.Broadcast();
	if (!bNeedsFallback)
	{
		return;
	}

	UE::Tasks::FTask Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[StateFilePath = MoveTemp(StateFilePath), OnComplete = MoveTemp(OnComplete)]
		{
			LLM_SCOPE(ELLMTag::AssetRegistry);

			TUniquePtr<FArchive> FileArchive = OpenReadStateFileArchive(StateFilePath);
			bool bSuccess = false;
			if (FileArchive)
			{
				FAssetRegistryState StateToAppend;
				if (StateToAppend.Load(*FileArchive, UE::AssetRegistry::Premade::GetLoadOptions()))
				{
					IAssetRegistry* GlobalAR = IAssetRegistry::Get();
					if (GlobalAR)
					{
						GlobalAR->AppendState(StateToAppend);
						bSuccess = true;
					}
				}
			}
			if (OnComplete)
			{
				OnComplete(bSuccess);
			}
		});
	if (OutWaitTask)
	{
		*OutWaitTask = Task;
	}
}

bool FActiveMountsLoaderWrapper::TryLoadStateAndRegisterAssetProvider(UAssetRegistryImpl& UARI,
	FActiveMountEvents& EventContext, FInterfaceWriteScopeLock& ProofOfWriteLock, FPakPlatformFile* PakPlatformFile,
	FStringView InStateFilePath, FAssetRegistryState& OutLoadedState)
{
	FString StateFilePath = UE::AssetRegistry::CreateStandardFilename(InStateFilePath);
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			return LocalInner->TryLoadStateAndRegisterAssetProvider(UARI, EventContext, ProofOfWriteLock,
				PakPlatformFile, StateFilePath, OutLoadedState);
		}
	}

	// Optimization: if we're using pak files then only search paks (avoid unnecessary fallback to loose)
	bool bFileExists = PakPlatformFile != nullptr
		? PakPlatformFile->FindFileInPakFiles(*StateFilePath)
		: IFileManager::Get().FileExists(*StateFilePath);
	if (!bFileExists)
	{
		return false;
	}
	TUniquePtr<FArchive> FileArchive = OpenReadStateFileArchive(StateFilePath);
	if (!FileArchive)
	{
		return false;
	}
	return OutLoadedState.Load(*FileArchive, UE::AssetRegistry::Premade::GetLoadOptions());
}

void FActiveMountsLoaderWrapper::UnregisterAssetProviderAsync(UAssetRegistryImpl& UARI, FStringView InStateFilePath,
	bool bUnloadFirst, TFunction<void()> OnComplete)
{
	using namespace UE::Tasks;

	FString StateFilePath = UE::AssetRegistry::CreateStandardFilename(InStateFilePath);
	FActiveMountEvents EventContext;
	TSharedPtr<FUnregisterData> UnregisterData;
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			TFunction<void(bool bSucceeded)> CompleteWrapper;
			if (OnComplete)
			{
				CompleteWrapper = [OnComplete = MoveTemp(OnComplete)](bool bSucceeded)
					{
						check(OnComplete);
						OnComplete();
					};
				OnComplete.Reset();
			}

			UnregisterData = LocalInner->TryStartUnregisterAssetProvider(UARI, EventContext,
				StateFilePath, bUnloadFirst, MoveTemp(CompleteWrapper));
		}
	}
	// Note that if this TryStartUnregisterAssetProvider succeeded, this broadcast will call the continuation function
	// (which has to execute outside of the lock) and possibly will call FinishUnregisterAssetProvider, and OnComplete,
	// and possibly even call other continuation functions after that.
	// And if TryStartUnregisterAssetProvider was called and failed, this Broadcast will call OnComplete.
	EventContext.Broadcast();
	if (!UnregisterData)
	{
		// We do not provide the ability to Unload data through ActiveMounts if ActiveMounts is not enabled.
		// Doing so would require loading the AssetRegistry.bin file to find out what mountpoints it provides, since we
		// didn't make a record of them during register. So take no action and leave the AssetDatas it provided during
		// the Registration function still loaded in the AssetRegistry.
		if (OnComplete)
		{
			OnComplete();
		}
	}
}

void FActiveMountsLoaderWrapper::InitialProviderReport(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	FAssetProviderInitData& StateInitData)
{
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			LocalInner->InitialProviderReport(UARI, EventContext, StateInitData);
		}
	}
}

void FActiveMountsLoaderWrapper::InitialProviderOnReadyForRegister(UAssetRegistryImpl& UARI,
	FActiveMountEvents& EventContext, EInitialProviderRegisterReason Reason)
{
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			LocalInner->InitialProviderOnReadyForRegister(UARI, EventContext, Reason);
		}
	}
}

void FActiveMountsLoaderWrapper::InitialProviderConditionalRegister(UAssetRegistryImpl& UARI,
	FActiveMountEvents& EventContext, FAssetRegistryState& InitialProviderState)
{
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			LocalInner->InitialProviderConditionalRegister(UARI, EventContext, InitialProviderState);
		}
	}
}

void FActiveMountsLoaderWrapper::OnMountPointsMounted(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	TConstArrayView<TRefCountPtr<UE::PackageName::IMountPoint>> InMountPoints)
{
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			LocalInner->OnMountPointsMounted(UARI, EventContext, InMountPoints);
		}
	}
}

void FActiveMountsLoaderWrapper::OnMountPointsDismounted(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	TConstArrayView<TRefCountPtr<UE::PackageName::IMountPoint>> InMountPoints)
{
	if (InMountPoints.IsEmpty())
	{
		// Do not trigger OnActiveMountsInitialize if MountPoints are empty.
		return;
	}

	bool bCalledInitialize = false;
	for (;;)
	{
		bool bShouldInitialize = false;
		{
			// LocalInner->OnMountPointsDismounted must be called within the AssetRegistry's interfaceLock, and we have
			// to enter the AR Lock before entering the ActiveMountLock. So enter it here unconditionally before
			// attempting to lock.
			UE::AssetRegistry::FInterfaceWriteScopeLock InterfaceScopeLock(UARI.InterfaceLock);

			if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
			{
				ON_SCOPE_EXIT
				{
					Unlock();
				};
				if (!LocalInner->bShutdown)
				{
					if (!bCalledInitialize && LocalInner->bAutoUnload && !LocalInner->bAutoUnloadInitialUnloadTriggered)
					{
						bShouldInitialize = true;
					}
					else
					{
						LocalInner->OnMountPointsDismounted(UARI, EventContext, InterfaceScopeLock, InMountPoints);
					}
				}
			}
		}

		if (bShouldInitialize)
		{
			// Automatically call OnActiveMountsInitialize; it will early exit if already Initialized.
			// Note OnActiveMountsInitialize must be called outside of the AssetRegistry's and ActiveMount's locks.
			OnActiveMountsInitialize(UARI, EventContext);
			bCalledInitialize = true;
			continue;
		}
		break;
	}
}

void FActiveMountsLoaderWrapper::WaitJoin(UAssetRegistryImpl& UARI, TFunction<bool()> IsDoneWaiting, bool bWaitDuringShutdown)
{
	TArray<UE::Tasks::FTask, TInlineAllocator<8>> WaitTasks;
	for (;;)
	{
		bool bSomeUnregisterIsPendingStart = false;
		{
			UE::TScopeLock ActiveMountsLockScopeLock(UARI.ActiveMountsLoader.ActiveMountsLock);
			FActiveMountsLoader* LocalInner = UARI.ActiveMountsLoader.Inner.load(std::memory_order_relaxed);
			if (!LocalInner)
			{
				return;
			}
			if (!bWaitDuringShutdown && LocalInner->bShutdown)
			{
				return;
			}
			WaitTasks.Reset();
			if (LocalInner->UnloadTask.IsValid())
			{
				WaitTasks.Add(LocalInner->UnloadTask);
			}
			for (FAssetProviderSetKey& SetKey : LocalInner->AssetProviders)
			{
				UE::Tasks::FTask& LoadTask = SetKey.GetAssetProvider().GetLoadTask();
				if (LoadTask.IsValid())
				{
					WaitTasks.Add(LoadTask);
				}
			}
			for (const TPair<uint64, UE::Tasks::FTask>& TaskPair : LocalInner->ActiveFireAndForgetTasks)
			{
				WaitTasks.Add(TaskPair.Value);
			}

			// There are moments around calls to TryStartUnregisterAssetProvider in which we have an in-progress
			// Registration without any tasks queued for it; that in-progress Registration might block our caller's
			// registration task from completing. That moment is short; the caller who set the task to in progress
			// will shortly reenter the lock and complete the task or queue a task. But to avoid incorrectly returning
			// during that moment, we need to block WaitJoin from returning.
			for (TSharedPtr<FUnregisterData>& UnregisterData : LocalInner->PendingUnregisters)
			{
				if (!UnregisterData->bStartUnregisterComplete)
				{
					bSomeUnregisterIsPendingStart = true;
					break;
				}
			}

			// TODO: WaitJoin can return before completion callbacks have been broadcast; the completion might be
			// sitting on a callstack of a frozen thread. This is not a bug for WaitJoin, but it can cause a bug -
			// spurious error reports from callers who called WaitJoin and expected their callback to be reached.
			// These bugs occur only during the Synchronous versions of the Register and Unregister functions, and only
			// in the multiple-registrations-at-once case, and fixing them requires the complexity of having Event
			// broadcasts notify the ActiveMountLoader when they have finished, so we have not fixed them yet. One
			// such case we would need to fix is the clearing of the LoadTask in RunAssetProviderLoadTask, with the
			// processing of a pending registration still pending in the events in ExitEvents that were set by
			// MarkLoadCompleteForAnyUnregisterAssetProvider.
		}
		if (!WaitTasks.IsEmpty())
		{
			for (UE::Tasks::FTask& Task : WaitTasks)
			{
				if (IsDoneWaiting.IsSet() && IsDoneWaiting())
				{
					return;
				}
				Task.Wait();
			}
		}
		else if (bSomeUnregisterIsPendingStart)
		{
			if (IsDoneWaiting.IsSet() && IsDoneWaiting())
			{
				return;
			}
			// This cannot cause a deadlock based on an AsyncTask not being able to start, because bSomeUnregisterIsPendingStart
			// can only be set in the case that another thread is already active and in the middle of a call.
			FPlatformProcess::YieldThread();
		}
		else
		{
			return;
		}
	}
}

#if WITH_DEV_AUTOMATION_TESTS
bool FActiveMountsLoaderWrapper::IsInitialized()
{
	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		return LocalInner->bLoaderIsActive;
	}
	return false;
}

void FActiveMountsLoaderWrapper::AddMockAssetProvider(FStringView InStateFilePath,
	TConstArrayView<FString> MountPointLongPackageNames)
{
	FString StateFilePath = UE::AssetRegistry::CreateStandardFilename(InStateFilePath);

	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			LocalInner->AddMockAssetProvider(StateFilePath, MountPointLongPackageNames);
		}
	}
}

void FActiveMountsLoaderWrapper::RemoveMockAssetProvider(UAssetRegistryImpl& UARI, FStringView InStateFilePath)
{
	FString StateFilePath = UE::AssetRegistry::CreateStandardFilename(InStateFilePath);

	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (LocalInner->bShutdown)
		{
			return;
		}
		if (!LocalInner->MockAssetProviders.Contains(StateFilePath))
		{
			return;
		}
	}
	else
	{
		return;
	}

	UARI.ActiveMountsUnregisterFilePathSynchronous(StateFilePath, true /* bUnloadFirst */);

	if (FActiveMountsLoader* LocalInner = LockIfEnabled(); LocalInner)
	{
		ON_SCOPE_EXIT
		{
			Unlock();
		};
		if (!LocalInner->bShutdown)
		{
			LocalInner->RemoveMockAssetProvider(StateFilePath);
		}
	}
}
#endif // WITH_DEV_AUTOMATION_TESTS

FAssetProvider::FAssetProvider(FStringView InFilePath)
	: FilePath(InFilePath)
{
}

FStringView FAssetProvider::GetFilePath() const
{
	return FilePath;
}

bool FAssetProvider::IsInitialProvider() const
{
	return bInitialProvider;
}

void FAssetProvider::SetIsInitialProvider(bool bValue)
{
	bInitialProvider = bValue;
}

const FixedTagPrivate::FWeakStorePtr& FAssetProvider::GetStore() const
{
	return Store;
}

void FAssetProvider::SetStore(FixedTagPrivate::FWeakStorePtr InStore)
{
	Store = MoveTemp(InStore);
}

uint32& FAssetProvider::GetLoadRefCountPtr()
{
	return LoadRefCount;
}

UE::Tasks::FTask& FAssetProvider::GetLoadTask()
{
	return LoadTask;
}

bool FAssetProvider::IsShutdown() const
{
	return bShutdown;
}

void FAssetProvider::SetIsShutdown(bool bValue)
{
	bShutdown = bValue;
}

bool FAssetProvider::IsRequestedShutdown() const
{
	return bRequestedShutdown;
}

void FAssetProvider::SetIsRequestedShutdown(bool bValue)
{
	bRequestedShutdown = bValue;
}

bool FAssetProvider::HasMissingMountPoints() const
{
	return bHasMissingMountPoints;
}

void FAssetProvider::SetHasMissingMountPoints(bool bValue)
{
	bHasMissingMountPoints = bValue;
}

bool FAssetProvider::IsErrorNoUnload() const
{
	return bErrorNoUnload;
}

void FAssetProvider::SetIsErrorNoUnload(bool bValue)
{
	bErrorNoUnload = bValue;
}

#if WITH_DEV_AUTOMATION_TESTS
bool FAssetProvider::IsMockProvider() const
{
	return bIsMockProvider;
}

void FAssetProvider::SetIsMockProvider(bool bValue)
{
	bIsMockProvider = bValue;
}
#endif // WITH_DEV_AUTOMATION_TESTS

ERegistrationState FAssetProvider::GetRegistrationState() const
{
	return RegistrationState;
}

void FAssetProvider::SetRegistrationState(ERegistrationState Value)
{
	RegistrationState = Value;
}

FAssetProviderSetKey::FAssetProviderSetKey(TUniquePtr<FAssetProvider>&& InAssetProvider)
	: AssetProvider(MoveTemp(InAssetProvider))
{
}

bool FAssetProviderSetKey::operator==(const FAssetProviderSetKey& Other) const
{
	return AssetProvider.Get() == Other.AssetProvider.Get();
}

bool FAssetProviderSetKey::operator==(FStringView OtherProviderFilePath) const
{
	return AssetProvider->GetFilePath().Equals(OtherProviderFilePath, ESearchCase::IgnoreCase);
}

FAssetProvider& FAssetProviderSetKey::GetAssetProvider() const
{
	return *AssetProvider;
}

uint32 GetTypeHash(const FAssetProviderSetKey& Key)
{
	return GetTypeHash(Key.GetAssetProvider().GetFilePath());
}

FMountPointData::FMountPointData(TRefCountPtr<UE::PackageName::IMountPoint> InMountPoint, EMountState InInitialState)
	: MountPoint(MoveTemp(InMountPoint))
{
	SetCurrentState(InInitialState);
	SetTargetState(InInitialState);
}

bool FMountPointData::operator==(const FMountPointData& Other) const
{
	return MountPoint.GetReference() == Other.MountPoint.GetReference();
}

bool FMountPointData::operator==(UE::PackageName::IMountPoint* InMountPoint) const
{
	return MountPoint.GetReference() == InMountPoint;
}

uint32 GetTypeHash(const FMountPointData& Key)
{
	return ::GetTypeHash(Key.GetMountPoint().GetReference());
}

const TRefCountPtr<UE::PackageName::IMountPoint>& FMountPointData::GetMountPoint() const
{
	return MountPoint;
}

FAssetProvider* FMountPointData::GetAssetProvider() const
{
	return AssetProvider;
}

void FMountPointData::SetAssetProvider(FAssetProvider* InAssetProvider)
{
	AssetProvider = InAssetProvider;
}

EMountState FMountPointData::GetCurrentState() const
{
	return static_cast<EMountState>(CurrentStateBits);
}

void FMountPointData::SetCurrentState(EMountState InState)
{
	CurrentStateBits = static_cast<uint32>(InState);
}

EMountState FMountPointData::GetTargetState() const
{
	return static_cast<EMountState>(TargetStateBits);
}

void FMountPointData::SetTargetState(EMountState InState)
{
	TargetStateBits = static_cast<uint32>(InState);
}

bool FMountPointData::IsErrorNoUnload() const
{
	return ErrorNoUnloadBit != 0;
}

void FMountPointData::SetIsErrorNoUnload(bool bValue)
{
	ErrorNoUnloadBit = bValue ? 1 : 0;
}

bool FMountPointData::IsMultiSegmentName() const
{
	return MultiSegmentNameBit != 0;
}

void FMountPointData::SetIsMultiSegmentName(bool bValue)
{
	MultiSegmentNameBit = bValue ? 1 : 0;
}

bool FMountPointData::IsParentOrChild() const
{
	return IsParentOrChildBit != 0;
}

void FMountPointData::SetIsParentOrChild(bool bValue)
{
	IsParentOrChildBit = bValue ? 1 : 0;
}

bool FMountPointData::HasMultipleProviders() const
{
	return HasMultipleProvidersBit != 0;
}

void FMountPointData::SetHasMultipleProviders(bool bValue)
{
	HasMultipleProvidersBit = bValue ? 1 : 0;
}

void FActiveMountsLoader::StartShutdown(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext)
{
	// If bShutdown is already true, then another thread has already started shutdown. We can both race to see who
	// gets to reenter the lock after waiting on async and call FinishShutdown. We still need to wait on this thread
	// for the tasks to complete before this (or any) thread is allowed to call FinishShutdown.
	// Set bShutdown=true to signal that no new tasks should be launched and
	// all taskthreads should shutdown as soon as possible.
	bShutdown = true;

	for (FPendingRegistrationOp& Op : PendingRegistrationOps)
	{
		EventContext.AddCompletionWithSuccessParam(MoveTemp(Op.OnComplete), false /* bSucceeded */);
	}
	PendingRegistrationOps.Empty();

	for (TSharedPtr<FUnregisterData>& UnregisterData : PendingUnregisters)
	{
		EventContext.AddCompletionWithSuccessParam(MoveTemp(UnregisterData->OnComplete), false /* bSucceeded */);
		UnregisterData->OnComplete.Reset();
	}
}

void FActiveMountsLoader::FinishShutdown(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext)
{
	using namespace UE::PackageName;
	using FSubscriberArray = TArray<TRefCountPtr<FMountLoadEventSubscriber>>;

	// Caller should have blocked and waited on UnloadTask via StartShutdown and WaitJoin.
	check(!UnloadTask.IsValid());
	for (TPair<TRefCountPtr<IMountPoint>, FSubscriberArray>& LoadPair : LoadSubscribers)
	{
		for (TRefCountPtr<FMountLoadEventSubscriber>& Subscriber : LoadPair.Value)
		{
			EventContext.AddCompletionWithCancelParam(MoveTemp(Subscriber->OnComplete), true /* bCanceled */);
			Subscriber.SafeRelease();
		}
	}
	LoadSubscribers.Empty();
	for (TPair<TRefCountPtr<IMountPoint>, FSubscriberArray>& UnloadPair : UnloadSubscribers)
	{
		for (TRefCountPtr<FMountLoadEventSubscriber>& Subscriber : UnloadPair.Value)
		{
			EventContext.AddCompletionWithCancelParam(MoveTemp(Subscriber->OnComplete), true /* bCanceled */);
			Subscriber.SafeRelease();
		}
	}
	UnloadSubscribers.Empty();
	for (TFunction<void()>& OnIdle : OnIdleSubscribers)
	{
		EventContext.AddCompletion(MoveTemp(OnIdle));
	}
	OnIdleSubscribers.Empty();

	// Caller should have blocked and waited on ActiveFireAndForgetTasks via StartShutdown and WaitJoin.
	check(ActiveFireAndForgetTasks.IsEmpty());

	for (TSharedPtr<FUnregisterData>& UnregisterData : PendingUnregisters)
	{
		UnregisterData->AssetProvider = nullptr;
	}
	PendingUnregisters.Empty();

	// MountPoints have a raw pointer to AssetProviders, AssetProviders do not have a pointer to MountPoints.
	// MountPoints do not currently access their AssetProvider during their destructor, but in case that changes,
	// clear them first.
	MountPoints.Empty();
#if DO_CHECK
	for (FAssetProviderSetKey& SetKey : AssetProviders)
	{
		FAssetProvider& AssetProvider = SetKey.GetAssetProvider();
		// Caller should have blocked and waited on LoadTask via StartShutdown and WaitJoin.
		check(!AssetProvider.GetLoadTask().IsValid());
	}
#endif
	AssetProviders.Empty(); // TUniquePtr within the FAssetProviderSetKey deletes the AssetProviders.
}

void FActiveMountsLoader::LoadAsync(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	TConstArrayView<TRefCountPtr<UE::PackageName::IMountPoint>> InMountPoints,
	TFunction<void(bool bCanceled)>&& OnComplete)
{
	using namespace UE::PackageName;

	if (!bLoaderIsActive)
	{
		// We assume that the initial provider has been registered for a few reasons, such as being able to assume
		// that no MountPointData implies no AssetProvider has assets in that MountPoint.
		// To support that assumption we have to early exit here. We know that we can report completion in this case
		// because we do not unload anything until that point either.
		EventContext.AddCompletionWithCancelParam(MoveTemp(OnComplete), false /* bCanceled */);
		return;
	}

	TArray<TRefCountPtr<IMountPoint>> WaitForCompletionMounts;
	TArray<TRefCountPtr<IMountPoint>> TriggerMounts;
	for (const TRefCountPtr<IMountPoint>& MountPoint : InMountPoints)
	{
		if (MountPoint == nullptr)
		{
			continue;
		}

		FMountPointData* MountPointData = FindMountPointData(MountPoint.GetReference());
		if (!MountPointData)
		{
			continue;
		}
		FAssetProvider* AssetProvider = MountPointData->GetAssetProvider();
		if (!AssetProvider || AssetProvider->IsRequestedShutdown())
		{
			continue;
		}

		if (MountPointData->GetCurrentState() != EMountState::Loaded)
		{
			if (MountPointData->GetTargetState() != EMountState::Loaded)
			{
				TriggerMounts.Add(MountPoint);
			}
			if (OnComplete)
			{
				WaitForCompletionMounts.Add(MountPoint);
			}
		}
	}

	if (OnComplete)
	{
		// Create the subscriber before triggering any loads, because we may find that we can
		// complete a Load immediately and we will need to decrement the subscriber's RefCount,
		// so we need to have set it up already.
		if (WaitForCompletionMounts.IsEmpty())
		{
			// We only added to TriggerMounts in the case where we also added to WaitForCompletionMounts, so assert empty.
			check(TriggerMounts.IsEmpty());
			EventContext.AddCompletionWithCancelParam(MoveTemp(OnComplete), false /* bCanceled */);
		}
		else
		{
			TRefCountPtr<FMountLoadEventSubscriber> Subscriber = MakeRefCount<FMountLoadEventSubscriber>();
			Subscriber->OnComplete = MoveTemp(OnComplete);
			Subscriber->RemainingCount = WaitForCompletionMounts.Num();
			Subscriber->bIsLoadSubscriber = true;
			for (TRefCountPtr<IMountPoint>& WaitMount : WaitForCompletionMounts)
			{
				LoadSubscribers.FindOrAdd(MoveTemp(WaitMount)).Add(Subscriber);
			}
			WaitForCompletionMounts.Empty();
		}
	}

	for (const TRefCountPtr<IMountPoint>& TriggerMount : TriggerMounts)
	{
		FMountPointData* TriggerData = FindMountPointData(TriggerMount.GetReference());
		check(TriggerData); // We only added it to TriggerMounts if it existed
		// We only added the mount to TriggerMounts if GetTargetState() != Loaded, and no other mount states
		// (in particular, no transition mount states like Loading) are allowed in GetTargetState fields,
		// so we know the target state must be Unloaded.
		check(TriggerData->GetTargetState() == EMountState::Unloaded);
		switch (TriggerData->GetCurrentState())
		{
		case EMountState::Unloaded:
			TriggerData->SetTargetState(EMountState::Loaded);
			TriggerData->SetCurrentState(EMountState::Loading);
			check(TriggerData->GetAssetProvider()); // We only added it to TriggerMounts if it had an AssetProvider.
			AddRefMountPointLoad(UARI, TriggerData);
			break;
		case EMountState::Loading:
			// We previously received a load request that we're still working on, and after that but before now we
			// received an unload request that superseded it, but that had to wait until the load finishes before
			// it could operate. And now we have received a load request that supersedes the superseder.
			// Mark the unload as completed but canceled, and set targetstate back to loaded.
			TriggerData->SetTargetState(EMountState::Loaded);
			NotifyMountPointUnloadComplete(EventContext, TriggerMount, true /* bCanceled */);
			break;
		case EMountState::Loaded:
			check(false); // We only added it to TriggerMounts if it was not in Loaded
			break;
		case EMountState::Unloading:
			// We previously received an unload request that we are still working on, but now we have a load
			// request that supersedes it, but we have to wait for the unload to finish before we can start
			// working on the load. Mark the unload as completed but canceled, and set targetstate to loaded.
			TriggerData->SetTargetState(EMountState::Loaded);
			NotifyMountPointUnloadComplete(EventContext, TriggerMount, true /* bCanceled */);
			break;
		default:
			checkNoEntry();
			break;
		}
	}
}

void FActiveMountsLoader::ReloadAllAsync(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	TFunction<void(bool bCanceled)>&& OnComplete)
{
	if (!bLoaderIsActive)
	{
		// See the comment in LoadAsync. We set bCanceled=false because we know all mountpoints are loaded.
		EventContext.AddCompletionWithCancelParam(MoveTemp(OnComplete), false /* bCanceled */);
		return;
	}

	TArray<TRefCountPtr<UE::PackageName::IMountPoint>> MountPointsToLoad;
	for (FMountPointData& MountData : MountPoints)
	{
		FAssetProvider* AssetProvider = MountData.GetAssetProvider();
		if (!AssetProvider || AssetProvider->IsRequestedShutdown())
		{
			continue;
		}

		// Reload from AssetRegistry the MountPoints that we have previously unmounted.
		// Include MountPoints that are in the process of loading but have not finished loading yet, because we need
		// to wait on those before reporting to our caller.
		// Include MountPoints that are loaded but that have been requested to unload, because we need to cancel those
		// unloads.
		if (MountData.GetCurrentState() != EMountState::Loaded ||
			MountData.GetTargetState() != EMountState::Loaded)
		{
			const TRefCountPtr<UE::PackageName::IMountPoint>& MountPoint = MountData.GetMountPoint();
			MountPointsToLoad.Add(MountPoint);
		}
	}
	LoadAsync(UARI, EventContext, MountPointsToLoad, MoveTemp(OnComplete));
}

void FActiveMountsLoader::UnloadAsync(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	TConstArrayView<TRefCountPtr<UE::PackageName::IMountPoint>> InMountPoints,
	TFunction<void(bool bCanceled)>&& OnComplete)
{
	using namespace UE::PackageName;

	if (!bLoaderIsActive)
	{
		ensureMsgf(false, TEXT("UnloadAsync called before ActiveMountsInitialized. The unload call will be ignored."));
		EventContext.AddCompletionWithCancelParam(MoveTemp(OnComplete), true /* bCanceled */);
		return;
	}

	TArray<TRefCountPtr<IMountPoint>> WaitForCompletionMounts;
	TArray<TRefCountPtr<IMountPoint>> TriggerMounts;
	for (const TRefCountPtr<IMountPoint>& MountPoint : InMountPoints)
	{
		if (MountPoint == nullptr)
		{
			continue;
		}

		FMountPointData* MountPointData = FindMountPointData(MountPoint.GetReference());
		if (!MountPointData)
		{
			continue;
		}
		FAssetProvider* AssetProvider = MountPointData->GetAssetProvider();
		if (!AssetProvider || AssetProvider->IsShutdown()) // UnloadAsync is still allowed to operate when IsRequestedShutdown
		{
			continue;
		}
		if (MountPointData->IsErrorNoUnload() || AssetProvider->IsErrorNoUnload())
		{
			continue;
		}

		if (MountPointData->GetCurrentState() != EMountState::Unloaded)
		{
			if (MountPointData->GetTargetState() != EMountState::Unloaded)
			{
				TriggerMounts.Add(MountPoint);
			}
			if (OnComplete)
			{
				WaitForCompletionMounts.Add(MountPoint);
			}
		}
	}

	if (OnComplete)
	{
		// Create the subscriber before triggering any loads, because we may find that we can
		// complete an unload immediately and we will need to decrement the subscriber's RefCount,
		// so we need to have set it up already.
		if (WaitForCompletionMounts.IsEmpty())
		{
			// We only added to TriggerMounts in the case where we also added to WaitForCompletionMounts, so assert empty.
			check(TriggerMounts.IsEmpty());
			EventContext.AddCompletionWithCancelParam(MoveTemp(OnComplete), false /* bCanceled */);
		}
		else
		{
			TRefCountPtr<FMountLoadEventSubscriber> Subscriber = MakeRefCount<FMountLoadEventSubscriber>();
			Subscriber->OnComplete = MoveTemp(OnComplete);
			Subscriber->RemainingCount = WaitForCompletionMounts.Num();
			Subscriber->bIsLoadSubscriber = false;
			for (TRefCountPtr<IMountPoint>& WaitMount : WaitForCompletionMounts)
			{
				UnloadSubscribers.FindOrAdd(MoveTemp(WaitMount)).Add(Subscriber);
			}
			WaitForCompletionMounts.Empty();
		}
	}

	for (const TRefCountPtr<IMountPoint>& TriggerMount : TriggerMounts)
	{
		FMountPointData* TriggerData = FindMountPointData(TriggerMount.GetReference());
		check(TriggerData); // We only added it to TriggerMounts if it existed
		// We only added the mount to TriggerMounts if GetTargetState() != Unloaded, and no other mount states
		// (in particular, no transition mount states like Loading) are allowed in GetTargetState fields,
		// so we know the target state must be Loaded.
		check(TriggerData->GetTargetState() == EMountState::Loaded);
		switch (TriggerData->GetCurrentState())
		{
		case EMountState::Unloaded:
			check(false); // We only added it to TriggerMounts if it was not in Unloaded
			break;
		case EMountState::Loading:
			// We previously received a load request that we are still working on, but now we have an unload
			// request that supersedes it, but we have to wait for the load to finish before we can start working
			// on the unload. Mark the load as completed but canceled, and set targetstate to unloaded.
			TriggerData->SetTargetState(EMountState::Unloaded);
			NotifyMountPointLoadComplete(EventContext, TriggerMount, true /* bCanceled */);
			break;
		case EMountState::Loaded:
			TriggerData->SetTargetState(EMountState::Unloaded);
			TriggerData->SetCurrentState(EMountState::Unloading);
			check(TriggerData->GetAssetProvider()); // We only added it to TriggerMounts if it had an AssetProvider.
			AddRefMountPointUnload(UARI, TriggerData);
			break;
		case EMountState::Unloading:
			// We previously received an unload request that we're still working on, and after that but before now
			// we received a load request that superseded it, but that had to wait until the unload finishes before
			// it could operate. And now we have received an unload request that supersedes the superseder.
			// Mark the load as completed but canceled, and set targetstate back to unloaded.
			TriggerData->SetTargetState(EMountState::Unloaded);
			NotifyMountPointLoadComplete(EventContext, TriggerMount, true /* bCanceled */);
			break;
		default:
			checkNoEntry();
			break;
		}
	}
}

void FActiveMountsLoader::UnloadAllUnmountedAsync(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	TFunction<void(bool bCanceled)>&& OnComplete)
{
	if (!bLoaderIsActive)
	{
		ensureMsgf(false, TEXT("UnloadAllUnmountedAsync called before ActiveMountsInitialized. The unload call will be ignored."));
		EventContext.AddCompletionWithCancelParam(MoveTemp(OnComplete), true /* bCanceled */);
		return;
	}

	TArray<TRefCountPtr<UE::PackageName::IMountPoint>> MountPointsToUnload;
	for (FMountPointData& MountData : MountPoints)
	{
		FAssetProvider* AssetProvider = MountData.GetAssetProvider();
		if (!AssetProvider || AssetProvider->IsShutdown()) // UnloadAsync is still allowed to operate when IsRequestedShutdown
		{
			continue;
		}
		if (MountData.IsErrorNoUnload() || AssetProvider->IsErrorNoUnload())
		{
			continue;
		}
		const TRefCountPtr<UE::PackageName::IMountPoint>& MountPoint = MountData.GetMountPoint();

		// Unload from AssetRegistry the MountPoints that PackageName reports are not currently mounted.
		if (!MountPoint->IsMounted())
		{
			MountPointsToUnload.Add(MountPoint);
		}
	}
	UnloadAsync(UARI, EventContext, MountPointsToUnload, MoveTemp(OnComplete));
}

bool FActiveMountsLoader::IsLoaded(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	const TRefCountPtr<UE::PackageName::IMountPoint>& MountPoint)
{
	FMountPointData* MountData = MountPoints.FindByHash(
		GetTypeHash(MountPoint.GetReference()), MountPoint.GetReference());
	if (!MountData)
	{
		return false;
	}
	return MountData->GetCurrentState() == EMountState::Loaded;
}

bool FActiveMountsLoader::IsInProgress(UAssetRegistryImpl& UARI)
{
	if (UnloadTask.IsValid())
	{
		return true;
	}
	for (FAssetProviderSetKey& SetKey : AssetProviders)
	{
		FAssetProvider& AssetProvider = SetKey.GetAssetProvider();
		if (AssetProvider.GetLoadTask().IsValid())
		{
			return true;
		}
	}
	return false;
}

void FActiveMountsLoader::ReportWhenIdle(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	TFunction<void()> OnIdle)
{
	if (!IsInProgress(UARI))
	{
		EventContext.AddCompletion(MoveTemp(OnIdle));
		return;
	}
	OnIdleSubscribers.Add(MoveTemp(OnIdle));
}

void FActiveMountsLoader::OnActiveMountsInitialize(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	FInterfaceWriteScopeLock& ProofOfWriteLock)
{
	if (bLoaderIsActive)
	{
		return;
	}

	InitialProviderOnReadyForRegister(UARI, EventContext, EInitialProviderRegisterReason::ActiveMountsInitialize);
	// Note that we require the ProofOfWriteLock around the read of UARI.GuardedData.State.
	InitialProviderConditionalRegister(UARI, EventContext, UARI.GuardedData.State);
	bLoaderIsActive = true;
	UE_LOGFMT(LogAssetRegistry, Log, "ActiveMountsInitialize called. AssetRegistry data unloading is now available.");
}

void FActiveMountsLoader::TryRegisterAssetProviderAndAppendStateOutsideARLock(UAssetRegistryImpl& UARI,
	FActiveMountEvents& EventContext, FStringView StateFilePath, TFunction<void(bool bSucceeded)> OnComplete)
{
	using namespace UE::PackageName;

	FAssetProviderSetKey* ExistingSetKey = AssetProviders.FindByHash(GetTypeHash(StateFilePath), StateFilePath);
	if (ExistingSetKey)
	{
		FAssetProvider& ExistingAssetProvider = ExistingSetKey->GetAssetProvider();
		if (ExistingAssetProvider.GetRegistrationState() == ERegistrationState::Registered)
		{
			// IsRequestedShutdown and IsShutdown are only true when in Unregistering.
			check(!ExistingAssetProvider.IsRequestedShutdown());
			check(!ExistingAssetProvider.IsShutdown());

			// Part of the contract for registration is that all Assets in the AssetProvider's MountPoints end up loaded.
			// Request their AsyncLoad and wait on it to complete. Note that it might be canceled and we return with the
			// MountPoints not loaded, but that possibility is always present for our caller because another thread
			// may request and execute a cancel immediately after we leave the critical section and before our caller
			// tests the results. We are within the ActiveMountsLoaderLock but outside the ARLock, so
			// we can wait on LoadAsync so long as we do so outside the ActiveMountsLoaderLock.
			TArray<TRefCountPtr<IMountPoint>> AssetProviderMountPoints
				= GatherMountPointsOfAssetProvider(ExistingAssetProvider);
			LoadAsync(UARI, EventContext, AssetProviderMountPoints,
				[OnComplete = MoveTemp(OnComplete)](bool bCanceled)
				{
					// Return true because the AssetProvider is (or was at one point during the initial function)
					// registered, even if the load was canceled or the reload failed.
					if (OnComplete)
					{
						OnComplete(true);
					}
				});
			return;
		}
		else
		{
			PendingRegistrationOps.Add({ FString(StateFilePath), MoveTemp(OnComplete), ERegistrationState::Registering });
			return;
		}
	}

	// Create the AssetProvider, put it in the Registering state. We have to do this now, before we know whether it
	// will succeed, so that future register attempts will defer themselves rather than racing with it.
	TUniquePtr<FAssetProvider> AssetProviderPtr(new FAssetProvider(StateFilePath));
	FAssetProvider* AssetProvider = AssetProviderPtr.Get();
	bool bAlreadyExisted;
	AssetProviders.Add(FAssetProviderSetKey(MoveTemp(AssetProviderPtr)), &bAlreadyExisted);
	check(!bAlreadyExisted); // Otherwise it would have been found above.

	// Load from disk in a separate AsyncTask and then call the registration function with the loaded state.
	// Note that we can rely on UARI and this to still be available, because AssetRegistry destructor calls Shutdown,
	// and Shutdown waits for ActiveFireAndForgetTasks to clear.
	// Note that we can rely on AssetProvider to be still available, because it can only be removed by unregister,
	// and any unregister is deferred until we complete and set its state to Registered (or remove it ourselves).
	uint64 TaskHandle = NextTaskHandle++;
	UE::Tasks::FTask Task = UE::Tasks::Launch(TEXT("ActiveMountsRegister"),
		[&UARI, AssetProvider, OnComplete = MoveTemp(OnComplete), TaskHandle]() mutable
		{
			StaticRunRegisterTask(UARI, AssetProvider, MoveTemp(OnComplete), TaskHandle);
		});
	// It should be impossible for TaskHandle to already exist, since we just allocated a new unique value, and
	// overflow is not possible due to 64-bit counter.
	check(!ActiveFireAndForgetTasks.Contains(TaskHandle));
	ActiveFireAndForgetTasks.Add(TaskHandle, MoveTemp(Task));
}

void FActiveMountsLoader::StaticRunRegisterTask(UAssetRegistryImpl& UARI, FAssetProvider* AssetProvider,
	TFunction<void(bool bSucceeded)> OnComplete, uint64 TaskHandle)
{
	// Called outside of any lock. UARI is guaranteed to be valid due to AssetRegistry
	// not shutting down until we remove our task from ActiveFireAndForgetTasks. Check for this being set to null
	// through UARI's pointer before derefencing this.
	LLM_SCOPE(ELLMTag::AssetRegistry);

	bool bSucceeded = false;
	FEventContext AREventContext;
	FActiveMountEvents EventContext;
	FActiveMountsLoader* pThis = nullptr;
	FString StateFilePath;

	// Some contractual obligations we enforce when exiting the function:
	// 1. Broadcast the AssetRegistry's events from AppendState, if we called AppendState.
	// 2. Call the externally provided OnComplete function.
	// 3. Process any ActiveMount events; this might include continuations that call pending
	//    Registration ops. This has to be done before #4.
	// 4. Notify ActiveMountsLoader that we are no longer a pending task, to unblock WaitJoin or Shutdown.
	ON_SCOPE_EXIT
	{
		UARI.Broadcast(AREventContext);
		if (OnComplete)
		{
			OnComplete(bSucceeded);
		}

		// This Broadcast might call continuations that execute other Registration Ops.
		EventContext.Broadcast();

		{
			UE::TScopeLock ActiveMountsLockScopeLock(UARI.ActiveMountsLoader.ActiveMountsLock);
			pThis = UARI.ActiveMountsLoader.Inner.load(std::memory_order_relaxed);
			if (pThis)
			{
				pThis->ActiveFireAndForgetTasks.Remove(TaskHandle);
			}
		}
	};

	// RemoveFailedAssetProvider is called from within the ActiveMountsLock, only if pNewValueOfThis != nullptr,
	// in the cases where the the load failed or ActiveMounts was shutdown and we need to remove the AssetProvider
	// we added.
	auto RemoveFailedAssetProviderInsideLock = [&AssetProvider](FActiveMountsLoader* pThis)
		{
			int32 NumRemoved = pThis->AssetProviders.RemoveByHash(
				GetTypeHash(AssetProvider->GetFilePath()), AssetProvider->GetFilePath());
			// The AssetProvider must have been in the set because we were the only one with the right to change
			// its registration state that was set by TryRegisterAssetProviderAndAppendStateOutsideARLock.
			check(NumRemoved == 1);
			AssetProvider = nullptr; // AssetProvider was deleted during RemoveByHash
			pThis->AssetProviders.Shrink();
		};

	// Enters the lock, calls RemoveFailedAssetProviderInsideLock, and also calls TriggerAvailableRegistrationOps,
	// which is required by contract anytime membership in AssetProviders changes (exception: Loader Shutdown).
	auto HandleFailedRegisterOutsideLock = [&UARI, &EventContext, &RemoveFailedAssetProviderInsideLock]()
		{
			UE::TScopeLock ActiveMountsLockScopeLock(UARI.ActiveMountsLoader.ActiveMountsLock);
			FActiveMountsLoader* pThis = UARI.ActiveMountsLoader.Inner.load(std::memory_order_relaxed);
			if (pThis)
			{
				RemoveFailedAssetProviderInsideLock(pThis);
			}
			if (!pThis || pThis->bShutdown)
			{
				return;
			}
			pThis->TriggerAvailableRegistrationOps(UARI, EventContext);
		};

#if WITH_DEV_AUTOMATION_TESTS
	TOptional<TArray<FString>> MockMountPoints;
#endif
	// Fetch AssetProvider->StateFilePath so we can access it outside the lock.
	{
		UE::TScopeLock ActiveMountsLockScopeLock(UARI.ActiveMountsLoader.ActiveMountsLock);
		pThis = UARI.ActiveMountsLoader.Inner.load(std::memory_order_relaxed);
		if (!pThis)
		{
			// Unexpected; Shutdown should have waited for our task to finish before deleting Inner.
			// Since Inner has been destroyed, we can not trust AssetProvider to be a valid pointer,
			// and we can't fetch the Filename from it to finish our contract of appending the provider's
			// Assets to the AssetRegistry's state.
			UE_LOGF(LogAssetRegistry, Error,
				"Unexpected destruction of ActiveMountsLoader while the StaticRunRegisterTask task is still executing. "
				"We can not complete the load of the Assets from the requested ActiveMountsRegisterAndLoadFilePathAsync call; we lost the filename.");
			return;
		}
		StateFilePath = AssetProvider->GetFilePath();

#if WITH_DEV_AUTOMATION_TESTS
		TArray<FString>* MockMountPointsPtr = pThis->MockAssetProviders.Find(StateFilePath);
		if (MockMountPointsPtr)
		{
			MockMountPoints.Emplace(*MockMountPointsPtr);
			AssetProvider->SetIsMockProvider(true);
		}
#endif
	}

	FAssetRegistryState StateToAppend;
	FAssetRegistryLoadResults LoadResults;
#if WITH_DEV_AUTOMATION_TESTS
	if (MockMountPoints.IsSet())
	{
		// Trigger the prerequisites of AppendState, but otherwise do nothing. We do not yet add any Assets to the
		// AssetRegistry for our mock AssetProviders.
		{
			UE::AssetRegistry::FInterfaceWriteScopeLock InterfaceScopeLock(UARI.InterfaceLock);
			{
				UE::TScopeLock ActiveMountsLockScopeLock(UARI.ActiveMountsLoader.ActiveMountsLock);
				pThis = UARI.ActiveMountsLoader.Inner.load(std::memory_order_relaxed);
				if (pThis && !pThis->bShutdown)
				{
					// Do the work we can only do while inside both locks
					pThis->InitialProviderOnReadyForRegister(UARI, EventContext, EInitialProviderRegisterReason::AppendState);
					pThis->InitialProviderConditionalRegister(UARI, EventContext, UARI.GuardedData.State);
				}
			}
		}
	}
	else
#endif
	{
		// Load the AssetRegistryState outside of any locks. If it fails, exit and report all of our contracts.
		TUniquePtr<FArchive> FileArchive = OpenReadStateFileArchive(StateFilePath);
		if (!FileArchive)
		{
			HandleFailedRegisterOutsideLock();
			return;
		}

		FAssetRegistryLoadOptions LoadOptions = UE::AssetRegistry::Premade::GetLoadOptions();
		check(LoadOptions.bMountPointsRequireSeparateAllocationBlocks == true);
		if (!StateToAppend.Load(*FileArchive, LoadOptions, LoadResults))
		{
			HandleFailedRegisterOutsideLock();
			return;
		}
		FileArchive.Reset();

		// Append the state to the AssetRegistry.
		{
			// We have to enter the AssetRegistry lock around the read of UARI.GuardedData.State. Note that
			// we also have to enter the AssetRegistry lock before entering ActiveMountsLoader lock, to match required
			// lock order and avoid deadlocks, so it is important that we have not entered the ActiveMountsLoader yet.
			UE::AssetRegistry::FInterfaceWriteScopeLock InterfaceScopeLock(UARI.InterfaceLock);

			// Enter the ActiveMountsLoader lock to be able to access ActiveMounts data during
			// InitialProviderOnReadyForRegister
			{
				UE::TScopeLock ActiveMountsLockScopeLock(UARI.ActiveMountsLoader.ActiveMountsLock);
				// After entering the lock, check again for any early exits or earlier calculations that may have changed.
				// DELETED THIS-POINTER WARNING: Check pThis!=nullptr first before reading any data, this
				// may have been deleted while outside the lock.
				pThis = UARI.ActiveMountsLoader.Inner.load(std::memory_order_relaxed);
				if (pThis && !pThis->bShutdown)
				{
					// Do the work we can only do while inside both locks
					pThis->InitialProviderOnReadyForRegister(UARI, EventContext, EInitialProviderRegisterReason::AppendState);
					pThis->InitialProviderConditionalRegister(UARI, EventContext, UARI.GuardedData.State);
				}

				// Call AppendState below outside of the ActiveMountsLoader lock for better performance.
			}

			// AppendState now that we've handled any required prerequisites.
			UARI.GuardedData.AppendState(AREventContext, StateToAppend, EAppendMode::Append, /*bEmitAssetEvents*/ true);
		}
	}

	// Update the ActiveMounts's data on the AssetProvider and the AssetProvider's MountPoints.
	{
		UE::TScopeLock ActiveMountsLockScopeLock(UARI.ActiveMountsLoader.ActiveMountsLock);

		// After reentering the lock, check again for any early exits or earlier calculations that may have changed.
		// DELETED THIS-POINTER WARNING: Check pThis!=nullptr first before reading any data, this
		// may have been deleted while outside the lock.
		pThis = UARI.ActiveMountsLoader.Inner.load(std::memory_order_relaxed);
		if (!pThis || pThis->bShutdown)
		{
			if (pThis)
			{
				RemoveFailedAssetProviderInsideLock(pThis);
			}
			// In the deleted or bShutdown case, we set bSucceeded=true, to satisfy the meaning that bSucceeded=true
			// if we successfully appended the state to the AssetRegistry, even if ActiveMountsLoading is disabled.
			bSucceeded = true;
			return;
		}
		AssetProvider->SetStore(LoadResults.Store);

		pThis->ParseInitialState(*AssetProvider, StateToAppend
#if WITH_DEV_AUTOMATION_TESTS
			, MockMountPoints
#endif
		);
		AssetProvider->SetRegistrationState(ERegistrationState::Registered);
		bSucceeded = true;

		// We have modified the Registration state of an AssetProvider, so we have to process any pending
		// Registration Ops before leaving the lock.
		pThis->TriggerAvailableRegistrationOps(UARI, EventContext);
	}
}

bool FActiveMountsLoader::TryLoadStateAndRegisterAssetProvider(UAssetRegistryImpl& UARI,
	FActiveMountEvents& EventContext, FInterfaceWriteScopeLock& ProofOfWriteLock, FPakPlatformFile* PakPlatformFile,
	FStringView StateFilePath, FAssetRegistryState& OutLoadedState)
{
	using namespace UE::PackageName;

	// This function uses a legacy behavior that causes poor performance: load the file off disk inside
	// the AssetRegistry lock (and to make it even easier, also inside the ActiveMounts lock). It is used only for
	// the load of cooked AssetRegistry.bin for built-in plugins during the startup LoadPremadeAssetRegistry.
	// If it becomes a performance issue, we will instead need to trigger these loads asynchronously and delay the
	// AssetRegistry's reporting of bPreloadingComplete=true that happens at the end of LoadPremadeAssetRegistry
	// until after the asynchronous loads have completed.

	TStringBuilder<256> FilePathStr(InPlace, StateFilePath);
	FAssetRegistryLoadResults LoadResults;
#if WITH_DEV_AUTOMATION_TESTS
	TOptional<TArray<FString>> MockMountPoints;
	TArray<FString>* MockMountPointsPtr = MockAssetProviders.FindByHash(GetTypeHash(StateFilePath), StateFilePath);
	if (MockMountPointsPtr)
	{
		MockMountPoints.Emplace(*MockMountPointsPtr);
	}
	// There's nothing we need to do during load for the Mock objects
	if (!MockMountPoints.IsSet())
#endif
	{
		// Optimization: if we're using pak files then only search paks (avoid unnecessary fallback to loose)
		bool bFileExists = PakPlatformFile != nullptr
			? PakPlatformFile->FindFileInPakFiles(*FilePathStr)
			: IFileManager::Get().FileExists(*FilePathStr);
		if (!bFileExists)
		{
			return false;
		}
		TUniquePtr<FArchive> FileArchive = OpenReadStateFileArchive(StateFilePath);
		if (!FileArchive)
		{
			return false;
		}

		FAssetRegistryLoadOptions LoadOptions = UE::AssetRegistry::Premade::GetLoadOptions();
		check(LoadOptions.bMountPointsRequireSeparateAllocationBlocks == true);
		if (!OutLoadedState.Load(*FileArchive, LoadOptions, LoadResults))
		{
			return false;
		}
	}

	FAssetProviderSetKey* ExistingSetKey = AssetProviders.FindByHash(GetTypeHash(StateFilePath), StateFilePath);
	if (ExistingSetKey)
	{
		FAssetProvider& ExistingAssetProvider = ExistingSetKey->GetAssetProvider();
		if (ExistingAssetProvider.GetRegistrationState() == ERegistrationState::Registered)
		{
			// Handling register/unregister races between different threads without a separate critical section would
			// be complicated, so we require that our caller enter the registration critical section that is also entered
			// when unregistering. AssetProvider.IsShutdown will only ever be set when the AssetProvider is also atomically
			// cleared within that critical section. Therefore we cannot find an IsShutdown() == true in this function.
			check(!ExistingAssetProvider.IsRequestedShutdown());
			check(!ExistingAssetProvider.IsShutdown());

			// Our caller will unconditionally push the Assets from the state we just loaded into the AssetRegistry. We
			// need to mark any MountPoints that were unloaded as loaded, or if a Load or Unload is in progress, mark
			// the new TargetState.
			for (FMountPointData& MountData : MountPoints)
			{
				if (MountData.GetAssetProvider() != &ExistingAssetProvider)
				{
					continue;
				}
				const TRefCountPtr<IMountPoint>& MountPoint = MountData.GetMountPoint();
				switch (MountData.GetCurrentState())
				{
				case EMountState::Loaded:
					// No action necessary.
					break;
				case EMountState::Loading:
					// Treat this the same way LoadAsync does. We can't stop the Load in progress, so let it complete.
					// All we're doing here is canceling any possible follow-up unload request.
					MountData.SetTargetState(EMountState::Loaded);
					NotifyMountPointUnloadComplete(EventContext, MountPoint, true /* bCanceled */);
					break;
				case EMountState::Unloaded:
					// First handle this the same way LoadAsync does, but with a change to skip the AddRef.
					MountData.SetTargetState(EMountState::Loaded);
					MountData.SetCurrentState(EMountState::Loading);
					// Do not call AddRefMountPointLoad; we don't need it and we don't want to create a LoadTask.

					// Then complete the load the same way that RunAssetProviderLoadTask does, but without the Release
					MountData.SetCurrentState(EMountState::Loaded);
					// Do not call ReleaseMountPointLoad; we didn't call AddRefMountPointLoad so it would be unbalanced.
					// NotifyMountPointLoadComplete is not required; we can't have any Listeners because we
					// were not in the Loading state. But call it anyway to guarantee the contract.
					NotifyMountPointLoadComplete(EventContext, MountPoint, false /* bCanceled */);
					break;
				case EMountState::Unloading:
					// Treat this the same way LoadAsync does. We can't stop the Unload in progress, so let it complete,
					// but leave a message for it via SetTargetState that it needs to queue a load when it's done.
					MountData.SetTargetState(EMountState::Loaded);
					NotifyMountPointUnloadComplete(EventContext, MountPoint, true /* bCanceled */);
					break;
				default:
					checkNoEntry();
					break;
				}
			}
			return true;
		}
		else
		{
			// This function does not support being called on an AssetProvider that is in the middle of Registering
			// or Unregistering; it is not needed by our current usecases for it and it would be complicated to add.
			// Ignore the registration request and log an error.
			UE_LOGF(LogAssetRegistry, Error, "TryLoadStateAndRegisterAssetProvider was called with AssetProvider filename %ls, "
				"which is already in a pending state %u. This function does not support AssetProviders in a transition state, we will ignore the call.",
				*FilePathStr, (uint32) ExistingAssetProvider.GetRegistrationState());
			return false;
		}
	}

	TUniquePtr<FAssetProvider> AssetProviderPtr(new FAssetProvider(StateFilePath));
	FAssetProvider& AssetProvider = *AssetProviderPtr;
	AssetProvider.SetStore(LoadResults.Store);
#if WITH_DEV_AUTOMATION_TESTS
	AssetProvider.SetIsMockProvider(MockMountPoints.IsSet());
#endif

	bool bAlreadyExisted;
	AssetProviders.Add(FAssetProviderSetKey(MoveTemp(AssetProviderPtr)), &bAlreadyExisted);
	// Assert !bAlreadyExisted because we would expensively destroy and recreate if it did and would need to not call
	// ParseInitialState. bAlreadyExisted cannot occur because we tested AssetProviders.FindByHash above.
	check(!bAlreadyExisted);

	ParseInitialState(AssetProvider, OutLoadedState
#if WITH_DEV_AUTOMATION_TESTS
		, MockMountPoints
#endif
	);

	// Since we successfully loaded the AssetRegistry file, we expect our caller to call AppendState on it, so we have
	// to trigger the registration of the initial provider now to satisfy the requirement that GuardedData.State is
	// composed only of AssetDatas from the initial provider.
	InitialProviderOnReadyForRegister(UARI, EventContext, EInitialProviderRegisterReason::AppendState);
	InitialProviderConditionalRegister(UARI, EventContext, UARI.GuardedData.State);

	AssetProvider.SetRegistrationState(ERegistrationState::Registered);

	// We have modified the Registration state of an AssetProvider, so we have to process any pending
	// Registration Ops before leaving the lock.
	TriggerAvailableRegistrationOps(UARI, EventContext);

	return true;
}

TSharedPtr<FUnregisterData> FActiveMountsLoader::TryStartUnregisterAssetProvider(UAssetRegistryImpl& UARI,
	FActiveMountEvents& EventContext, FStringView StateFilePath, bool bUnloadFirst,
	TFunction<void(bool bSucceeded)> OnComplete)
{
	FAssetProviderSetKey* SetKey = AssetProviders.FindByHash(GetTypeHash(StateFilePath), StateFilePath);
	if (!SetKey)
	{
		EventContext.AddCompletionWithSuccessParam(MoveTemp(OnComplete), false /* bSucceeded */);
		return nullptr;
	}
	FAssetProvider& AssetProvider = SetKey->GetAssetProvider();
	if (AssetProvider.IsInitialProvider())
	{
		ensureMsgf(false, TEXT("ActiveMounts received a request to unregister an AssetProvider, but the filepath is the global premade AssetRegistry, which is not unregisterable. ")
			TEXT("Ignoring the unregister request. FilePath = %s"),
			*FString(StateFilePath));
		EventContext.AddCompletionWithSuccessParam(MoveTemp(OnComplete), false /* bSucceeded */);
		return nullptr;
	}

	if (AssetProvider.GetRegistrationState() != ERegistrationState::Registered)
	{
		PendingRegistrationOps.Add({
			FString(StateFilePath), MoveTemp(OnComplete), ERegistrationState::Unregistering, bUnloadFirst });
		return nullptr;
	}

	// IsShutdown or IsRequestedShutdown can only be set upon entering the unregistering state
	check(!AssetProvider.IsShutdown());
	check(!AssetProvider.IsRequestedShutdown());
	AssetProvider.SetIsRequestedShutdown(true);
	AssetProvider.SetRegistrationState(ERegistrationState::Unregistering);

	TSharedPtr<FUnregisterData> UnregisterData = MakeShared<FUnregisterData>();
	PendingUnregisters.Add(UnregisterData);

	UnregisterData->AssetProvider = &AssetProvider;
	UnregisterData->OnComplete = MoveTemp(OnComplete);
	UnregisterData->bLoadsComplete = !AssetProvider.GetLoadTask().IsValid();
	UnregisterData->bUnloadsComplete = true;
	if (bUnloadFirst && bLoaderIsActive)
	{
		TArray<TRefCountPtr<UE::PackageName::IMountPoint>> MountPointsToUnload;
		for (FMountPointData& MountData : MountPoints)
		{
			if (MountData.GetAssetProvider() == &AssetProvider
				&& MountData.GetCurrentState() != EMountState::Unloaded)
			{
				MountPointsToUnload.Add(MountData.GetMountPoint());
			}
		}
		if (!MountPointsToUnload.IsEmpty())
		{
			UnregisterData->bUnloadsComplete = false;
			UnloadAsync(UARI, EventContext, MountPointsToUnload,
				[UnregisterData, &UARI](bool bCanceled) mutable
				{
					StaticOnUnloadCompleteForUnregisterAssetProvider(UARI, MoveTemp(UnregisterData));
				});
		}
	}
	// Add our continuation function last, after the possible completion event added by UnloadAsync, so that we see
	// the new value of bUnloadsComplete and can possibly run FinishUnregisterAssetProvider immediately.
	EventContext.AddCompletion([&UARI, UnregisterData]() mutable
		{
			FActiveMountsLoader::StaticContinuationForUnregisterAssetProvider(UARI, MoveTemp(UnregisterData));
		});

	return UnregisterData;
}

void FActiveMountsLoader::StaticContinuationForUnregisterAssetProvider(UAssetRegistryImpl& UARI,
	TSharedPtr<FUnregisterData> UnregisterData)
{
	FActiveMountEvents EventContext;
	{
		UE::TScopeLock ActiveMountsLockScopeLock(UARI.ActiveMountsLoader.ActiveMountsLock);
		FActiveMountsLoader* pThis = UARI.ActiveMountsLoader.Inner.load(std::memory_order_relaxed);

		UnregisterData->bStartUnregisterComplete = true;
		// If we are Shutdown, Shutdown handled calling OnComplete, we don't need to do anything.
		if (pThis && !pThis->bShutdown)
		{
			if (UnregisterData->IsComplete())
			{
				pThis->FinishUnregisterAssetProvider(UARI, EventContext, UnregisterData);
			}
		}
	}
	EventContext.Broadcast();
}

void FActiveMountsLoader::StaticOnUnloadCompleteForUnregisterAssetProvider(UAssetRegistryImpl& UARI,
	TSharedPtr<FUnregisterData> UnregisterData)
{
	FActiveMountEvents EventContext;
	{
		UE::TScopeLock ActiveMountsLockScopeLock(UARI.ActiveMountsLoader.ActiveMountsLock);
		FActiveMountsLoader* pThis = UARI.ActiveMountsLoader.Inner.load(std::memory_order_relaxed);

		UnregisterData->bUnloadsComplete = true;
		// If we are Shutdown, Shutdown handled calling OnComplete, we don't need to do anything.
		if (pThis && !pThis->bShutdown)
		{
			if (UnregisterData->IsComplete())
			{
				pThis->FinishUnregisterAssetProvider(UARI, EventContext, UnregisterData);
			}
		}
	}
	EventContext.Broadcast();
}

void FActiveMountsLoader::MarkLoadCompleteForAnyUnregisterAssetProvider(UAssetRegistryImpl& UARI,
	FActiveMountEvents& EventContext)
{
	// This signal for UnregisterDatas is called from within the ActiveMountsLock, but *this might be Shutdown.
	// If we are Shutdown, Shutdown handled calling OnComplete on all PendingUnregisters, we don't need to do anything.
	if (bShutdown)
	{
		return;
	}

	TArray<TSharedPtr<FUnregisterData>> CompletedDatas;
	for (const TSharedPtr<FUnregisterData>& Ptr : PendingUnregisters)
	{
		if (!Ptr->bLoadsComplete && Ptr->AssetProvider && !Ptr->AssetProvider->GetLoadTask().IsValid())
		{
			Ptr->bLoadsComplete = true;
			if (Ptr->IsComplete())
			{
				CompletedDatas.Add(Ptr);
			}
		}
	}
	for (TSharedPtr<FUnregisterData>& Ptr : CompletedDatas)
	{
		FinishUnregisterAssetProvider(UARI, EventContext, Ptr);
	}
}

void FActiveMountsLoader::FinishUnregisterAssetProvider(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	const TSharedPtr<FUnregisterData>& UnregisterData)
{
	FAssetProvider* AssetProvider = UnregisterData->AssetProvider;
	if (!AssetProvider)
	{
		// AssetProvider can only be set to null during Shutdown, after bShutdown = true.
		// This early exit shouldn't happen because callers should not call FinishUnregisterAssetProvider during
		// Shutdown, but if it does happen we can just abandon our responsibility to finish initializing the
		// now-null AssetProvider.
		ensureMsgf(false,
			TEXT("ActiveMounts::FinishUnregisterAssetProvider unexpectedly called with null AssetProvider. ")
			TEXT("Null AssetProvider should only be possible during Shutdown, and caller should not call in that case. bShutdown == %d."),
			(uint32)bShutdown);
		return;
	}
	// IsRequestedShutdown==true because it is set in TryStartUnregisterAssetProvider and nothing can unset it until
	// it is destroyed.
	check(AssetProvider->IsRequestedShutdown());
	// IsShutdown!=true because it is only set in FinishUnregisterAssetProvider.
	check(!AssetProvider->IsShutdown());
	// GetLoadTask can not be valid, because we set IsRequestedShutdown, which blocks any new one, and did not
	// set bLoadComplete and call FinishUnregisterAssetProvider until we observed !LoadTask.IsValid().
	check(!AssetProvider->GetLoadTask().IsValid());

	AssetProvider->SetIsShutdown(true);

	for (TSet<FMountPointData>::TIterator Iter(MountPoints); Iter; ++Iter)
	{
		FMountPointData& MountData = *Iter;
		if (MountData.GetAssetProvider() == AssetProvider)
		{
			NotifyMountPointLoadComplete(EventContext, MountData.GetMountPoint(), true /* bCanceled */);
			NotifyMountPointUnloadComplete(EventContext, MountData.GetMountPoint(), true /* bCanceled */);

			// A MountPoint in a transition state holds a Load or Unload refcount. A Load refcount is not possible
			// here because we already waited on Load to finish, but the Unload refcount could still exist; we don't
			// always call and wait for Unload in TryStartUnregisterAssetProvider, and another Unload may have already
			// been in progress. We are setting the MountData's AssetProvider to null, or removing it from
			// MountDatas, and in either case the UnloadTask will not look at it when it gets back into the lock,
			// so we are free to clear its unloading state, and when doing so we need to drop its concomitant refcount.
			if (MountData.GetCurrentState() == EMountState::Unloading)
			{
				ReleaseMountPointUnload(UARI, &MountData);
			}
			if (MountData.HasMultipleProviders())
			{
				// Leave it in a terminal state; with no AssetProvider it can never be loaded or unloaded again, and
				// a transition state would make every future request on it a silent no-op.
				MountData.SetCurrentState(EMountState::Unloaded);
				MountData.SetTargetState(EMountState::Unloaded);
				MountData.SetAssetProvider(nullptr);
			}
			else
			{
				Iter.RemoveCurrent();
				continue;
			}
		}
	}
	MountPoints.Shrink();
	LoadSubscribers.Shrink();
	UnloadSubscribers.Shrink();
	PendingUnregisters.RemoveSwap(UnregisterData);
	PendingUnregisters.Shrink();

	int32 NumRemoved = AssetProviders.RemoveByHash(
		GetTypeHash(AssetProvider->GetFilePath()), AssetProvider->GetFilePath());
	// The AssetProvider must have been in the set because we were the only one with the right to change
	// its registration state that was set by TryStartUnregisterAssetProvider.
	check(NumRemoved == 1);
	AssetProvider = nullptr; // AssetProvider was deleted during RemoveByHash
	AssetProviders.Shrink();
	EventContext.AddCompletionWithSuccessParam(MoveTemp(UnregisterData->OnComplete), true /* bSucceeded */);
	UnregisterData->OnComplete.Reset();

	// We have modified the Registration state of an AssetProvider, so we have to process any pending
	// Registration Ops before leaving the lock.
	TriggerAvailableRegistrationOps(UARI, EventContext);
}

void FActiveMountsLoader::TriggerAvailableRegistrationOps(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext)
{
	// This function needs to execute at the end of any function that changes an AssetProvider's RegistrationState (or
	// removes it from the AssetProviders set) before the caller leaves the lock after the change. It has to
	// execute within the same critical section so that no new Registration can be called and preempt a pending
	// registration for the same AssetProvider. Preempting a pending registration would break our contract that
	// Register and Unregister operations on the same AssetProvider execute in the order in which they are called.

	// Continue checking the list for available entries until the list is empty or we don't find anything, in case one
	// of the triggered op(s) hits an early exit and does not call TriggerAvailableRegistrationOps. Ops are not pushed
	// onto the list if they are available, so any new ops pushed on the list while we are looping will not be available
	// and the loop will terminate.

	int32 InfiniteLoopGuardMax = PendingRegistrationOps.Num() * 2 + 100;
	int32 InfiniteLoopGuardNum = 0;
	while (!PendingRegistrationOps.IsEmpty())
	{
		if (InfiniteLoopGuardNum++ > InfiniteLoopGuardMax)
		{
			UE_LOGF(LogAssetRegistry, Fatal, "Infinite loop detected in FActiveMountsLoader::TriggerAvailableRegistrationOps");
		}
		TMap<FString, FPendingRegistrationOp> TriggeredProviders;
		for (TArray<FPendingRegistrationOp>::TIterator Iter(PendingRegistrationOps); Iter; ++Iter)
		{
			const FString& StateFilePath = Iter->StateFilePath;
			FAssetProviderSetKey* SetKey = AssetProviders.FindByHash(GetTypeHash(StateFilePath), StateFilePath);

			// If the Provider is in a non-transition state, it is available. Non-transition states are unregistered
			// (does not exist in the set) or Registered.
			if (!SetKey || SetKey->GetAssetProvider().GetRegistrationState() == ERegistrationState::Registered)
			{
				// If multiple Ops for the same AssetProvider exist in the PendingRegistrationOps list, to honor our
				// order-of-call contract we need to take the first one and leave the rest in the list.
				FPendingRegistrationOp& ExistingOp = TriggeredProviders.FindOrAdd(StateFilePath);
				if (!ExistingOp.StateFilePath.IsEmpty())
				{
					continue;
				}
				ExistingOp = MoveTemp(*Iter);
				Iter.RemoveCurrent();
			}
		}

		if (TriggeredProviders.IsEmpty())
		{
			return;
		}

		for (TPair<FString, FPendingRegistrationOp>& Pair : TriggeredProviders)
		{
			FPendingRegistrationOp& Op = Pair.Value;
			if (Op.OpType == ERegistrationState::Registering)
			{
				TryRegisterAssetProviderAndAppendStateOutsideARLock(UARI, EventContext, Op.StateFilePath,
					MoveTemp(Op.OnComplete));
			}
			else
			{
				check(Op.OpType == ERegistrationState::Unregistering);
				TryStartUnregisterAssetProvider(
					UARI, EventContext, Op.StateFilePath, Op.bUnloadFirst, MoveTemp(Op.OnComplete));
				// Note there may be a continuation or a call to OnComplete in EventContext
			}
		}
	}
}

void FActiveMountsLoader::InitialProviderReport(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	FAssetProviderInitData& StateInitData)
{
	if (bInitialProviderReported)
	{
		return;
	}
	bInitialProviderReported = true;
	FString StateFilePath = UE::AssetRegistry::CreateStandardFilename(StateInitData.StateFilePath);
	TUniquePtr<FAssetProvider> AssetProviderPtr(new FAssetProvider(StateFilePath));
	FAssetProvider& AssetProvider = *AssetProviderPtr;
	AssetProvider.SetStore(StateInitData.StoreUsedByState);
	AssetProvider.SetRegistrationState(ERegistrationState::Registered);

	if (AssetProviders.FindByHash(GetTypeHash(AssetProvider.GetFilePath()), AssetProvider.GetFilePath()))
	{
		UE_LOGFMT(LogAssetRegistry, Warning, "Premade Assetregistry uses a filename that was already used in another call to AppendState. "
			"The earlier call prematurely registered it, and AssetRegistry data for assets without MountPoints currently known "
			"in FPackageName at the time of its earlier registration will remain loaded for the entire process.");
		return;
	}

	AssetProviders.Add(FAssetProviderSetKey(MoveTemp(AssetProviderPtr)));
	AssetProvider.SetIsInitialProvider(true);

	// We have modified the Registration state of an AssetProvider, so we have to process any pending
	// Registration Ops before leaving the lock. This is important to prove we're honoring the contract even though
	// it's unlikely that we have any pending ops at this point.
	TriggerAvailableRegistrationOps(UARI, EventContext);
}

void FActiveMountsLoader::InitialProviderOnReadyForRegister(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	EInitialProviderRegisterReason Reason)
{
	if (bInitialProviderReadyForRegister)
	{
		return;
	}

	switch (Reason)
	{
	case EInitialProviderRegisterReason::ActiveMountsInitialize:
		// Expected flow, no notes
		break;
	case EInitialProviderRegisterReason::EarlierState:
		UE_LOGFMT(LogAssetRegistry, Error,
			"Assets were added to the AssetRegistry before LoadPremadeAssetRegistry was called. "
			"We will prematurely register the premade AssetRegistry with ActiveMountsLoader. "
			"AssetRegistry data for assets without MountPoints currently known in FPackageName will remain loaded for the entire process.");
		break;
	case EInitialProviderRegisterReason::AppendState:
		UE_LOGFMT(LogAssetRegistry, Log,
			"AppendState was called with another AssetRegistry before ActiveMountsInitialize was called. Triggering ActiveMountsInitialize.");
		break;
	default:
		checkNoEntry();
		break;
	}
	bInitialProviderReadyForRegister = true;
}

void FActiveMountsLoader::InitialProviderConditionalRegister(UAssetRegistryImpl& UARI,
	FActiveMountEvents& EventContext, FAssetRegistryState& InitialProviderState)
{
	if (bInitialProviderRegistered
		|| !bInitialProviderReported || !bInitialProviderReadyForRegister)
	{
		return;
	}

	for (FAssetProviderSetKey& SetKey : AssetProviders)
	{
		FAssetProvider& AssetProvider = SetKey.GetAssetProvider();
		if (AssetProvider.IsInitialProvider())
		{
			ParseInitialState(AssetProvider, InitialProviderState
#if WITH_DEV_AUTOMATION_TESTS
				, TOptional<TArray<FString>>() // MockMountPoints
#endif
			);
			break;
		}
	}
	bInitialProviderRegistered = true;
}

void FActiveMountsLoader::OnMountPointsMounted(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	TConstArrayView<TRefCountPtr<UE::PackageName::IMountPoint>> InMountPoints)
{
	if (InMountPoints.IsEmpty())
	{
		return;
	}
	if (bLoaderIsActive && bAutoUnload && bAutoUnloadInitialUnloadTriggered)
	{
		LoadAsync(UARI, EventContext, InMountPoints, TFunction<void(bool bCanceled)>());
	}
}

void FActiveMountsLoader::OnMountPointsDismounted(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext,
	FInterfaceWriteScopeLock& ProofOfWriteLock,
	TConstArrayView<TRefCountPtr<UE::PackageName::IMountPoint>> InMountPoints)
{
	if (InMountPoints.IsEmpty())
	{
		return;
	}
	if (bAutoUnload)
	{
		if (!bAutoUnloadInitialUnloadTriggered)
		{
			// Automatically unload AssetRegistry data for unmounted MountPoints.
			UnloadAllUnmountedAsync(UARI, EventContext, TFunction<void(bool bCanceled)>());
			bAutoUnloadInitialUnloadTriggered = true;
		}
	}
	if (bLoaderIsActive && bAutoUnload)
	{
		UnloadAsync(UARI, EventContext, InMountPoints, TFunction<void(bool bCanceled)>());
	}
}

void FActiveMountsLoader::ParseInitialState(FAssetProvider& AssetProvider, const FAssetRegistryState& State
#if WITH_DEV_AUTOMATION_TESTS
	, const TOptional<TArray<FString>>& MockMountPoints
#endif
)
{
	using namespace UE::PackageName;

	TDirectoryTree<TRefCountPtr<IMountPoint>> UsedMountPoints;
	TSet<FString> UnmountedRoots;
#if WITH_DEV_AUTOMATION_TESTS
	if (MockMountPoints.IsSet())
	{
		for (const FString& LongPackageName : *MockMountPoints)
		{
			TRefCountPtr<IMountPoint> MountPoint = FPackageName::FindMountPointByChildLongPackageName(LongPackageName);
			if (!MountPoint)
			{
				FString ContentDir = LongPackageName;
				ContentDir.RemoveFromStart(TEXT("/"));
				ContentDir.RemoveFromEnd(TEXT("/"));
				ContentDir = FPaths::Combine(FPaths::ProjectPluginsDir(), TEXT("ActiveMountsTest"), ContentDir);
				MountPoint = FPackageName::FindOrAddMountPoint(LongPackageName, ContentDir);
				if (!MountPoint)
				{
					UE_LOGF(LogAssetRegistry, Error, "Could not add MountPoint %ls, %ls.", *LongPackageName, *ContentDir);
				}
			}
			if (MountPoint)
			{
				UsedMountPoints.FindOrAdd(MountPoint->GetLongPackageName()) = MoveTemp(MountPoint);
			}
		}
	}
	else
#endif
	{
		// If this parsing is too expensive, we can instead do the parsing during cook, and save the list of MountPoints
		// into the serialized AssetRegistry and pass them from FAssetRegistryState::Load rather than calculating them here.
		TStringBuilder<256> PathStr;
		IPluginManager& PluginManager = IPluginManager::Get();

		State.EnumerateAllPaths([&PathStr, &UsedMountPoints, &UnmountedRoots, &AssetProvider, &PluginManager](FName PathName)
			{
				PathStr.Reset();
				PathStr << PathName;
				if (PathStr.Len() > 0 && !FStringView(PathStr).EndsWith('/'))
				{
					PathStr << '/';
				}
				FStringView MountPointRoot = FPackageName::SplitPackageNameRoot(PathStr, nullptr,
					FPackageName::EPathFormatFlags::MountPointSlashes);
				if (MountPointRoot.IsEmpty())
				{
					// Invalid PathName, we don't allow unloading these and don't allow adding them to mount points.
					UE_LOGFMT(LogAssetRegistry, Warning,
						"ActiveMountsLoader found an invalid path in a cooked AssetRegistry. AssetRegistry data for assets in this path will always remain loaded. "
						"AssetRegistryFile: '{AssetRegistryFile}', Path: '{Path}'.",
						*FString(AssetProvider.GetFilePath()), *PathStr);
					return;
				}
				TRefCountPtr<IMountPoint>* MountPointPtr = UsedMountPoints.FindClosestValue(PathStr);
				if (!MountPointPtr)
				{
					TRefCountPtr<IMountPoint> MountPoint = FPackageName::FindMountPointByChildLongPackageName(PathStr);

					if (!MountPoint)
					{
						// Look for a plugin matching the MountPointRoot, if one exists, add it as an unmounted mountpoint.
						// Get "PluginName" from "/PluginName/" by trimming 1 from begin and end.
						FStringView PluginName = MountPointRoot.Mid(1, MountPointRoot.Len() - 2);
						TSharedPtr<IPlugin> Plugin = PluginManager.FindPlugin(PluginName);
						if (Plugin)
						{
							MountPoint = FPackageName::FindOrAddMountPoint(MountPointRoot, Plugin->GetContentDir());
						}
					}

					if (MountPoint)
					{
						UsedMountPoints.FindOrAdd(MountPoint->GetLongPackageName()) = MoveTemp(MountPoint);
					}
					else
					{
						if (!UnmountedRoots.FindByHash(GetTypeHash(MountPointRoot), MountPointRoot))
						{
							if (!AssetProvider.HasMissingMountPoints())
							{
								UE_LOGFMT(LogAssetRegistry, Warning,
									"ActiveMountsLoader found paths in an unrecognized mountpoint in a cooked AssetRegistry. AssetRegistry data for assets in this path will always remain loaded. "
									"AssetRegistryFile: '{AssetRegistryFile}', Path: '{Path}'.",
									*FString(AssetProvider.GetFilePath()), *PathStr);
							}
							UnmountedRoots.Add(FString(MountPointRoot));
						}
					}
				}
			});
	}

	if (!UnmountedRoots.IsEmpty())
	{
		// We do not treat this as an error for the entire AssetProvider; we still allow unloading AssetDatas in
		// recognized mountpoints in the AssetProvider.
		// TODO: We could eliminate this warning and allow unloading Assets whenever they are registered if we
		// added support for placeholder MountPoints with known packagename but unknown contentpath.
		AssetProvider.SetHasMissingMountPoints(true);
	}

	// Record the MountPoints
	for (const TPair<FStringView, TRefCountPtr<IMountPoint>>& Pair : UsedMountPoints)
	{
		IMountPoint* MountPoint = Pair.Value.GetReference();
		FMountPointData& MountData = FindOrAddMountPointData(MountPoint, EMountState::Loaded);

		if (MountData.GetAssetProvider() != nullptr || MountData.HasMultipleProviders())
		{
			if (!MountData.HasMultipleProviders())
			{
				MountData.SetHasMultipleProviders(true);
				MountData.SetIsErrorNoUnload(true);
				UE_LOGFMT(LogAssetRegistry, Error,
					"ActiveMountsLoader found assets under MountPoint present in multiple cooked AssetRegistries. "
					"Unloading is not yet supported when assets are present in multiple registries. "
					"Assets from this MountPoint will no longer be unloadable. "
					"MountPoint: '{MountPoint}', AssetRegistryFile1: '{AssetRegistryFile1}', AssetRegistryFile2: '{AssetRegistryFile2}'.",
					*FString(MountData.GetMountPoint()->GetLongPackageName()),
					*FString(MountData.GetAssetProvider()->GetFilePath()),
					*FString(AssetProvider.GetFilePath()));
			}
			continue;
		}
		MountData.SetAssetProvider(&AssetProvider);

		// Mount points have a starting slash and terminating slash: "/MountPoint/"
		// If they have more than one path segment - "/Path/Leaf/" we need to use a slower method to find them.
		SIZE_T NumSlashes = Algo::Count(MountPoint->GetLongPackageName(), '/');
		if (NumSlashes > 2)
		{
			MountData.SetIsMultiSegmentName(true);
		}
	}

	// Look for parent/child mounts
	for (const TPair<FStringView, TRefCountPtr<IMountPoint>>& Pair : UsedMountPoints)
	{
		IMountPoint* Parent = Pair.Value.GetReference();
		TRefCountPtr<IMountPoint>* Closest = UsedMountPoints.FindClosestValue(Parent->GetLongPackageName());
		if (Closest && Closest->GetReference() != Parent)
		{
			IMountPoint* Child = Closest->GetReference();
			// Don't call FindOrAdd because that could invalidate our FMountPointData pointers, but do assert that
			// they exist from our FindOrAdd call above.
			FMountPointData* ParentData = FindMountPointData(Parent);
			FMountPointData* ChildData = FindMountPointData(Child);
			check(ParentData);
			check(ChildData);
			if (!ParentData->IsParentOrChild() || !ChildData->IsParentOrChild())
			{
				ParentData->SetIsParentOrChild(true);
				ParentData->SetIsErrorNoUnload(true);
				ChildData->SetIsParentOrChild(true);
				ChildData->SetIsErrorNoUnload(true);
				UE_LOGFMT(LogAssetRegistry, Warning,
					"ActiveMountsLoader found assets in cooked AssetRegistry that use a parent and child MountPoint. "
					"We do not yet efficiently support unloading and reloading assets when parent and child mount points are present, so we are disabling unload of any assets in these mountpoints. "
					"AssetRegistryFile: '{AssetRegistryFile}', MountPoint1: '{MountPoint1}', MountPoint2: '{MountPoint2}'.",
					*FString(AssetProvider.GetFilePath()),
					*FString(Parent->GetLongPackageName()),
					*FString(Child->GetLongPackageName()));
			}
		}
	}
}

FMountPointData& FActiveMountsLoader::FindOrAddMountPointData(UE::PackageName::IMountPoint* MountPoint,
	EMountState InitialState)
{
	using namespace UE::PackageName;

	// We guarantee returning a FMountPointData& and don't have a mechanism for reporting invalid argument,
	// so caller must guarantee MountPoint != nullptr.
	check(MountPoint != nullptr);

	FMountPointData* MountPointData = MountPoints.FindByHash(GetTypeHash(MountPoint), MountPoint);
	if (MountPointData)
	{
		return *MountPointData;
	}

	FSetElementId Id = MountPoints.Add(FMountPointData(TRefCountPtr<IMountPoint>(MountPoint), InitialState));
	return MountPoints[Id];
}

FMountPointData* FActiveMountsLoader::FindMountPointData(UE::PackageName::IMountPoint* MountPoint)
{
	return MountPoints.FindByHash(GetTypeHash(MountPoint), MountPoint);
}

TArray<TRefCountPtr<UE::PackageName::IMountPoint>>
FActiveMountsLoader::GatherMountPointsOfAssetProvider(FAssetProvider& AssetProvider)
{
	using namespace UE::PackageName;

	TArray<TRefCountPtr<IMountPoint>> AssetProviderMountPoints;
	for (FMountPointData& MountPointData : this->MountPoints)
	{
		if (MountPointData.GetAssetProvider() == &AssetProvider)
		{
			AssetProviderMountPoints.Add(MountPointData.GetMountPoint());
		}
	}
	return AssetProviderMountPoints;
}

void FActiveMountsLoader::NotifyMountPointLoadComplete(FActiveMountEvents& EventContext,
	const TRefCountPtr<UE::PackageName::IMountPoint>& MountPoint, bool bCanceled)
{
	TArray<TRefCountPtr<FMountLoadEventSubscriber>> Subscribers;
	if (LoadSubscribers.RemoveAndCopyValue(MountPoint, Subscribers))
	{
		for (TRefCountPtr<FMountLoadEventSubscriber>& Subscriber : Subscribers)
		{
			check(Subscriber); // nullptrs are never added to LoadSubscribers
			if (Subscriber->RemainingCount <= 0 || !Subscriber->bIsLoadSubscriber)
			{
				ensureMsgf(false,
					TEXT("ActiveMounts found an invalid MountLoadEventSubscriber registered in LoadSubscribers. ")
					TEXT("We will not send the notification and this may cause a softlock. ")
					TEXT("MountPoint = %s, RemainingCount = %d, bIsLoadSubscriber = %s, bWasCanceled = %s"),
					*FString(MountPoint->GetLongPackageName()), Subscriber->RemainingCount,
					*::LexToString(Subscriber->bIsLoadSubscriber), *::LexToString(Subscriber->bWasCanceled));
				continue;
			}
			Subscriber->bWasCanceled |= bCanceled;
			Subscriber->RemainingCount--;
			if (Subscriber->RemainingCount == 0)
			{
				EventContext.AddCompletionWithCancelParam(MoveTemp(Subscriber->OnComplete), Subscriber->bWasCanceled);
			}
		}
		ConditionalShrinkUsuallyEmptyContainer(LoadSubscribers);
	}
}

void FActiveMountsLoader::NotifyMountPointUnloadComplete(FActiveMountEvents& EventContext,
	const TRefCountPtr<UE::PackageName::IMountPoint>& MountPoint, bool bCanceled)
{
	TArray<TRefCountPtr<FMountLoadEventSubscriber>> Subscribers;
	if (UnloadSubscribers.RemoveAndCopyValue(MountPoint, Subscribers))
	{
		for (TRefCountPtr<FMountLoadEventSubscriber>& Subscriber : Subscribers)
		{
			check(Subscriber); // nullptrs are never added to UnloadSubscribers
			if (Subscriber->RemainingCount <= 0 || Subscriber->bIsLoadSubscriber)
			{
				ensureMsgf(false,
					TEXT("ActiveMounts found an invalid MountLoadEventSubscriber registered in UnloadSubscribers. ")
					TEXT("We will not send the notification and this may cause a softlock. ")
					TEXT("MountPoint = %s, RemainingCount = %d, bIsLoadSubscriber = %s, bWasCanceled = %s"),
					*FString(MountPoint->GetLongPackageName()), Subscriber->RemainingCount,
					*::LexToString(Subscriber->bIsLoadSubscriber), *::LexToString(Subscriber->bWasCanceled));
				continue;
			}
			Subscriber->bWasCanceled |= bCanceled;
			Subscriber->RemainingCount--;
			if (Subscriber->RemainingCount == 0)
			{
				EventContext.AddCompletionWithCancelParam(MoveTemp(Subscriber->OnComplete), Subscriber->bWasCanceled);
			}
		}
		ConditionalShrinkUsuallyEmptyContainer(UnloadSubscribers);
	}
}

void FActiveMountsLoader::ConditionalNotifyIdle(UAssetRegistryImpl& UARI, FActiveMountEvents& EventContext)
{
	if (OnIdleSubscribers.IsEmpty())
	{
		return;
	}
	if (IsInProgress(UARI))
	{
		return;
	}
	for (TFunction<void()>& OnIdle : OnIdleSubscribers)
	{
		EventContext.AddCompletion(MoveTemp(OnIdle));
	}
	OnIdleSubscribers.Empty();
}

void FActiveMountsLoader::AddRefMountPointLoad(UAssetRegistryImpl& UARI, FMountPointData* MountPointData)
{
	// Caller must not call AddRef if MountPointData is null or does not have an AssetProvider.
	check(MountPointData && MountPointData->GetAssetProvider());
	FAssetProvider* AssetProvider = MountPointData->GetAssetProvider();
	AssetProvider->GetLoadRefCountPtr()++;
	UE::Tasks::FTask& LoadTask = AssetProvider->GetLoadTask();
	if (LoadTask.IsValid())
	{
		// Nothing to do, the task is still running its loop and will pick up the new MountPoint.
		return;
	}

	LoadTask = UE::Tasks::Launch(TEXT("ActiveMountsLoad"), [&UARI, this, AssetProvider]()
		{
			RunAssetProviderLoadTask(UARI, *AssetProvider);
		});
}

void FActiveMountsLoader::ReleaseMountPointLoad(UAssetRegistryImpl& UARI, FMountPointData* MountPointData)
{
	// Caller must not call Release if MountPointData is null or does not have an AssetProvider.
	check(MountPointData && MountPointData->GetAssetProvider());
	MountPointData->GetAssetProvider()->GetLoadRefCountPtr()--;
	// Release is not responsible for shutting down the LoadTask; RunAssetProviderLoadTask polls the
	// refcount and shuts itself down when it sees 0.
}

void FActiveMountsLoader::AddRefMountPointUnload(UAssetRegistryImpl& UARI, FMountPointData* MountPointData)
{
	// Caller must not call AddRef if MountPointData is null or does not have an AssetProvider.
	check(MountPointData && MountPointData->GetAssetProvider());
	MountPointUnloadRefCount++;
	if (UnloadTask.IsValid())
	{
		// Nothing to do, the task is still running its loop and will pick up the new MountPoint.
		return;
	}
	UnloadTask = UE::Tasks::Launch(TEXT("ActiveMountsUnload"), [&UARI, this]()
		{
			RunMountPointUnloadTask(UARI);
		});
}

void FActiveMountsLoader::ReleaseMountPointUnload(UAssetRegistryImpl& UARI, FMountPointData* MountPointData)
{
	// Caller must not call Release if MountPointData is null.
	check(MountPointData);
	MountPointUnloadRefCount--;
	// Release is not responsible for shutting down the UnloadTask; RunMountPointUnloadTaskRunMountPointUnloadTask polls the
	// refcount and shuts itself down when it sees 0.
}

void FActiveMountsLoader::AssetProviderLoadTask_GatherMountPoints(FAssetProvider& AssetProvider,
	TArray<TRefCountPtr<UE::PackageName::IMountPoint>>& OutMountPointsToLoad, bool& bInOutHasMultiSegmentPath)
{
	OutMountPointsToLoad.Reserve(AssetProvider.GetLoadRefCountPtr());
	for (FMountPointData& MountData : MountPoints)
	{
		if (MountData.GetCurrentState() == EMountState::Loading
			&& MountData.GetAssetProvider() == &AssetProvider)
		{
			OutMountPointsToLoad.Add(MountData.GetMountPoint());
			bInOutHasMultiSegmentPath |= MountData.IsMultiSegmentName();
		}
	}
}

void FActiveMountsLoader::AssetProviderLoadTask_MarkLoadingComplete(UAssetRegistryImpl& UARI,
	FAssetProvider& AssetProvider, TArray<TRefCountPtr<UE::PackageName::IMountPoint>>& MountPointsToLoad,
	bool bLoadSuccessful, FActiveMountEvents& EventContext)
{
	for (TRefCountPtr<UE::PackageName::IMountPoint>& MountPoint : MountPointsToLoad)
	{
		// The MountPoints should still be in the Loading state, because nothing is allowed to take them out
		// of the loading state other than this function running on their AssetProvider, and we do not allow
		// a second instance of this function on the same AssetProvider at a time.
		FMountPointData* MountData = MountPoints.FindByHash(GetTypeHash(MountPoint), MountPoint);
		if (!MountData || MountData->GetAssetProvider() == nullptr)
		{
			// AssetProvider containing the MountData was unregistered.
			continue;
		}

		if (MountData->GetCurrentState() != EMountState::Loading)
		{
			// We can't handle a change in state because we proceeded with the Load outside of the lock.
			// There was no way for another thread to tell us to stop our Load.
			UE_LOGFMT(LogAssetRegistry, Error,
				"ActiveMounts: Failed to reload AssetRegistry data for mountpoint because the mountpoint unexpectedly changed loading state while we were loading it. "
				"The assets in the MountPoint might now be missing from the AssetRegistry. "
				"AssetRegistryFile: '{StateFilePath}', MountPoint: '{MountPoint}', CurrentState: '{CurrentState}.'",
				*FString(AssetProvider.GetFilePath()), *FString(MountPoint->GetLongPackageName()), int(MountData->GetCurrentState()));
			continue;
		}

		if (bLoadSuccessful)
		{
			MountData->SetCurrentState(EMountState::Loaded);
			ReleaseMountPointLoad(UARI, MountData);
			NotifyMountPointLoadComplete(EventContext, MountPoint, false /* bCanceled */);

			// It is possible that a request came in to unload the MountPoint while we were still working on the
			// load. The unload request was recorded in the targetstate if so, and no other action taken. Check
			// for that now and kick off the unload if so.
			if (MountData->GetTargetState() != EMountState::Loaded)
			{
				// TargetState can only be Loaded or Unloaded, transition states are not possible for it.
				check(MountData->GetTargetState() == EMountState::Unloaded);
				MountData->SetCurrentState(EMountState::Unloading);
				check(MountData->GetAssetProvider()); // We checked above for GetAssetProvider()
				AddRefMountPointUnload(UARI, MountData);
			}
		}
		else
		{
			// If the load failed or was canceled we never updated the AR. Mark that the mount points are still in
			// the Unloaded state and notify listeners that the load is completed but canceled. From a listener's
			// perspective, an error that caused the load to fail is the same behavior as a cancel.
			// Caveat: A failed load here after a succeeded load in a reregistration in
			// TryLoadStateAndRegisterAssetProvider will cause us to desync the MountPoint state from the AR state
			// here. It will require another Load to fix. We are not fixing this case because it's so rare.
			MountData->SetCurrentState(EMountState::Unloaded);
			ReleaseMountPointLoad(UARI, MountData);
			NotifyMountPointLoadComplete(EventContext, MountPoint, true /* bCanceled */);

			if (MountData->GetTargetState() != EMountState::Loaded)
			{
				// If an unload was requested, immediately mark it complete, bypassing the unload task.
				// TargetState can only be Loaded or Unloaded, transition states are not possible for it.
				check(MountData->GetTargetState() == EMountState::Unloaded);
				NotifyMountPointUnloadComplete(EventContext, MountPoint, false /* bCanceled */);
			}
			else
			{
				// If an unload was not requested, then we failed due to a load error. Treat this as an
				// implicit unload request that we have just satisfied, and mark its targetState as unloaded.
				MountData->SetTargetState(EMountState::Unloaded);
				// NotifyMountPointUnloadComplete should be a noop here, because otherwise the TargetState would
				// have already been set to Unloaded. But call it anyway to guarantee the notify contract is
				// satisfied if code changes and it becomes possible to not be a noop.
				NotifyMountPointUnloadComplete(EventContext, MountPoint, false /* bCanceled */);
			}
		}
	}
}

void FActiveMountsLoader::RunAssetProviderLoadTask(UAssetRegistryImpl& UARI, FAssetProvider& AssetProvider)
{
	LLM_SCOPE(ELLMTag::AssetRegistry);
	FActiveMountEvents OnExitEvents;
	TOptional<FActiveMountEvents> LoadNotifications;
	ON_SCOPE_EXIT
	{
		OnExitEvents.Broadcast();
		if (LoadNotifications)
		{
			LoadNotifications->Broadcast();
		}
	};

	auto MarkAsyncThreadComplete = [this, &AssetProvider, &UARI, &OnExitEvents]()
		{
			// Caller must call only while within the ActiveMounts critical section, to avoid a softlock race
			// where the main thread sees that the AsyncTask still exists and does not schedule another one,
			// but the AsyncTask is shutting down and does not plan to check for further work to do.
			AssetProvider.GetLoadTask() = UE::Tasks::FTask();

			// Note that this call might execute one or more deferred registration ops and might delete
			// the AssetProvider.
			MarkLoadCompleteForAnyUnregisterAssetProvider(UARI, OnExitEvents);

			ConditionalNotifyIdle(UARI, OnExitEvents);
		};

	// Requests might come in unbatched, or in batches that race with our load and come in after we
	// decide which MountPoints we will load from the disk. Keep repeatedly loading the AssetRegistry.bin file
	// and creating AssetDatas for the current batch of MountPoints out of it until we have no further load requests.
	for (int32 NumIterations = 0; /* Loop is terminated by break statements inside a lock */; ++NumIterations)
	{
		FString StateFilePath;
		TArray<TRefCountPtr<UE::PackageName::IMountPoint>> MountPointsToLoad;
		bool bHasMultiSegmentPath = false;
#if WITH_DEV_AUTOMATION_TESTS
		bool bIsMockProvider = false;
#endif
		{
			FActiveMountsLoader* pNewThis = UARI.ActiveMountsLoader.LockIfEnabled();
			// ActiveMounts were previously enabled otherwise this function would not be called, and Shutdown is not
			// supposed to disable ActiveMounts until after the thread running this function shuts down. So we
			// should still be enabled and pNewThis should be non-null and we don't have to handle exiting.
			check(pNewThis);
			ON_SCOPE_EXIT
			{
				UARI.ActiveMountsLoader.Unlock();
			};

			// We do however have to handle the shutdown signal, either global or for the AssetProvider, and leave the thread.
			if (bShutdown || AssetProvider.IsShutdown())
			{
				MarkAsyncThreadComplete();
				return;
			}

			// If no further MountPoints to load, leave the thread.
			if (AssetProvider.GetLoadRefCountPtr() == 0)
			{
				MarkAsyncThreadComplete();
				return;
			}

			if (AssetProvider.IsRequestedShutdown())
			{
				// The AssetProvider wants to shutdown, but wants us to cancel the load first so it can confirm
				// the MountPoints under it are unloaded. Gather them all and cancel the load.
				AssetProviderLoadTask_GatherMountPoints(AssetProvider, MountPointsToLoad, bHasMultiSegmentPath);
				LoadNotifications.Emplace();
				AssetProviderLoadTask_MarkLoadingComplete(UARI, AssetProvider, MountPointsToLoad,
					false /* bLoadSuccessful */, *LoadNotifications);
				MarkAsyncThreadComplete();
				return;
			}

			// If we have already run once, reschedule our task rather than continuing to run, to give any other
			// high priority tasks that have come in a chance to take our WorkerThread.
			if (NumIterations > 0)
			{
				AssetProvider.GetLoadTask() = UE::Tasks::Launch(TEXT("ActiveMountsLoad"), [&UARI, this, AssetProvider=&AssetProvider]()
					{
						RunAssetProviderLoadTask(UARI, *AssetProvider);
					});
				// Do not call MarkAsyncThreadComplete; we are still running the task.
				return;
			}

			StateFilePath = AssetProvider.GetFilePath();
#if WITH_DEV_AUTOMATION_TESTS
			bIsMockProvider = AssetProvider.IsMockProvider();
#endif
			// Leave the lock to load the file off of disk.
		}

		// Open the file and preload it, but do not deserialize it yet; we need to know the list of mountpoints first,
		// and we want to capture those as late as possible in case of stragglers while we are preloading the file.
		// Mock AssetProviders have no file on disk, so skip the open for them, the same as the register step does.
		TUniquePtr<FArchive> FileArchive;
#if WITH_DEV_AUTOMATION_TESTS
		if (!bIsMockProvider)
#endif
		{
			constexpr uint32 BufferSize = 10 * 1024 * 1024;
			FileArchive = OpenReadStateFileArchive(StateFilePath, BufferSize);
		}
		FixedTagPrivate::FWeakStorePtr Store;

		// Reenter the lock to get the list of mountpoints to load from the statefile.
		{
			FActiveMountsLoader* pNewThis = UARI.ActiveMountsLoader.LockIfEnabled();
			// Per the comment above, we should still be enabled and pNewThis should be non-null and we don't have to handle exiting.
			check(pNewThis);
			ON_SCOPE_EXIT
			{
				UARI.ActiveMountsLoader.Unlock();
			};

			// We do however have to handle the shutdown signal, either global or for the AssetProvider, and leave the thread.
			if (bShutdown || AssetProvider.IsShutdown())
			{
				MarkAsyncThreadComplete();
				return;
			}

			// Check whether LoadRefCountPtr is still non-zero.
			if (AssetProvider.GetLoadRefCountPtr() == 0)
			{
				MarkAsyncThreadComplete();
				return;
			}

			AssetProviderLoadTask_GatherMountPoints(AssetProvider, MountPointsToLoad, bHasMultiSegmentPath);
			if (MountPointsToLoad.Num() == 0)
			{
				// Unexpected, because MountPoints are supposed to drop their refcount before leaving the Loading
				// state.
				UE_LOGFMT(LogAssetRegistry, Error,
					"ActiveMounts: Some MountPoint left the loading state without dropping its refcount on the AssetProvider. "
					"AssetRegistryFile: {AssetRegistryFile}.",
					*StateFilePath);
				MarkAsyncThreadComplete();
				return;
			}

			if (AssetProvider.IsRequestedShutdown())
			{
				// Handle IsRequestedShutdown here as well, see comment above.
				LoadNotifications.Emplace();
				AssetProviderLoadTask_MarkLoadingComplete(UARI, AssetProvider, MountPointsToLoad,
					false /* bLoadSuccessful */, *LoadNotifications);
				MarkAsyncThreadComplete();
				return;
			}

			Store = AssetProvider.GetStore();
			// Leave the lock to deserialize the AssetRegistry state
		}

		TFunction<bool(FName PackageName)> KeepFunction;
		TDirectoryTree<bool> KeepTree;
		TSet<FString> KeepSet;
		if (!bHasMultiSegmentPath)
		{
			for (TRefCountPtr<UE::PackageName::IMountPoint>& MountPoint : MountPointsToLoad)
			{
				KeepSet.Add(FString(MountPoint->GetLongPackageName()));
			}
			KeepFunction = [&KeepSet](FName PackageName) -> bool
				{
					TStringBuilder<256> PathStr(InPlace, PackageName);
					// We have put MountPoint with slashes - /MountPoint/ - in our set, so get slashes for lookup.
					FStringView MountPointRoot = FPackageName::SplitPackageNameRoot(PathStr, nullptr,
						FPackageName::EPathFormatFlags::MountPointSlashes);
					if (MountPointRoot.IsEmpty())
					{
						// We never unload these (we log an error during initial parsing that we keep them loaded)
						// so we do not need to reload them now.
						return false;
					}
					return KeepSet.ContainsByHash(GetTypeHash(MountPointRoot), MountPointRoot);
				};
		}
		else
		{
			// In the case of mountpoint with more than one segment, we have to do a prefix lookup in our list of
			// mountpoints rather than a faster TSet lookup, because we don't know how much of the packagename to use
			// for the TSet lookup.
			for (TRefCountPtr<UE::PackageName::IMountPoint>& MountPoint : MountPointsToLoad)
			{
				KeepTree.FindOrAdd(MountPoint->GetLongPackageName()) = true;
			}
			KeepFunction = [&KeepTree](FName PackageName) -> bool
				{
					TStringBuilder<256> PathStr(InPlace, PackageName);
					FStringView ParentDir = FPathViews::GetPath(PathStr);
					if (ParentDir.IsEmpty())
					{
						// We never unload these (we log an error during initial parsing that we keep them loaded)
						// so we do not need to reload them now.
						return false;
					}
					return KeepTree.ContainsPathOrParent(ParentDir);
				};
		}

		bool bLoadSuccessful = false;
		FAssetRegistryLoadResults LoadResults;

#if WITH_DEV_AUTOMATION_TESTS
		if (bIsMockProvider)
		{
			// The register step did not add any Assets to the AssetRegistry for a mock AssetProvider, so there is
			// nothing to deserialize and nothing to consume, and the reload trivially succeeds.
			bLoadSuccessful = true;
		}
		else
#endif
		if (FileArchive)
		{
			FAssetRegistryState StateToAppend;
			FAssetRegistryLoadOptions LoadOptions = UE::AssetRegistry::Premade::GetLoadOptions();
			check(LoadOptions.bMountPointsRequireSeparateAllocationBlocks == true);
			LoadOptions.ShouldKeepPackage = MoveTemp(KeepFunction);
			LoadOptions.Store = MoveTemp(Store);
			bLoadSuccessful = StateToAppend.Load(*FileArchive, LoadOptions, LoadResults);

			if (bLoadSuccessful)
			{
				FEventContext AREventContext;
				{
					UE::AssetRegistry::FInterfaceWriteScopeLock InterfaceScopeLock(UARI.InterfaceLock);
					// Use ConsumeState rather than AppendState so that we don't create a new FStore for the
					// AssetDatas moved over from the StateToAppend, and we don't wastefully reallocate the AssetDatas.
					// ConsumeState also uses EAppendMode::OnlyUpdateNew, which is fine for our purpose which is
					// just reloading data that we previously unloaded.
					UARI.GuardedData.ConsumeState(AREventContext, MoveTemp(StateToAppend), /*bEmitAssetEvents*/ true);
				}
				UARI.Broadcast(AREventContext);
			}
		}

		// Update state data and send events for all of the MountPointsToLoad
		FActiveMountEvents EventContext;
		{
			FActiveMountsLoader* pNewThis = UARI.ActiveMountsLoader.LockIfEnabled();
			// Per the comment above, we should still be enabled and pNewThis should be non-null and we don't have to handle exiting.
			check(pNewThis);
			ON_SCOPE_EXIT
			{
				UARI.ActiveMountsLoader.Unlock();
			};

			// We do however have to handle the shutdown signal, either global or for the AssetProvider, and leave the thread.
			if (bShutdown || AssetProvider.IsShutdown())
			{
				MarkAsyncThreadComplete();
				return;
			}

			if (bLoadSuccessful)
			{
				// Refresh the Store pointer on the AssetProvider, in case the old store had been garbage collected and the load
				// allocated a new store.
				AssetProvider.SetStore(LoadResults.Store);
				UE_LOGFMT(LogAssetRegistry, Log, "ActiveMountsLoading reloaded AssetRegistry data for {NumMountPoints} MountPoints.",
					MountPointsToLoad.Num());
				AssetProviderLoadTask_MarkLoadingComplete(UARI, AssetProvider, MountPointsToLoad, true /* bLoadSuccessful */,
					EventContext);
			}
			else
			{
				TStringBuilder<256> MissingMountPointsStr;
				constexpr int32 MaxCount = 10;
				int32 Count = 0;
				for (const TRefCountPtr<UE::PackageName::IMountPoint>& MountPoint : MountPointsToLoad)
				{
					if (++Count > MaxCount)
					{
						MissingMountPointsStr << TEXT("\n\t\t...");
						break;
					}
					MissingMountPointsStr << TEXT("\n\t\t") << MountPoint->GetLongPackageName();
				}
				UE_LOGFMT(LogAssetRegistry, Error,
					"ActiveMounts: Failed to reload AssetRegistry data from a cooked AssetRegistry.bin file after some of its mountpoints were unloaded and then reloaded. "
					"All of the assets from that file that were unloaded can not be restored and will be missing until LoadAsync is tried again on them.\n\t"
					"AssetRegistryFile: '{AssetRegistryFile}'\n\t"
					"{NumMissingMountPoints} MissingMountPoints:"
					"{MissingMountPoints}",
					*StateFilePath, MountPointsToLoad.Num(), *MissingMountPointsStr);
				AssetProviderLoadTask_MarkLoadingComplete(UARI, AssetProvider, MountPointsToLoad, false /* bLoadSuccessful */,
					EventContext);
			}
		}
		EventContext.Broadcast();
	}
}

void FActiveMountsLoader::RunMountPointUnloadTask(UAssetRegistryImpl& UARI)
{
	LLM_SCOPE(ELLMTag::AssetRegistry);
	FActiveMountEvents OnIdleEvents;
	ON_SCOPE_EXIT
	{
		OnIdleEvents.Broadcast();
	};

	auto MarkAsyncThreadComplete = [this, &UARI, &OnIdleEvents]()
		{
			// Caller must call only while within the ActiveMounts critical section, to avoid a softlock race
			// where the main thread sees that the AsyncTask still exists and does not schedule another one,
			// but the AsyncTask is shutting down and does not plan to check for further work to do.
			UnloadTask = UE::Tasks::FTask();
			ConditionalNotifyIdle(UARI, OnIdleEvents);
		};

	// Requests might come in unbatched, or in batches that race with our unload and come in after we
	// decide which MountPoints we will unload. Keep repeatedly unloading the current batch until we have
	// no further unload requests.
	for (int32 NumIterations = 0; /* Loop is terminated by break statements inside a lock */ ; ++NumIterations)
	{
		TArray<TRefCountPtr<UE::PackageName::IMountPoint>> MountPointsToUnload;
		{
			FActiveMountsLoader* pNewThis = UARI.ActiveMountsLoader.LockIfEnabled();
			// ActiveMounts were previously enabled otherwise this function would not be called, and Shutdown is not
			// supposed to disable ActiveMounts until after the thread running this function shuts down. So we
			// should still be enabled and pNewThis should be non-null and we don't have to handle exiting.
			check(pNewThis);
			ON_SCOPE_EXIT
			{
				UARI.ActiveMountsLoader.Unlock();
			};

			// We do however have to handle the shutdown signal, and leave the thread.
			if (bShutdown)
			{
				MarkAsyncThreadComplete();
				return;
			}

			// If no further MountPoints to load, leave the thread.
			if (MountPointUnloadRefCount == 0)
			{
				MarkAsyncThreadComplete();
				return;
			}

			// If we have already run once, reschedule our task rather than continuing to run, to give any other
			// high priority tasks that have come in a chance to take our WorkerThread.
			if (NumIterations > 0)
			{
				UnloadTask = UE::Tasks::Launch(TEXT("ActiveMountsUnload"), [&UARI, this]()
					{
						RunMountPointUnloadTask(UARI);
					});
				// Do not call MarkAsyncThreadComplete; we are still running the task.
				return;
			}

			MountPointsToUnload.Reserve(MountPointUnloadRefCount);
			for (FMountPointData& MountData : MountPoints)
			{
				if (MountData.GetCurrentState() == EMountState::Unloading
					&& MountData.GetAssetProvider() != nullptr)
				{
					MountPointsToUnload.Add(MountData.GetMountPoint());
				}
			}
			if (MountPointsToUnload.Num() == 0)
			{
				// Unexpected, because MountPoints are supposed to drop their refcount before leaving the Unloading
				// state.
				UE_LOGFMT(LogAssetRegistry, Error,
					"ActiveMounts: Some MountPoint left the unloading state without dropping its MountPointUnloadRefCount.");
				MarkAsyncThreadComplete();
				return;
			}
			// Leave the ActiveMounts lock to modify the AssetRegistry state.
		}

		FEventContext AREventContext;
		{
			UE::AssetRegistry::FInterfaceWriteScopeLock InterfaceScopeLock(UARI.InterfaceLock);
			UARI.GuardedData.UnloadMountPoints(AREventContext, MountPointsToUnload);
		}
		UARI.Broadcast(AREventContext);

		// Update state data and send events for all of the unloaded MountPoints.
		FActiveMountEvents EventContext;
		{
			FActiveMountsLoader* pNewThis = UARI.ActiveMountsLoader.LockIfEnabled();
			// Per the comment above, we should still be enabled and pNewThis should be non-null and we don't have to handle exiting.
			check(pNewThis);
			ON_SCOPE_EXIT
			{
				UARI.ActiveMountsLoader.Unlock();
			};

			// We do however have to handle the shutdown signal, either global or for the AssetProvider, and leave the thread.
			if (bShutdown)
			{
				MarkAsyncThreadComplete();
				return;
			}

			UE_LOGFMT(LogAssetRegistry, Log, "ActiveMountsLoading unloaded AssetRegistry data for {NumMountPoints} MountPoints.",
				MountPointsToUnload.Num());

			for (TRefCountPtr<UE::PackageName::IMountPoint>& MountPoint : MountPointsToUnload)
			{
				// The MountPoints should still be in the Unloading state, because nothing is allowed to take them out
				// of the Unloading state other than this function, and we do not allow a second instance of this
				// function at a time.
				FMountPointData* MountData = MountPoints.FindByHash(GetTypeHash(MountPoint), MountPoint);
				if (!MountData || MountData->GetAssetProvider() == nullptr)
				{
					// AssetProvider owning the MountData was unregistered
					continue;
				}
				if (MountData->GetCurrentState() != EMountState::Unloading)
				{
					// We can't handle a change in state because we proceeded with the Unload outside of the lock.
					// There was no way for another thread to tell us to stop our Unload.
					UE_LOGFMT(LogAssetRegistry, Error,
						"ActiveMounts: Failed to unload AssetRegistry data for mountpoint because the mountpoint unexpectedly changed unloading state while we were unloading it. "
						"The assets in the MountPoint might now be missing from the AssetRegistry. "
						"MountPoint: '{MountPoint}', CurrentState: '{CurrentState}'.",
						*FString(MountPoint->GetLongPackageName()), int(MountData->GetCurrentState()));
					continue;
				}

				MountData->SetCurrentState(EMountState::Unloaded);
				ReleaseMountPointUnload(UARI, MountData);
				NotifyMountPointUnloadComplete(EventContext, MountPoint, false /* bCanceled */);

				// It is possible that a request came in to load the MountPoint while we were still working on the
				// unload. The load requested was recorded in the targetstate if so, and no other action taken. Check
				// for that now and kick off the load if so.
				if (MountData->GetTargetState() != EMountState::Unloaded)
				{
					// TargetState can only be Loaded or Unloaded, transition states are not possible for it.
					check(MountData->GetTargetState() == EMountState::Loaded);
					MountData->SetCurrentState(EMountState::Loading);
					check(MountData->GetAssetProvider()); // We checked above for GetAssetProvider
					AddRefMountPointLoad(UARI, MountData);
				}
			}
		}

		// Note that this EventContext might execute deferred registration events
		EventContext.Broadcast();
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void FActiveMountsLoader::AddMockAssetProvider(FStringView StateFilePath,
	TConstArrayView<FString> MountPointLongPackageNames)
{
	MockAssetProviders.Emplace(StateFilePath, MountPointLongPackageNames);
}

void FActiveMountsLoader::RemoveMockAssetProvider(FStringView StateFilePath)
{
	MockAssetProviders.RemoveByHash(GetTypeHash(StateFilePath), StateFilePath);
}
#endif // WITH_DEV_AUTOMATION_TESTS

} // namespace UE::AssetRegistry::Impl
