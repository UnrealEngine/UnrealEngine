// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "McpProgress.h"
#include "McpProtocol.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"
#include "Tasks/Task.h"

namespace
{
	/** The progress of the request this thread handles (FMcpProgressScope). */
	thread_local FMcpProgress* CurrentProgress = nullptr;
}

FMcpProgress::FMcpProgress(const TSharedRef<IMcpConnection>& InConnection, const TSharedRef<FJsonValue>& InToken,
	const UE::Tasks::FCancellationToken* InCancellationToken)
	: Connection(InConnection)
	, Token(InToken)
	, CancellationToken(InCancellationToken)
	, LastSentSeconds(FPlatformTime::Seconds())
{
}

void FMcpProgress::Report(double Progress, double Total, TFunctionRef<FString()> MakeMessage)
{
	FScopeLock ScopeLock(&Lock);
	const double NowSeconds = FPlatformTime::Seconds();
	if (bClosed
		|| NowSeconds - LastSentSeconds < IntervalSeconds
		|| (bSentAny && Progress <= LastSentProgress)
		// A cancelled request gets no response, and its client has forgotten its token.
		|| (CancellationToken && CancellationToken->IsCanceled()))
	{
		return;
	}
	const TSharedPtr<IMcpConnection> PinnedConnection = Connection.Pin();
	if (!PinnedConnection.IsValid())
	{
		return;
	}

	TSharedRef<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetField(TEXT("progressToken"), Token);
	Params->SetNumberField(TEXT("progress"), Progress);
	if (Total > 0.0)
	{
		Params->SetNumberField(TEXT("total"), Total);
	}
	const FString Message = MakeMessage();
	if (!Message.IsEmpty())
	{
		Params->SetStringField(TEXT("message"), Message);
	}
	TSharedRef<FJsonObject> Notification = MakeShared<FJsonObject>();
	Notification->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
	Notification->SetStringField(TEXT("method"), TEXT("notifications/progress"));
	Notification->SetObjectField(TEXT("params"), Params);

	// Under the lock, so that once Close returns, a notification written meanwhile goes before the response.
	PinnedConnection->WriteLine(SerializeMessage(Notification));
	// After the write, which blocks while the client leaves stdout's pipe full, so that the next one still waits the interval.
	LastSentSeconds = FPlatformTime::Seconds();
	LastSentProgress = Progress;
	bSentAny = true;
}

void FMcpProgress::Close()
{
	FScopeLock ScopeLock(&Lock);
	bClosed = true;
	Connection.Reset();
	Token.Reset();
	CancellationToken = nullptr;
}

FMcpProgressScope::FMcpProgressScope(FMcpProgress* Progress)
	: Previous(CurrentProgress)
{
	CurrentProgress = Progress;
}

FMcpProgressScope::~FMcpProgressScope()
{
	CurrentProgress = Previous;
}

TSharedPtr<FMcpProgress> FMcpProgressScope::GetCurrent()
{
	return CurrentProgress ? CurrentProgress->AsShared().ToSharedPtr() : TSharedPtr<FMcpProgress>();
}

void FMcpProgressScope::Report(double Progress, double Total, TFunctionRef<FString()> MakeMessage)
{
	if (CurrentProgress)
	{
		CurrentProgress->Report(Progress, Total, MakeMessage);
	}
}

FString FormatProgressBytes(uint64 Bytes)
{
	constexpr uint64 KB = 1024;
	constexpr uint64 MB = 1024 * KB;
	constexpr uint64 GB = 1024 * MB;
	if (Bytes >= GB)
	{
		return FString::Printf(TEXT("%.1f GB"), static_cast<double>(Bytes) / GB);
	}
	return Bytes >= MB
		? FString::Printf(TEXT("%.0f MB"), static_cast<double>(Bytes) / MB)
		: FString::Printf(TEXT("%.0f KB"), static_cast<double>(Bytes) / KB);
}
