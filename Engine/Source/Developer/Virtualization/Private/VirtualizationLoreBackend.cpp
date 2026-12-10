// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VirtualizationLoreBackend.h"

#include "Compression/CompressedBuffer.h"
#include "Logging/LogMacros.h"
#include "Misc/CString.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Virtualization/VirtualizationSystem.h"

namespace UE::Virtualization
{

UE_REGISTER_VIRTUALIZATION_BACKEND_FACTORY(FLoreBackend, Lore);

bool ParseLoreBackendEntry(const FString& ConfigEntry, FLoreConnectionSettings& OutSettings, FString& OutError)
{
	// Longer than this and the caller would be better off without the wait.
	constexpr double MaxConnectWaitSeconds = 300.0;

	if (!FParse::Value(*ConfigEntry, TEXT("RemoteUrl="), OutSettings.RemoteUrl) || OutSettings.RemoteUrl.IsEmpty())
	{
		OutError = TEXT("The config entry has no 'RemoteUrl'");
		return false;
	}

	if (!FParse::Value(*ConfigEntry, TEXT("RepositoryName="), OutSettings.RepositoryName) || OutSettings.RepositoryName.IsEmpty())
	{
		OutError = TEXT("The config entry has no 'RepositoryName'");
		return false;
	}

	FParse::Bool(*ConfigEntry, TEXT("Required="), OutSettings.bRequired);
	// Read as text first: Atod turns text that is no number into 0, which is in range.
	FString WaitText;
	bool bWaitIsNumber = true;
	if (FParse::Value(*ConfigEntry, TEXT("ConnectWaitSeconds="), WaitText))
	{
		// IsNumeric alone accepts "." and "+".
		bWaitIsNumber = WaitText.IsNumeric() && WaitText.FindLastCharByPredicate([](TCHAR Char) { return FChar::IsDigit(Char); }) != INDEX_NONE;
		OutSettings.ConnectWaitSeconds = FCString::Atod(*WaitText);
	}
	if (!bWaitIsNumber || !(OutSettings.ConnectWaitSeconds >= 0.0 && OutSettings.ConnectWaitSeconds <= MaxConnectWaitSeconds))
	{
		OutError = FString::Printf(TEXT("'ConnectWaitSeconds' must be a number between 0 and %.0f"), MaxConnectWaitSeconds);
		return false;
	}
	return true;
}

FLoreBackend::FLoreBackend(FStringView ProjectName, FStringView ConfigName, FStringView InDebugName)
	: IVirtualizationBackend(ConfigName, InDebugName, EOperations::Pull)
{
}

void FLoreBackend::SetEnvironmentForTesting(FLoreConnectionEnvironment InEnvironment)
{
	EnvironmentOverride = MoveTemp(InEnvironment);
}

bool FLoreBackend::Initialize(const FString& ConfigEntry)
{
	FLoreConnectionSettings Settings;
	FString Error;
	if (!ParseLoreBackendEntry(ConfigEntry, Settings, Error))
	{
		UE_LOGF(LogVirtualization, Error, "[%ls] %ls", *GetDebugName(), *Error);
		return false;
	}

	UE_LOGF(LogVirtualization, Log, "[%ls] RemoteUrl: '%ls'", *GetDebugName(), *Settings.RemoteUrl);
	UE_LOGF(LogVirtualization, Log, "[%ls] RepositoryName: '%ls'", *GetDebugName(), *Settings.RepositoryName);
	UE_LOGF(LogVirtualization, Log, "[%ls] ConnectWaitSeconds: %.1f", *GetDebugName(), Settings.ConnectWaitSeconds);
	UE_LOGF(LogVirtualization, Log, "[%ls] Required: %ls", *GetDebugName(), Settings.bRequired ? TEXT("true") : TEXT("false"));

	// Loaded only for a process that has a Lore backend. Initialize runs on the game thread, the only place a module
	// may be loaded from; the connect job only checks that it is loaded.
	FModuleManager::Get().LoadModule(TEXT("LoreCore"));

	FLoreConnectionEnvironment Env = EnvironmentOverride.IsSet() ? EnvironmentOverride.GetValue() : FLoreConnectionEnvironment::MakeDefault();
	const bool bInteractive = Env.IsInteractive();
	Connection = MakeUnique<FLoreConnection>(Settings, GetDebugName(), MoveTemp(Env));

	if (bInteractive)
	{
		Connection->Start();
	}

	return true;
}

IVirtualizationBackend::EConnectionStatus FLoreBackend::OnConnect()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FLoreBackend::OnConnect);

	return Connection && Connection->Connect() ? EConnectionStatus::Connected : EConnectionStatus::Error;
}

