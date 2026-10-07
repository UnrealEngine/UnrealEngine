// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerDeviceTools.h"

#include "Results/CaptureManagerDeviceDownloadAsyncResult.h"

#include "CaptureManagerDeviceSession.h"
#include "Discovery/DiscoveryMessenger.h"
#include "Utils/MetaHumanToolsetNotifier.h"

#include "Async/TaskGraphInterfaces.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "UObject/StrongObjectPtr.h"
#include "Tasks/Task.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogCaptureManagerDeviceTools, Log, All);

#define LOCTEXT_NAMESPACE "CaptureManagerDeviceTools"

namespace UE::CaptureManager::Private::DeviceTools
{

constexpr int32 MinListenSeconds = 1;
constexpr int32 MaxListenSeconds = 10;
constexpr int32 ListTakesConnectTimeoutSeconds = 30;

// Returns an empty string when the endpoint is usable, else a caller-facing reason.
FString ValidateEndpoint(const FCaptureManagerDeviceEndpoint& InEndpoint)
{
	if (InEndpoint.IpAddress.IsEmpty())
	{
		return TEXT("Endpoint.IpAddress is empty. Pass an IPv4 address from DiscoverDevices or ask the user for the device's address.");
	}

	FIPv4Address Parsed;
	if (!FIPv4Address::Parse(InEndpoint.IpAddress, Parsed))
	{
		return FString::Printf(TEXT("Endpoint.IpAddress '%s' is not an IPv4 address such as 192.168.1.40. Pass the address from DiscoverDevices."), *InEndpoint.IpAddress);
	}

	if (InEndpoint.Port <= 0 || InEndpoint.Port > 65535)
	{
		return FString::Printf(TEXT("Endpoint.Port %d is outside 1..65535. Pass the Port from DiscoverDevices, or omit it to use 14785."), InEndpoint.Port);
	}

	return FString();
}

// Maps a failed Connect to the tool error family. Every lower-layer code is handled so no reason is dropped.
ECaptureManagerDeviceToolError MapConnectError(ECaptureManagerDeviceError InError)
{
	switch (InError)
	{
		case ECaptureManagerDeviceError::InvalidArgument:
			return ECaptureManagerDeviceToolError::InvalidArgument;
		case ECaptureManagerDeviceError::ConnectionTimeout:
			return ECaptureManagerDeviceToolError::ConnectionTimeout;
		case ECaptureManagerDeviceError::Disconnected:
			return ECaptureManagerDeviceToolError::Disconnected;
		case ECaptureManagerDeviceError::NoError:
		case ECaptureManagerDeviceError::Unknown:
		case ECaptureManagerDeviceError::Canceled:
		case ECaptureManagerDeviceError::ProtocolError:
		case ECaptureManagerDeviceError::TakeNotFound:
		case ECaptureManagerDeviceError::DownloadFailed:
		default:
			return ECaptureManagerDeviceToolError::ConnectionFailed;
	}
}

FString DeviceErrorName(ECaptureManagerDeviceError InError)
{
	return StaticEnum<ECaptureManagerDeviceError>()->GetNameStringByValue(static_cast<int64>(InError));
}

FString MakeConnectErrorMessage(const FCaptureManagerDeviceEndpoint& InEndpoint, ECaptureManagerDeviceToolError InMapped, ECaptureManagerDeviceError InRaw, const FText& InRawMessage)
{
	const FString Where = FString::Printf(TEXT("%s:%d"), *InEndpoint.IpAddress, InEndpoint.Port);

	switch (InMapped)
	{
		case ECaptureManagerDeviceToolError::InvalidArgument:
			return FString::Printf(TEXT("The device rejected endpoint %s: %s. Fix Endpoint.IpAddress or Endpoint.Port."), *Where, *InRawMessage.ToString());
		case ECaptureManagerDeviceToolError::ConnectionTimeout:
			return FString::Printf(TEXT("Timed out connecting to %s. Check the device is on, on the same network, and its capture app is open, then retry."), *Where);
		default:
			return FString::Printf(TEXT("Could not connect to %s (%s: %s). Check the device is on, on the same network, and its capture app is open, then retry."),
				*Where, *DeviceErrorName(InRaw), *InRawMessage.ToString());
	}
}

// Empty when the name is safe to use as a single folder under InRoot, else a caller-facing reason.
FString ValidateTakeName(const FString& InTakeName, const FString& InRoot)
{
	if (InTakeName.IsEmpty() || InTakeName == TEXT(".") || InTakeName == TEXT(".."))
	{
		return FString::Printf(TEXT("Take name '%s' is not a usable folder name. Use a TakeName from ListDeviceTakes."), *InTakeName);
	}

	for (const TCHAR Char : InTakeName)
	{
		if (Char == TEXT('/') || Char == TEXT('\\') || Char == TEXT(':') || Char == TCHAR(0))
		{
			return FString::Printf(TEXT("Take name '%s' contains a path separator, ':' or NUL and cannot be written safely. Use a TakeName from ListDeviceTakes; if the device reports it this way, tell the user."), *InTakeName);
		}
	}

	FString Destination = FPaths::Combine(InRoot, InTakeName);
	FPaths::CollapseRelativeDirectories(Destination);
	if (!FPaths::IsUnderDirectory(Destination, InRoot) || FPaths::IsSamePath(Destination, InRoot))
	{
		return FString::Printf(TEXT("Take name '%s' resolves outside DownloadRootDirectory. Use a TakeName from ListDeviceTakes."), *InTakeName);
	}

	return FString();
}

void MarkRemainingAborted(TArray<FCaptureManagerTakeDownloadResult>& InOutResults, const TArray<int32>& InPending, int32 InFirstPending, ECaptureManagerDeviceToolError InCode)
{
	for (int32 PendingIndex = InFirstPending; PendingIndex < InPending.Num(); ++PendingIndex)
	{
		FCaptureManagerTakeDownloadResult& Take = InOutResults[InPending[PendingIndex]];
		Take.Status = ECaptureManagerTakeDownloadStatus::Aborted;
		Take.ErrorCode = InCode;
		Take.ErrorMessage.Reset();
	}
}

void Finalize(FCaptureManagerBatchDownloadTakesResult& InOutBatch)
{
	for (const FCaptureManagerTakeDownloadResult& Take : InOutBatch.TakeResults)
	{
		switch (Take.Status)
		{
			case ECaptureManagerTakeDownloadStatus::Succeeded:
				++InOutBatch.SucceededCount;
				break;
			case ECaptureManagerTakeDownloadStatus::SkippedExisting:
				++InOutBatch.SkippedExistingCount;
				break;
			case ECaptureManagerTakeDownloadStatus::Failed:
				++InOutBatch.FailedCount;
				break;
			case ECaptureManagerTakeDownloadStatus::Aborted:
				++InOutBatch.AbortedCount;
				break;
		}
	}

	if (InOutBatch.ErrorCode == ECaptureManagerDeviceToolError::NoError && (InOutBatch.FailedCount > 0 || InOutBatch.AbortedCount > 0))
	{
		InOutBatch.ErrorCode = ECaptureManagerDeviceToolError::PartialFailure;
		InOutBatch.ErrorMessage = FString::Printf(TEXT("%d of %d takes failed. See each take's ErrorCode and ErrorMessage."),
			InOutBatch.FailedCount + InOutBatch.AbortedCount, InOutBatch.TakeResults.Num());
	}
}

// No take was attempted, so TakeResults stays empty and InvalidArgument at batch level always means a rejected request.
void RejectDownloadRequest(UCaptureManagerDeviceDownloadAsyncResult& InResult, FString&& InMessage)
{
	FCaptureManagerBatchDownloadTakesResult Rejected;
	Rejected.ErrorCode = ECaptureManagerDeviceToolError::InvalidArgument;
	Rejected.ErrorMessage = MoveTemp(InMessage);
	InResult.SetValue(MoveTemp(Rejected));
}

// Response collection shared with the discovery dispatch thread. Heap-owned so a late handler call can never
// reach a destroyed stack frame, even though FDiscoveryMessenger::Stop now joins that thread before returning.
struct FDiscoveryCollector
{
	FCriticalSection Mutex;
	TArray<FCaptureManagerDiscoveredDevice> Devices;
	bool bClosed = false;
};

// Everything the download worker needs, owned by the worker and handed back to the game thread at the end.
struct FDownloadJob
{
	FCaptureManagerBatchDownloadRequest Request;
	FString Root;
	FCaptureManagerBatchDownloadTakesResult Batch;
	TArray<int32> Pending;
	TStrongObjectPtr<UCaptureManagerDeviceSession> Session;
	TStrongObjectPtr<UCaptureManagerDeviceDownloadAsyncResult> Result;
	TSharedPtr<FMetaHumanToolsetNotifier> Notifier;

