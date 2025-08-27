// Copyright Epic Games, Inc. All Rights Reserved.

#include "DebugCommands.h"

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IO/IoChunkId.h"
#include "IO/IoDispatcher.h"
#include "IO/IoStoreOnDemand.h"
#include "Misc/AssertionMacros.h"
#include "OnDemandIoStore.h"
#include "String/Numeric.h"
#include "IasHostGroup.h"

#if !UE_BUILD_SHIPPING

namespace UE::IoStore
{

FOnDemandDebugCommands::FOnDemandDebugCommands(FOnDemandIoStore* InOnDemandIoStore)
	: OnDemandIoStore(InOnDemandIoStore)
{
	check(InOnDemandIoStore != nullptr);

	BindConsoleCommands();
}

FOnDemandDebugCommands::~FOnDemandDebugCommands()
{
	UnbindConsoleCommands();
}

void FOnDemandDebugCommands::BindConsoleCommands()
{
#if !NO_CVARS
	DynamicConsoleCommands.Emplace(
		IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("ias.InvokeHttpFailure"),
			TEXT("Marks the current ias http connections as failed and forcing them  to try to reconnect"),
			FConsoleCommandDelegate::CreateLambda([this]()
				{
					UE_LOG(LogIas, Display, TEXT("User invoked http error via 'ias.InvokeHttpFailure'"));
					FHostGroupManager::Get().DisconnectAll();
				}),
			ECVF_Default)
	);

	DynamicConsoleCommands.Emplace(
		IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("ias.RunRequestTest"),
			TEXT("[optional Number of requests to make] Creates a number of requests for chunks that can be found in that IAS system"),
			FConsoleCommandWithArgsDelegate::CreateRaw(this, &FOnDemandDebugCommands::RunRequestTest),
			ECVF_Default));
#endif // !NO_CVARS
}

void FOnDemandDebugCommands::UnbindConsoleCommands()
{
	for (IConsoleCommand* Cmd : DynamicConsoleCommands)
	{
		IConsoleManager::Get().UnregisterConsoleObject(Cmd);
	}
}

void FOnDemandDebugCommands::RunRequestTest(const TArray<FString>& Args) const
{
	int32 NumToRequest = 1000;

	if (Args.Num() > 1)
	{
		UE_LOG(LogIas, Error, TEXT("Too many args for 'ias.RequestTestCount'"));
		return;
	}
	else if (Args.Num() == 1)
	{
		int32 ArgValue = TCString<TCHAR>::Atoi(*Args[0]);

		if (!UE::String::IsNumericOnlyDigits(Args[0]) || ArgValue <= 0)
		{
			UE_LOG(LogIas, Error, TEXT("Invalid arg for 'ias.RequestTestCount', value must be a postive integer"));
			return;
		}

		NumToRequest = ArgValue;
	}

	UE_LOG(LogIas, Display, TEXT("Running IAS Request Test with %d requests..."), NumToRequest);

	TArray<FIoChunkId> RequestIds = OnDemandIoStore->DebugFindStreamingChunkIds(NumToRequest);

	FIoBatch IoBatch;
	for (const FIoChunkId& Id : RequestIds)
	{
		IoBatch.Read(Id, FIoReadOptions(), IoDispatcherPriority_Medium);
	}

	const double StartTime = FPlatformTime::Seconds();

	IoBatch.IssueWithCallback([StartTime]()
		{
			const double TotalTime = FPlatformTime::Seconds() - StartTime;
			UE_LOG(LogIas, Display, TEXT("IAS Request Test took %.3f(s)"), TotalTime);
		});
}

} // namespace UE::IoStore

#endif // !UE_BUILD_SHIPPING
