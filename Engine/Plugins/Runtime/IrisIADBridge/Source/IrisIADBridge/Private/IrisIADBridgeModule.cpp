// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IrisIADAsyncLoadHandler.h"
#include "IrisIADBridgeLog.h"

#include "HAL/IConsoleManager.h"
#include "Internationalization/Text.h"
#include "Iris/ReplicationSystem/IrisAsyncLoadHandler.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogIrisIADBridge);

namespace UE::Net::IADBridge
{

static bool bDisplayReplicationDownloads = false;
static FAutoConsoleVariableRef CVarDisplayReplicationDownloads(
	TEXT("net.iris.DisplayReplicationDownloads"),
	bDisplayReplicationDownloads,
	TEXT("Show replication-driven on-demand install stats (in-flight, completed, failed, total bytes fetched) on the on-screen debug overlay."),
	ECVF_Default);

class FIrisIADBridgeModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// No explicit IrisCore module load: the registry is a static owned by IrisCore (already linked in via the
		// IRISCORE_API import), so registering does not need its StartupModule to have run. Forcing that load
		// would drag IrisCore's net-serializer registry freeze earlier in boot for no benefit. The Default
		// loading phase is well ahead of the first NetDriver/ReplicationSystem, which is all Iris requires.
		Handler = MakeShared<FIrisIADAsyncLoadHandler>();
		UE::Net::FIrisAsyncLoadHandlerRegistry::RegisterHandler(Handler.Get());

		OnScreenMessagesHandle = FCoreDelegates::OnGetOnScreenMessages.AddRaw(this, &FIrisIADBridgeModule::AppendOnScreenMessages);
	}

	virtual void ShutdownModule() override
	{
		if (OnScreenMessagesHandle.IsValid())
		{
			FCoreDelegates::OnGetOnScreenMessages.Remove(OnScreenMessagesHandle);
			OnScreenMessagesHandle.Reset();
		}

		if (Handler.IsValid())
		{
			UE::Net::FIrisAsyncLoadHandlerRegistry::UnregisterHandler(Handler.Get());
			Handler->CancelAll();
			Handler.Reset();
		}
	}

	virtual bool SupportsDynamicReloading() override
	{
		return false;
	}

private:
	void AppendOnScreenMessages(FCoreDelegates::FSeverityMessageMap& OutMessages)
	{
		if (!bDisplayReplicationDownloads)
		{
			return;
		}

		const FReplicationDownloadStatsSnapshot Stats = FIrisIADAsyncLoadHandler::GetStats();

		const FText Header = FText::FromString(FString::Printf(
			TEXT("Iris ReplicationDownloads: %d in-flight, %d done, %d failed, %.2f MB fetched"),
			Stats.InflightInstalls,
			Stats.CompletedInstalls,
			Stats.FailedInstalls,
			static_cast<double>(Stats.TotalBytesFetched) / (1024.0 * 1024.0)));

		OutMessages.Add(FCoreDelegates::EOnScreenMessageSeverity::Info, Header);
	}

	TSharedPtr<FIrisIADAsyncLoadHandler> Handler;
	FDelegateHandle OnScreenMessagesHandle;
};

} // namespace UE::Net::IADBridge

IMPLEMENT_MODULE(UE::Net::IADBridge::FIrisIADBridgeModule, IrisIADBridge);