/** An overloaded store is not a lost connection: the session is kept, so the next call does not reconnect. */
static void ReportCallFailure(FLoreConnection& Connection, const TSharedPtr<ILoreSession>& Session, const FString& Error)
{
	if (Error.StartsWith(LoreOverloadedError))
	{
		Connection.ReportItemFailure(Error);
	}
	else
	{
		Connection.ReportTransportFailure(Session, Error);
	}
}

bool FLoreBackend::PushData(TArrayView<FPushRequest> Requests, EPushFlags Flags)
{
	return false;
}

bool FLoreBackend::PullData(TArrayView<FPullRequest> Requests, EPullFlags Flags, FText& OutErrors)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FLoreBackend::PullData);

	// OnConnect is not called again once it returned Connected, so recovery from a mid-session failure happens here.
	const TSharedPtr<ILoreSession> Session = Connection && Connection->Connect() ? Connection->GetSession() : nullptr;
	if (!Session)
	{
		// The manager shows this in its Retry/Quit dialog, which otherwise gives no reason.
		const FString Reason = Connection ? Connection->GetLastFailureText() : FString();
		if (!Reason.IsEmpty())
		{
			OutErrors = FText::FromString(FString::Printf(TEXT("Lore payload storage is not available: %s"), *Reason));
		}
		return false;
	}

	TArray<FIoHash> Ids;
	Ids.Reserve(Requests.Num());
	for (const FPullRequest& Request : Requests)
	{
		Ids.Add(Request.GetIdentifier());
	}

	TArray<ELoreItemStatus> Status;
	TArray<FSharedBuffer> Data;
	FString Error;
	if (!Session->PullPayloads(Ids, Status, Data, Error))
	{
		for (FPullRequest& Request : Requests)
		{
			Request.SetError();
		}
		OutErrors = FText::FromString(Error);
		ReportCallFailure(*Connection, Session, Error);
		return false;
	}
	if (Status.Contains(ELoreItemStatus::Error))
	{
		Connection->ReportItemFailure(Error);
	}

	for (int32 Index = 0; Index < Requests.Num(); ++Index)
	{
		switch (Status[Index])
		{
		case ELoreItemStatus::Found:
		{
			// Compare the header hash only; decompressing every payload would cost on each load.
			const FCompressedBuffer Payload = FCompressedBuffer::FromCompressed(Data[Index]);
			if (Payload.IsNull() || Payload.GetRawHash() != Requests[Index].GetIdentifier())
			{
				UE_LOGF(LogVirtualization, Warning, "[%ls] Payload '%ls' read from Lore is corrupt or does not match its id", *GetDebugName(),
					*LexToString(Requests[Index].GetIdentifier()));
				Requests[Index].SetError();
			}
			else
			{
				Requests[Index].SetPayload(Payload);
			}
			break;
		}
		case ELoreItemStatus::Error:
			Requests[Index].SetError();
			break;
		case ELoreItemStatus::NotFound:
			break;
		}
	}
	return true;
}

bool FLoreBackend::DoesPayloadExist(const FIoHash& Id)
{
	TArray<bool> Results;
	return DoPayloadsExist(MakeArrayView(&Id, 1), Results) && Results[0];
}

bool FLoreBackend::DoPayloadsExist(TArrayView<const FIoHash> PayloadIds, TArray<bool>& OutResults)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FLoreBackend::DoPayloadsExist);

	// OnConnect is not called again once it returned Connected, so recovery from a mid-session failure happens here.
	const TSharedPtr<ILoreSession> Session = Connection && Connection->Connect() ? Connection->GetSession() : nullptr;
	if (!Session)
	{
		return false;
	}

	TArray<ELoreItemStatus> Status;
	FString Error;
	if (!Session->DoPayloadsExist(PayloadIds, Status, Error))
	{
		ReportCallFailure(*Connection, Session, Error);
		return false;
	}

	// A missing answer is not "does not exist": the batch fails so the caller can try the next backend.
	if (Status.Contains(ELoreItemStatus::Error))
	{
		Connection->ReportItemFailure(Error);
		return false;
	}

	OutResults.Reset(Status.Num());
	for (const ELoreItemStatus Item : Status)
	{
		OutResults.Add(Item == ELoreItemStatus::Found);
	}
	return true;
}

} // namespace UE::Virtualization
