// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/StringConv.h"
#include "Containers/StringView.h"
#include "HAL/PlatformTime.h"
#include "IO/Http/Client.h"
#include "IO/IoStoreOnDemand.h"
#include "Logging/StructuredLog.h"
#include "Misc/StringBuilder.h"
#include "Templates/Function.h"

namespace UE::IoStore
{

void LatencyTest(FAnsiStringView InUrl, FStringView InPath, uint32 InTimeOutMs, TArrayView<int32> OutResults)
{
	using namespace HTTP;

	FConnectionPool::FParams PoolParams;
	PoolParams.SetHostFromUrl(InUrl);
	PoolParams.ConnectionCount = 1;
	
	FConnectionPool Pool(PoolParams);

	TAnsiStringBuilder<512> ConnectionDesc;
	Pool.Describe(ConnectionDesc);
	UE_LOGFMT(LogIas, Log, "Testing endpoint {Url}", ConnectionDesc.ToString());

	TAnsiStringBuilder<256> AnsiPath;
	if (!InPath.StartsWith(TEXT('/')))
	{
		AnsiPath << '/';
	}
	AnsiPath << InPath;

	FEventLoop Loop;
	Loop.SetFailTimeout(InTimeOutMs);

	for (int32& Result : OutResults)
	{
		bool Ok = false;

		FRequest Request = Loop.Request("HEAD", AnsiPath, Pool);
		Loop.Send(MoveTemp(Request), [&](const FTicketStatus& Status)
			{
				if (Status.GetId() == FTicketStatus::EId::Error)
				{
					FTicketStatus::FError Error = Status.GetError();
					UE_LOGFMT(LogIas, Warning, "LatencyTest Error: {Url} {ErrorReason} ({ErrorCode})", ConnectionDesc, Error.Reason, Error.Code);
					return;
				}
				else if (Status.GetId() != FTicketStatus::EId::Response)
				{
					return;
				}

				const FResponse& Response = Status.GetResponse();
				Ok = (Response.GetStatus() == EStatusCodeClass::Successful);

				if (Response.GetStatus() == EStatusCodeClass::Successful)
				{
					Ok = true;
				}
				else
				{
					UE_LOGFMT(LogIas, Warning, "LatencyTest Failed: {Url} HTTP response ({ResponseCode})", ConnectionDesc, Response.GetStatusCode());
				}
			});

		uint64 Cycles = FPlatformTime::Cycles64();
		
		while (Loop.Tick(InTimeOutMs) != 0)
		{

		}

		Cycles = FPlatformTime::Cycles64() - Cycles;

		Result = Ok ? int32(Cycles) : -1;
	}

	int64 Freq = int64(1.0 / FPlatformTime::GetSecondsPerCycle64());
	for (int32& Result : OutResults)
	{
		if (Result == -1)
		{
			continue;
		}

		Result = int32((int64(Result) * 1000) / Freq);
	}
}

void LatencyTest(FStringView InUrl, FStringView InPath, uint32 InTimeOutMs, TArrayView<int32> OutResults)
{
	auto AnsiUrl = StringCast<ANSICHAR>(InUrl.GetData(), InUrl.Len());
	LatencyTest(AnsiUrl, InPath, InTimeOutMs, OutResults);
}

} // namespace UE::IoStore