	// Toast Cancel button (game thread) and worker share these.
	FCriticalSection CancelMutex;
	FString DownloadingTakeName;
	std::atomic<bool> bCancelRequested = false;
};

void SetDownloadingTakeName(FDownloadJob& Job, const FString& InTakeName)
{
	FScopeLock Lock(&Job.CancelMutex);
	Job.DownloadingTakeName = InTakeName;
}

void RunDownloadOnWorker(FDownloadJob& Job)
{
	FCaptureManagerBatchDownloadTakesResult& Batch = Job.Batch;
	TArray<FCaptureManagerTakeDownloadResult>& Takes = Batch.TakeResults;
	IFileManager& FileManager = IFileManager::Get();

	// Fast path, an optimisation only: the publish step below is what actually protects existing folders.
	TArray<int32> ToDownload;
	for (const int32 TakeIndex : Job.Pending)
	{
		const FString Destination = FPaths::Combine(Job.Root, Takes[TakeIndex].TakeName);
		if (FileManager.DirectoryExists(*Destination))
		{
			Takes[TakeIndex].Status = ECaptureManagerTakeDownloadStatus::SkippedExisting;
			Takes[TakeIndex].LocalTakeDirectory = Destination;
		}
		else
		{
			ToDownload.Add(TakeIndex);
		}
	}

	if (ToDownload.IsEmpty())
	{
		return;
	}

	if (!FileManager.MakeDirectory(*Job.Root, true))
	{
		const FString Message = FString::Printf(TEXT("Could not create DownloadRootDirectory '%s'. Check the path is writable, or ask the user for another folder."), *Job.Root);
		for (const int32 TakeIndex : ToDownload)
		{
			Takes[TakeIndex].Status = ECaptureManagerTakeDownloadStatus::Failed;
			Takes[TakeIndex].ErrorCode = ECaptureManagerDeviceToolError::DownloadFailed;
			Takes[TakeIndex].ErrorMessage = Message;
		}
		return;
	}

	UCaptureManagerDeviceSession* Session = Job.Session.Get();

	ECaptureManagerDeviceError ConnectError = ECaptureManagerDeviceError::NoError;
	FText ConnectMessage;
	const bool bConnected = Session->Connect(Job.Request.Endpoint.IpAddress, Job.Request.Endpoint.Port, Job.Request.ConnectionTimeoutSeconds, ConnectError, ConnectMessage);

	// Connect registers the session with its module only on success; Disconnect is also safe after a failed Connect.
	ON_SCOPE_EXIT
	{
		Session->Disconnect();
	};

	if (!bConnected)
	{
		const ECaptureManagerDeviceToolError Mapped = MapConnectError(ConnectError);
		Batch.ErrorCode = Mapped == ECaptureManagerDeviceToolError::ConnectionTimeout ? ECaptureManagerDeviceToolError::ConnectionTimeout : ECaptureManagerDeviceToolError::ConnectionFailed;
		Batch.ErrorMessage = MakeConnectErrorMessage(Job.Request.Endpoint, Batch.ErrorCode, ConnectError, ConnectMessage);
		MarkRemainingAborted(Takes, ToDownload, 0, Batch.ErrorCode);
		return;
	}

	// Private staging root. DownloadTake deletes <Root>/<TakeName> before writing, so it must only ever see this
	// folder, which is new and owned by this call.
	const FString StagingRoot = FPaths::Combine(Job.Root, FString::Printf(TEXT(".cmdownload-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	ON_SCOPE_EXIT
	{
		if (FileManager.DirectoryExists(*StagingRoot) && !FileManager.DeleteDirectory(*StagingRoot, false, true))
		{
			UE_LOGF(LogCaptureManagerDeviceTools, Warning, "Could not delete download staging folder '%ls'", *StagingRoot);
		}
	};

	if (!FileManager.MakeDirectory(*StagingRoot, true))
	{
		const FString Message = FString::Printf(TEXT("Could not create a staging folder under '%s'. Check the folder is writable, then retry."), *Job.Root);
		for (const int32 TakeIndex : ToDownload)
		{
			Takes[TakeIndex].Status = ECaptureManagerTakeDownloadStatus::Failed;
			Takes[TakeIndex].ErrorCode = ECaptureManagerDeviceToolError::DownloadFailed;
			Takes[TakeIndex].ErrorMessage = Message;
		}
		return;
	}

	TSharedRef<FMetaHumanToolsetNotifier> Notifier = Job.Notifier.ToSharedRef();
	Notifier->SetTotal(100.f);

	// DownloadTake posts progress to the core ticker and a report can land after it returns, i.e. during the next
	// take. Tag reports with their take so a late one cannot overwrite the next take's progress.
	TSharedRef<std::atomic<int32>> ActiveTake = MakeShared<std::atomic<int32>>(INDEX_NONE);

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	const int32 NumToDownload = ToDownload.Num();

	for (int32 Ordinal = 0; Ordinal < NumToDownload; ++Ordinal)
	{
		FCaptureManagerTakeDownloadResult& Take = Takes[ToDownload[Ordinal]];
		const FString Destination = FPaths::Combine(Job.Root, Take.TakeName);

		if (Job.bCancelRequested)
		{
			Batch.ErrorCode = ECaptureManagerDeviceToolError::Canceled;
			Batch.ErrorMessage = TEXT("The user canceled the download in the editor. Do not retry unless the user asks.");
			MarkRemainingAborted(Takes, ToDownload, Ordinal, Batch.ErrorCode);
			break;
		}

		if (!Session->IsConnected())
		{
			Batch.ErrorCode = ECaptureManagerDeviceToolError::Disconnected;
			Batch.ErrorMessage = TEXT("The device disconnected. Check the device is on and reachable, then retry the same request.");
			MarkRemainingAborted(Takes, ToDownload, Ordinal, Batch.ErrorCode);
			break;
		}

		if (FileManager.DirectoryExists(*Destination))
		{
			Take.Status = ECaptureManagerTakeDownloadStatus::SkippedExisting;
			Take.LocalTakeDirectory = Destination;
			continue;
		}

		ActiveTake->store(Ordinal);
		Notifier->UpdateProgress(0.f);
		Notifier->SetTitle(NumToDownload > 1
			? FText::Format(LOCTEXT("TakeTitleOfN", "{0} ({1}/{2})"), FText::FromString(Take.TakeName), FText::AsNumber(Ordinal + 1), FText::AsNumber(NumToDownload))
			: FText::FromString(Take.TakeName));

		UCaptureManagerDeviceSession::FOnDownloadProgress OnProgress =
			[Notifier, ActiveTake, Ordinal](float InProgress)
			{
				if (ActiveTake->load() == Ordinal)
				{
					Notifier->UpdateProgress(InProgress * 100.f);
				}
			};

		FString StagedTakeDirectory;
		ECaptureManagerDeviceError DownloadError = ECaptureManagerDeviceError::NoError;
		FText DownloadMessage;
		SetDownloadingTakeName(Job, Take.TakeName);
		const bool bDownloaded = Session->DownloadTake(Take.TakeName, StagingRoot, StagedTakeDirectory, DownloadError, DownloadMessage, MoveTemp(OnProgress));
		SetDownloadingTakeName(Job, FString());

		if (!bDownloaded)
		{
			const bool bLostConnection = DownloadError == ECaptureManagerDeviceError::Disconnected || !Session->IsConnected();
			if (bLostConnection)
			{
				Batch.ErrorCode = ECaptureManagerDeviceToolError::Disconnected;
				Batch.ErrorMessage = TEXT("The device disconnected. Check the device is on and reachable, then retry the same request.");
				MarkRemainingAborted(Takes, ToDownload, Ordinal, Batch.ErrorCode);
				break;
			}

			if (DownloadError == ECaptureManagerDeviceError::Canceled)
			{
				Batch.ErrorCode = ECaptureManagerDeviceToolError::Canceled;
				Batch.ErrorMessage = Job.bCancelRequested
					? FString::Printf(TEXT("The user canceled the download of '%s' in the editor. Do not retry unless the user asks."), *Take.TakeName)
					: FString::Printf(TEXT("The download of '%s' was canceled (%s). Do not retry unless the user asks."), *Take.TakeName, *DownloadMessage.ToString());
				MarkRemainingAborted(Takes, ToDownload, Ordinal, Batch.ErrorCode);
				break;
			}

			Take.Status = ECaptureManagerTakeDownloadStatus::Failed;
			switch (DownloadError)
			{
				case ECaptureManagerDeviceError::TakeNotFound:
					Take.ErrorCode = ECaptureManagerDeviceToolError::TakeNotFound;
					Take.ErrorMessage = FString::Printf(TEXT("Take '%s' is not on the device (%s). Re-run ListDeviceTakes and use a listed TakeName."), *Take.TakeName, *DownloadMessage.ToString());
					break;
				case ECaptureManagerDeviceError::InvalidArgument:
					Take.ErrorCode = ECaptureManagerDeviceToolError::InvalidArgument;
					Take.ErrorMessage = FString::Printf(TEXT("Take '%s' could not be downloaded as named (%s). Check the name is unique in this request and is not being downloaded by another call."), *Take.TakeName, *DownloadMessage.ToString());
					break;
				case ECaptureManagerDeviceError::DownloadFailed:
				case ECaptureManagerDeviceError::ProtocolError:
				case ECaptureManagerDeviceError::ConnectionTimeout:
				case ECaptureManagerDeviceError::Unknown:
				case ECaptureManagerDeviceError::NoError:
				default:
					Take.ErrorCode = ECaptureManagerDeviceToolError::DownloadFailed;
					Take.ErrorMessage = FString::Printf(TEXT("Download of take '%s' failed (%s: %s). Retry once; if it fails again, report it to the user."),
						*Take.TakeName, *DeviceErrorName(DownloadError), *DownloadMessage.ToString());
					break;
			}
			continue;
		}

		if (PlatformFile.MoveFile(*Destination, *StagedTakeDirectory))
		{
			Take.Status = ECaptureManagerTakeDownloadStatus::Succeeded;
			Take.LocalTakeDirectory = Destination;
			continue;
		}

		FileManager.DeleteDirectory(*StagedTakeDirectory, false, true);

		Take.Status = ECaptureManagerTakeDownloadStatus::Failed;
		Take.ErrorCode = ECaptureManagerDeviceToolError::DownloadFailed;
		Take.ErrorMessage = FString::Printf(TEXT("Take '%s' downloaded but could not be moved to '%s'. Check the folder is writable and not open in another program, then retry."), *Take.TakeName, *Destination);
	}

	ActiveTake->store(INDEX_NONE);
}

// Blocks for the whole listen period; must not run on the game thread.
FCaptureManagerDiscoverDevicesResult RunDiscoveryOnWorker(int32 ListenTimeoutSeconds, int32 MaxResults)
{
	FCaptureManagerDiscoverDevicesResult Result;

	const int32 ListenSeconds = FMath::Clamp(ListenTimeoutSeconds, MinListenSeconds, MaxListenSeconds);
	const int32 Limit = FMath::Max(MaxResults, 0);

	TSharedRef<FDiscoveryCollector> Collector = MakeShared<FDiscoveryCollector>();
	TUniquePtr<FDiscoveryMessenger> Messenger = MakeUnique<FDiscoveryMessenger>();

	Messenger->SetResponseHandler(FDiscoveryMessenger::FOnResponseArrived::CreateLambda(
		[Collector](FString InServerIp, FDiscoveryResponse InResponse)
		{
			FScopeLock Lock(&Collector->Mutex);
			if (Collector->bClosed)
			{
				return;
			}

			const int32 Port = static_cast<int32>(InResponse.GetControlPort());
			const bool bKnown = Collector->Devices.ContainsByPredicate(
				[&InServerIp, Port](const FCaptureManagerDiscoveredDevice& InDevice)
				{
					return InDevice.IpAddress == InServerIp && InDevice.Port == Port;
				});

			if (!bKnown)
			{
				FCaptureManagerDiscoveredDevice& Device = Collector->Devices.AddDefaulted_GetRef();
				Device.DeviceName = InResponse.GetServerName();
				Device.IpAddress = MoveTemp(InServerIp);
				Device.Port = Port;
			}
		}));

	TProtocolResult<void> StartResult = Messenger->Start();
	if (StartResult.HasError())
	{
		Result.ErrorCode = ECaptureManagerDeviceToolError::ConnectionFailed;
		Result.ErrorMessage = FString::Printf(TEXT("Could not start listening for devices (%s). Check a network adapter is connected and UDP port 27838 is not blocked, then retry, or ask the user for the device's IP address."),
			*StartResult.GetError().GetMessage());
		return Result;
	}

	// Discovery is UDP multicast: send once at the start and once halfway, so a single lost datagram does not
	// hide a device. Replies are de-duplicated above.
	TProtocolResult<void> SendResult = Messenger->SendRequest();
	if (SendResult.HasError())
	{
		UE_LOGF(LogCaptureManagerDeviceTools, Warning, "Discovery request failed: %ls", *SendResult.GetError().GetMessage());
	}

	const double HalfListen = ListenSeconds * 0.5;
	FPlatformProcess::Sleep(static_cast<float>(HalfListen));

	SendResult = Messenger->SendRequest();
	if (SendResult.HasError())
	{
		UE_LOGF(LogCaptureManagerDeviceTools, Warning, "Discovery request failed: %ls", *SendResult.GetError().GetMessage());
	}

	FPlatformProcess::Sleep(static_cast<float>(ListenSeconds - HalfListen));

	// Stop joins the receive thread and then the dispatch thread, so no handler call is running or pending after it.
	Messenger->Stop();

	TArray<FCaptureManagerDiscoveredDevice> Devices;
	{
		FScopeLock Lock(&Collector->Mutex);
		Collector->bClosed = true;
		Devices = MoveTemp(Collector->Devices);
	}

	Messenger.Reset();

	Result.TotalFound = Devices.Num();
	if (Limit > 0 && Devices.Num() > Limit)
	{
		Devices.SetNum(Limit);
	}
	Result.Devices = MoveTemp(Devices);
	Result.bTruncated = Result.TotalFound > Result.Devices.Num();

	return Result;
}

// Blocks on Connect, FetchTakes and Disconnect; must not run on the game thread. The endpoint is already validated.
FCaptureManagerListDeviceTakesResult RunListTakesOnWorker(UCaptureManagerDeviceSession* Session, const FCaptureManagerDeviceEndpoint& Endpoint, int32 MaxResults, int32 Offset)
{
	FCaptureManagerListDeviceTakesResult Result;

	const int32 SafeOffset = FMath::Max(Offset, 0);
	const int32 Limit = FMath::Max(MaxResults, 0);

	ECaptureManagerDeviceError ConnectError = ECaptureManagerDeviceError::NoError;
	FText ConnectMessage;
	if (!Session->Connect(Endpoint.IpAddress, Endpoint.Port, ListTakesConnectTimeoutSeconds, ConnectError, ConnectMessage))
	{
		Result.ErrorCode = MapConnectError(ConnectError);
		Result.ErrorMessage = MakeConnectErrorMessage(Endpoint, Result.ErrorCode, ConnectError, ConnectMessage);
		return Result;
	}

	ON_SCOPE_EXIT
	{
		Session->Disconnect();
	};

	TArray<FCaptureManagerDeviceTakeInfo> DeviceTakes;
	ECaptureManagerDeviceError FetchError = ECaptureManagerDeviceError::NoError;
	FText FetchMessage;
	if (!Session->FetchTakes(DeviceTakes, FetchError, FetchMessage))
	{
		if (FetchError == ECaptureManagerDeviceError::Disconnected)
		{
			Result.ErrorCode = ECaptureManagerDeviceToolError::Disconnected;
			Result.ErrorMessage = TEXT("The device disconnected while listing takes. Check the device is on and reachable, then retry.");
		}
		else
		{
			Result.ErrorCode = ECaptureManagerDeviceToolError::ConnectionFailed;
			Result.ErrorMessage = FString::Printf(TEXT("The device did not return its take list (%s: %s). Retry; if it fails again, ask the user to restart the capture app."),
				*DeviceErrorName(FetchError), *FetchMessage.ToString());
		}
		return Result;
	}

	Result.TotalTakesOnDevice = DeviceTakes.Num();

	// No stable remote ordering is established here, so sort before paging to keep Offset repeatable. Case-sensitive
	// because FString::operator< ignores case and names differing only by case would otherwise tie. If the device
	// contains exact-duplicate TakeNames, their relative order is not distinguished by name.
	DeviceTakes.Sort([](const FCaptureManagerDeviceTakeInfo& A, const FCaptureManagerDeviceTakeInfo& B)
	{
		return A.TakeName.Compare(B.TakeName, ESearchCase::CaseSensitive) < 0;
	});

	const int32 StartIndex = FMath::Min(SafeOffset, Result.TotalTakesOnDevice);
	const int32 Available = Result.TotalTakesOnDevice - StartIndex;
	const int32 NumToReturn = Limit > 0 ? FMath::Min(Limit, Available) : Available;

	Result.Takes.Reserve(NumToReturn);

	for (int32 Index = 0; Index < NumToReturn; ++Index)
	{
		const FCaptureManagerDeviceTakeInfo& Info = DeviceTakes[StartIndex + Index];
		FCaptureManagerDeviceTakeMetadata& Take = Result.Takes.AddDefaulted_GetRef();
		Take.TakeName = Info.TakeName;
		Take.Slate = Info.Slate;
		Take.TakeNumber = Info.TakeNumber;
		// FetchTakes leaves DateTime default-constructed (zero ticks) when the device time does not parse.
		Take.RecordedTimestamp = Info.DateTime.GetTicks() != 0 ? Info.DateTime.ToIso8601() : FString();
		Take.TotalSizeBytes = Info.TotalSizeBytes;
	}

	Result.bTruncated = NumToReturn < Available;
	return Result;
}

} // namespace UE::CaptureManager::Private::DeviceTools

UCaptureManagerDeviceDiscoverAsyncResult* UCaptureManagerDeviceTools::DiscoverDevices(int32 ListenTimeoutSeconds, int32 MaxResults)
{
	using namespace UE::CaptureManager::Private::DeviceTools;

	UCaptureManagerDeviceDiscoverAsyncResult* Result = NewObject<UCaptureManagerDeviceDiscoverAsyncResult>();

	// Keeps the result alive while the worker runs; released on the game thread after completion.
	TSharedRef<TStrongObjectPtr<UCaptureManagerDeviceDiscoverAsyncResult>> Pending = MakeShared<TStrongObjectPtr<UCaptureManagerDeviceDiscoverAsyncResult>>(Result);

	UE::Tasks::TTask<FCaptureManagerDiscoverDevicesResult> Task = 
		UE::Tasks::Launch(UE_SOURCE_LOCATION, [ListenTimeoutSeconds, MaxResults]() -> FCaptureManagerDiscoverDevicesResult
	{
		return RunDiscoveryOnWorker(ListenTimeoutSeconds, MaxResults);
	}, UE::Tasks::ETaskPriority::BackgroundNormal);

	UE::Tasks::Launch(UE_SOURCE_LOCATION, [Task, Pending]() mutable
	{
		FCaptureManagerDiscoverDevicesResult Outcome = MoveTemp(Task.GetResult());

		(*Pending)->SetValue(MoveTemp(Outcome));
		Pending->Reset();
	}, Task, UE::Tasks::ETaskPriority::Normal, UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);

	return Result;
}

UCaptureManagerDeviceListTakesAsyncResult* UCaptureManagerDeviceTools::ListDeviceTakes(const FCaptureManagerDeviceEndpoint& Endpoint, int32 MaxResults, int32 Offset)
{
	using namespace UE::CaptureManager::Private::DeviceTools;

	UCaptureManagerDeviceListTakesAsyncResult* Result = NewObject<UCaptureManagerDeviceListTakesAsyncResult>();

	const FString EndpointError = ValidateEndpoint(Endpoint);
	if (!EndpointError.IsEmpty())
	{
		FCaptureManagerListDeviceTakesResult Invalid;
		Invalid.ErrorCode = ECaptureManagerDeviceToolError::InvalidArgument;
		Invalid.ErrorMessage = EndpointError;
		Result->SetValue(MoveTemp(Invalid));
		return Result;
	}

	// Both UObjects are created here, on the game thread, and released there after completion.
	struct FListJob
	{
		TStrongObjectPtr<UCaptureManagerDeviceListTakesAsyncResult> Result;
		TStrongObjectPtr<UCaptureManagerDeviceSession> Session;
		FCaptureManagerListDeviceTakesResult Outcome;
	};

	TSharedRef<FListJob> Job = MakeShared<FListJob>();
	Job->Result.Reset(Result);
	Job->Session.Reset(NewObject<UCaptureManagerDeviceSession>());

	UE::Tasks::FTask Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Job, Endpoint, MaxResults, Offset]()
	{
		Job->Outcome = RunListTakesOnWorker(Job->Session.Get(), Endpoint, MaxResults, Offset);
	}, UE::Tasks::ETaskPriority::BackgroundNormal);

	UE::Tasks::Launch(UE_SOURCE_LOCATION, [Job]()
	{
		Job->Result->SetValue(MoveTemp(Job->Outcome));
		Job->Result.Reset();
		Job->Session.Reset();
	}, Task, UE::Tasks::ETaskPriority::Normal, UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);

	return Result;
}

UCaptureManagerDeviceDownloadAsyncResult* UCaptureManagerDeviceTools::DownloadDeviceTakes(const FCaptureManagerBatchDownloadRequest& Request)
{
	using namespace UE::CaptureManager::Private::DeviceTools;

	UCaptureManagerDeviceDownloadAsyncResult* Result = NewObject<UCaptureManagerDeviceDownloadAsyncResult>();

	// Request-level caller errors resolve before any connection or toast.
	const FString EndpointError = ValidateEndpoint(Request.Endpoint);
	if (!EndpointError.IsEmpty())
	{
		RejectDownloadRequest(*Result, CopyTemp(EndpointError));
		return Result;
	}

	if (Request.TakeNames.IsEmpty())
	{
		RejectDownloadRequest(*Result, TEXT("TakeNames is empty. Pass one or more TakeName values from ListDeviceTakes."));
		return Result;
	}

	if (Request.DownloadRootDirectory.IsEmpty() || FPaths::IsRelative(Request.DownloadRootDirectory))
	{
		RejectDownloadRequest(*Result, FString::Printf(TEXT("DownloadRootDirectory '%s' is not an absolute path. Pass an absolute local folder, or ask the user where to save the takes."), *Request.DownloadRootDirectory));
		return Result;
	}

	if (Request.ConnectionTimeoutSeconds <= 0)
	{
		RejectDownloadRequest(*Result, FString::Printf(TEXT("ConnectionTimeoutSeconds %d must be positive. Omit it to use 30."), Request.ConnectionTimeoutSeconds));
		return Result;
	}

	FString Root = Request.DownloadRootDirectory;
	FPaths::NormalizeDirectoryName(Root);
	FPaths::CollapseRelativeDirectories(Root);

	TSharedRef<FDownloadJob> Job = MakeShared<FDownloadJob>();
	Job->Request = Request;
	Job->Root = Root;

	// Validate names and dedupe (case-insensitive, first wins) before connecting.
	TSet<FString> SeenLower;
	Job->Batch.TakeResults.Reserve(Request.TakeNames.Num());
	for (int32 Index = 0; Index < Request.TakeNames.Num(); ++Index)
	{
		const FString& TakeName = Request.TakeNames[Index];
		FCaptureManagerTakeDownloadResult& Take = Job->Batch.TakeResults.AddDefaulted_GetRef();
		Take.TakeName = TakeName;

		const FString NameError = ValidateTakeName(TakeName, Root);
		if (!NameError.IsEmpty())
		{
			Take.Status = ECaptureManagerTakeDownloadStatus::Failed;
			Take.ErrorCode = ECaptureManagerDeviceToolError::InvalidArgument;
			Take.ErrorMessage = NameError;
			continue;
		}

		bool bAlreadySeen = false;
		SeenLower.Add(TakeName.ToLower(), &bAlreadySeen);
		if (bAlreadySeen)
		{
			Take.Status = ECaptureManagerTakeDownloadStatus::Failed;
			Take.ErrorCode = ECaptureManagerDeviceToolError::InvalidArgument;
			Take.ErrorMessage = FString::Printf(TEXT("Take name '%s' repeats an earlier name in TakeNames (names differing only by case are duplicates). The earlier entry is downloaded; remove the repeat."), *TakeName);
			continue;
		}

		Job->Pending.Add(Index);
	}

	// Notifier and session are created here, on the game thread, as both require.
	FMetaHumanToolsetNotifier::FFormatConfig FormatConfig;
	FormatConfig.StartingSubText = LOCTEXT("DownloadStarting", "Connecting...");
	FormatConfig.ProgressRatioFormat = LOCTEXT("DownloadProgress", "Progress {0}%");
	FormatConfig.ProgressFormat = LOCTEXT("DownloadProgressNoTotal", "Progress {0}%");

	// Runs on the game thread, where the job's session is also released, so the session is valid while the job is.
	FMetaHumanToolsetNotifier::FButtonInfo CancelButton;
	CancelButton.Text = LOCTEXT("DownloadCancel", "Cancel");
	CancelButton.Delegate = FSimpleDelegate::CreateLambda([WeakJob = TWeakPtr<FDownloadJob>(Job)]()
	{
		TSharedPtr<FDownloadJob> PinnedJob = WeakJob.Pin();
		if (!PinnedJob || !PinnedJob->Session)
		{
			return;
		}

		PinnedJob->bCancelRequested = true;

		FString TakeName;
		{
			FScopeLock Lock(&PinnedJob->CancelMutex);
			TakeName = PinnedJob->DownloadingTakeName;
		}

		FText CancelMessage;
		if (!TakeName.IsEmpty() && !PinnedJob->Session->CancelDownload(TakeName, CancelMessage))
		{
			UE_LOGF(LogCaptureManagerDeviceTools, Log, "Cancel of take '%ls' not applied: %ls", *TakeName, *CancelMessage.ToString());
		}
	});

	TSharedRef<FMetaHumanToolsetNotifier> Notifier = FMetaHumanToolsetNotifier::Attach(LOCTEXT("DownloadTitle", "Downloading takes"), MoveTemp(CancelButton), FormatConfig);

	Job->Notifier = Notifier;
	Job->Session.Reset(NewObject<UCaptureManagerDeviceSession>());
	Job->Result.Reset(Result);

	UE::Tasks::FTask Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Job]()
	{
		RunDownloadOnWorker(*Job);
		Finalize(Job->Batch);

		const bool bAllGood = Job->Batch.ErrorCode == ECaptureManagerDeviceToolError::NoError;
		const FText Summary = FText::Format(
			LOCTEXT("DownloadSummary", "{0} downloaded, {1} already present, {2} failed, {3} aborted"),
			FText::AsNumber(Job->Batch.SucceededCount), FText::AsNumber(Job->Batch.SkippedExistingCount),
			FText::AsNumber(Job->Batch.FailedCount), FText::AsNumber(Job->Batch.AbortedCount));
		if (bAllGood)
		{
			Job->Notifier->FinishSuccess(Summary);
		}
		else
		{
			Job->Notifier->FinishFailure(Summary);
		}
					  
	}, UE::Tasks::ETaskPriority::BackgroundNormal);

	UE::Tasks::Launch(UE_SOURCE_LOCATION, [Job]()
	{
		Job->Result->SetValue(MoveTemp(Job->Batch));
		Job->Result.Reset();
		Job->Session.Reset();
		Job->Notifier.Reset();
	}, Task, UE::Tasks::ETaskPriority::Normal, UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri);

	return Result;
}

#undef LOCTEXT_NAMESPACE
