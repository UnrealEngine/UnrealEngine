// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compatibility/TedsActorCompatibilityConfig.h"

#include "DataStorage/Debug/Log.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/IConsoleManager.h"

namespace UE::Editor::DataStorage::ActorCompatibility::Private
{
	static FDelegateHandle UseProcessingQueueChangedHandle;

	// The actor reads are only safe off the game thread while the processing queue keeps the game thread parked for a phase.
	static IConsoleVariable* GetUseProcessingQueueCVar()
	{
		static const TCHAR* UseProcessingQueueCVarName = TEXT("mass.UseProcessingQueue");

		// The pointer is stable once the variable is registered, so it's looked up only once.
		static IConsoleVariable* ConsoleVariable = []
			{
				IConsoleVariable* Result = IConsoleManager::Get().FindConsoleVariable(UseProcessingQueueCVarName);
				checkf(Result, TEXT("%s is no longer available. Threaded actor sync reads it to tell whether the game thread stays "
					"parked for the duration of a processing phase, so its removal has to be handled here."), UseProcessingQueueCVarName);
				return Result;
			}();
		return ConsoleVariable;
	}

	static void OnThreadingConfigChanged(IConsoleVariable*)
	{
		if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			DataStorage->RefreshQueryExecutionModes();
		}
	}

	static bool bAllowThreadedActorSync = true;
	static FAutoConsoleVariableRef CVarAllowThreadedActorSync(
		TEXT("TEDS.Feature.ActorCompatibility.AllowThreadedActorSync"),
		bAllowThreadedActorSync,
		TEXT("When enabled, a selection of the actor sync processors/observers run their query callbacks off the game thread "
			"instead of being pinned to it."),
		FConsoleVariableDelegate::CreateStatic(&OnThreadingConfigChanged));
}

namespace UE::Editor::DataStorage::ActorCompatibility
{
	void BindConsoleVariableCallbacks()
	{
		if (IConsoleVariable* UseProcessingQueue = Private::GetUseProcessingQueueCVar())
		{
			Private::UseProcessingQueueChangedHandle =
				UseProcessingQueue->OnChangedDelegate().AddStatic(&Private::OnThreadingConfigChanged);
		}
	}

	void UnbindConsoleVariableCallbacks()
	{
		if (IConsoleVariable* UseProcessingQueue = Private::GetUseProcessingQueueCVar())
		{
			UseProcessingQueue->OnChangedDelegate().Remove(Private::UseProcessingQueueChangedHandle);
		}
		Private::UseProcessingQueueChangedHandle.Reset();
	}

	EResolvedExecutionMode ResolveActorSyncExecutionMode(const ICoreProvider&)
	{
		const IConsoleVariable* UseProcessingQueue = Private::GetUseProcessingQueueCVar();
		const bool bAllowed = Private::bAllowThreadedActorSync && UseProcessingQueue != nullptr && UseProcessingQueue->GetBool();

#if !NO_LOGGING
		static TOptional<bool> LoggedValue;
		if (LoggedValue != bAllowed)
		{
			LoggedValue = bAllowed;
			UE_LOGF(LogEditorDataStorage, Log, "Threaded actor sync %s.", bAllowed ? "enabled" : "disabled");
		}
#endif // !NO_LOGGING

		return bAllowed ? EResolvedExecutionMode::ThreadedChunks : EResolvedExecutionMode::GameThread;
	}
}
