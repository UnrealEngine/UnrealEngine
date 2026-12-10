// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformable/ChaosDeformable.h"
#include "ChaosDeformable/ChaosDeformablePrivate.h"
#include "Containers/Set.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#if WITH_EDITOR
#include "Async/Async.h"
#include "Logging/MessageLog.h"
#endif

#define LOCTEXT_NAMESPACE "FChaosDeformableModule"

void FChaosDeformableModule::StartupModule()
{
	// This code will execute after your module is loaded into memory; the exact timing is specified in the .uplugin file per-module
}

void FChaosDeformableModule::ShutdownModule()
{
	// This function may be called during shutdown to clean up your module.  For modules that support dynamic reloading,
	// we call this function before unloading the module.
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FChaosDeformableModule, ChaosDeformable)
DEFINE_LOG_CATEGORY(LogChaosDeformable);

namespace Chaos
{
	void WarnDeformableAuthoringIssue(const FString& Message)
	{
		// Solver resets rebuild constraints, so warn once per message per session
		static FCriticalSection WarnedMessagesLock;
		static TSet<FString> WarnedMessages;
		bool bAlreadyWarned;
		{
			FScopeLock Lock(&WarnedMessagesLock);
			WarnedMessages.Add(Message, &bAlreadyWarned);
		}
		if (bAlreadyWarned)
		{
			UE_LOGF(LogChaosDeformable, Verbose, "%ls", *Message);
			return;
		}

		UE_LOGF(LogChaosDeformable, Warning, "%ls", *Message);
#if WITH_EDITOR
		const FText MessageText = FText::FromString(Message);
		AsyncTask(ENamedThreads::GameThread, [MessageText]()
		{
			FMessageLog MessageLog(TEXT("ChaosDeformable"));
			MessageLog.SuppressLoggingToOutputLog();
			MessageLog.Warning(MessageText);
			MessageLog.Notify(MessageText);
		});
#endif
	}
}