// Copyright Epic Games, Inc. All Rights Reserved.

#include "ULiveLinkHubCaptureDevice.h"

#include "CaptureSourceFrameworkModule.h"

#include "Capabilities/IngestCapability.h"

#define LOCTEXT_NAMESPACE "LiveLinkHubScriptedIngest"

static const FText NoSessionText = LOCTEXT("NoSession", "No session");
static const FText StartTimedOutText = LOCTEXT("StartTimedOut", "Timed out waiting for device to start");
static const FText InvalidTakeSessionIdText = LOCTEXT("InvalidTakeSessionId", "Session ID for this take is incorrect, you can not refer to a take from previous device session");
static const FText IngestNotSupportedText = LOCTEXT("IngestNotSupported", "Device does not support ingest");

static const FText FailedToCreateCaptureSourceFormatText = LOCTEXT("FailedToCreateCaptureSourceFormat", "Failed to create capture source: {0}");
static const FText ImportFailedFormatText = LOCTEXT("ImportFailedFormat", "Import failed: {0}");

struct ULiveLinkHubCaptureDevice::FImpl
{
	struct FSession
	{
		explicit FSession(UE::CaptureManager::FCaptureSourceId InCaptureSourceId);

		// This session ID is used to verify that any take objects we have returned to the user still belong to the 
		// current start/stop session. This should prevent issues where take IDs have changed after a start/stop call 
		// on the device. As an example consider an archive capture source, it may register takes in a different order
		// depending on a non-deterministic traversal of the filesystem and so the same take from an earlier session
		// may now have a different take ID.
		const FGuid Id;

		const UE::CaptureManager::FCaptureSourceId CaptureSourceId;
	};

	static UE::CaptureManager::FCaptureSourceManager& GetCaptureSourceManager();

	FImpl();

	FLiveLinkHubScriptStatus ImportTake(const FLiveLinkHubTakeMetadata& InTake, const FLiveLinkHubConversionSettings& InConversionSettings) const;
	FLiveLinkHubScriptStatus FetchTakes(TArray<FLiveLinkHubTakeMetadata>& OutTakes) const;

	FLiveLinkHubScriptStatus Start(const int32 InTimeoutSeconds, TMap<FString, FPropertyValue> InParamValues, const FString& InFactoryId, const FString& InName);
	FLiveLinkHubScriptStatus Stop();

	bool StartCaptureSource(UE::CaptureManager::FCaptureSourceId InCaptureSourceId, int32 InTimeoutSeconds);
	void StopCaptureSource(UE::CaptureManager::FCaptureSourceId InCaptureSourceId);

	TOptional<FSession> Session;
	UE::CaptureManager::FCaptureSourceManager& CaptureSourceManager;
};

ULiveLinkHubCaptureDevice::FImpl::FSession::FSession(const UE::CaptureManager::FCaptureSourceId InCaptureSourceId) :
	Id(FGuid::NewGuid()),
	CaptureSourceId(InCaptureSourceId)
{
}

UE::CaptureManager::FCaptureSourceManager& ULiveLinkHubCaptureDevice::FImpl::GetCaptureSourceManager()
{
	using namespace  UE::CaptureManager;

	FCaptureSourceFrameworkModule& CaptureSourceModule = FModuleManager::LoadModuleChecked<FCaptureSourceFrameworkModule>("CaptureSourceFramework");
	return CaptureSourceModule.GetCaptureSourceManager();
}

ULiveLinkHubCaptureDevice::FImpl::FImpl() :
	CaptureSourceManager(GetCaptureSourceManager())
{
}

FLiveLinkHubScriptStatus ULiveLinkHubCaptureDevice::FImpl::Start(const int32 InTimeoutSeconds, TMap<FString, FPropertyValue> InParamValues, const FString& InFactoryId, const FString& InName)
{
	using namespace  UE::CaptureManager;

	if (Session)
	{
		return FLiveLinkHubScriptStatus::Success();
	}

	FCaptureSourceManager::FCaptureSourceResult CaptureSourceId = CaptureSourceManager.CreateCaptureSource(InFactoryId, InName, MoveTemp(InParamValues));

	if (CaptureSourceId.HasError())
	{
		return FLiveLinkHubScriptStatus::Error(FText::Format(FailedToCreateCaptureSourceFormatText, FText::FromString(CaptureSourceId.GetError().GetMessage())));
	}

	const bool bIsStarted = StartCaptureSource(CaptureSourceId.GetValue(), InTimeoutSeconds);

	if (bIsStarted)
	{
		Session = FSession(CaptureSourceId.StealValue());
		return FLiveLinkHubScriptStatus::Success();
	}
	else
	{
		return FLiveLinkHubScriptStatus::Error(StartTimedOutText);
	}
}

bool ULiveLinkHubCaptureDevice::FImpl::StartCaptureSource(const UE::CaptureManager::FCaptureSourceId InCaptureSourceId, const int32 InTimeoutSeconds)
{
	using namespace UE;
	using namespace UE::CaptureManager;

	FCaptureSourceHandle CaptureSourceHandle = CaptureSourceManager.GetCaptureSource(InCaptureSourceId);
	FEventRef ReachableEvent;

	TManagedDelegate<TSharedPtr<const FCaptureEvent>> OnReachableEvent(
		[&ReachableEvent](const TSharedPtr<const FCaptureEvent> CaptureEvent)
		{
			if (CaptureEvent)
			{
				TSharedPtr<const FReachableEvent> Event = StaticCastSharedPtr<const FReachableEvent>(CaptureEvent);
				if (Event->bIsReachable)
				{
					ReachableEvent->Trigger();
				}
			}
		},
		EDelegateExecutionThread::InternalThread
	);

	CaptureSourceHandle.SubscribeToEvent(FReachableEvent::Name, MoveTemp(OnReachableEvent));

	ON_SCOPE_EXIT
	{
		CaptureSourceHandle.UnsubscribeAll();
	};

	AsyncTask(
		ENamedThreads::AnyThread,
		[&CaptureSourceHandle]()
		{
			CaptureSourceHandle.Start();
		}
	);

	return ReachableEvent->Wait(FTimespan::FromSeconds(InTimeoutSeconds));
}

FLiveLinkHubScriptStatus ULiveLinkHubCaptureDevice::FImpl::Stop()
{
	using namespace  UE::CaptureManager;

	if (!Session)
	{
		return FLiveLinkHubScriptStatus::Success();
	}

	StopCaptureSource(Session->CaptureSourceId);
	CaptureSourceManager.RemoveCaptureSource(Session->CaptureSourceId);
	Session.Reset();

	return FLiveLinkHubScriptStatus::Success();
}

void ULiveLinkHubCaptureDevice::FImpl::StopCaptureSource(const UE::CaptureManager::FCaptureSourceId InCaptureSourceId)
{
	using namespace  UE::CaptureManager;

	FCaptureSourceHandle CaptureSourceHandle = CaptureSourceManager.GetCaptureSource(InCaptureSourceId);
	FEventRef UnreachableEvent;

	TManagedDelegate<TSharedPtr<const FCaptureEvent>> OnReachableEvent(
		[&UnreachableEvent](const TSharedPtr<const FCaptureEvent> CaptureEvent)
		{
			if (CaptureEvent)
			{
				TSharedPtr<const FReachableEvent> Event = StaticCastSharedPtr<const FReachableEvent>(CaptureEvent);
				if (!Event->bIsReachable)
				{
					UnreachableEvent->Trigger();
					return;
				}
			}
		},
		EDelegateExecutionThread::InternalThread
	);

	CaptureSourceHandle.SubscribeToEvent(FReachableEvent::Name, MoveTemp(OnReachableEvent));

	ON_SCOPE_EXIT
	{
		CaptureSourceHandle.UnsubscribeAll();
	};

	AsyncTask(
		ENamedThreads::AnyThread,
		[&CaptureSourceHandle]()
		{
			CaptureSourceHandle.Stop();
		}
	);

	UnreachableEvent->Wait();
}

FLiveLinkHubScriptStatus ULiveLinkHubCaptureDevice::FImpl::ImportTake(const FLiveLinkHubTakeMetadata& InTake, const FLiveLinkHubConversionSettings& InConversionSettings) const
{
	using namespace  UE::CaptureManager;

	if (!Session)
	{
		return FLiveLinkHubScriptStatus::Error(NoSessionText);
	}

	if (InTake.SessionId != Session->Id)
	{
		return FLiveLinkHubScriptStatus::Error(InvalidTakeSessionIdText);
	}

	FCaptureSourceHandle CaptureSourceHandle = CaptureSourceManager.GetCaptureSource(Session->CaptureSourceId);
	FIngestCapability* IngestCapability = CaptureSourceHandle.GetCapability<FIngestCapability>(FIngestCapability::Name);

	if (!IngestCapability)
	{
		return FLiveLinkHubScriptStatus::Error(IngestNotSupportedText);
	}

	FEventRef ImportCompleteEvent;
	bool bImportSuccess = false;
	FText ErrorMessage;

	TManagedDelegate<FTakeId, TValueOrError<void, FIngestCapabilityError>> OnImportFinished(
		[&ImportCompleteEvent, &bImportSuccess, &ErrorMessage](FTakeId InTakeId, TValueOrError<void, FIngestCapabilityError> InImportResult)
		{
			if (InImportResult.HasValue())
			{
				bImportSuccess = true;
			}
			else
			{
				ErrorMessage = FText::Format(ImportFailedFormatText, FText::FromString(InImportResult.GetError().GetMessage()));
			}

			ImportCompleteEvent->Trigger();
		},
		EDelegateExecutionThread::InternalThread
	);

	FIngestOptions::FAudio AudioOptions =
	{
		.FileNamePrefix = InConversionSettings.AudioFileNamePrefix,
		.Format = InConversionSettings.AudioFormat
	};

	FIngestOptions::FVideo VideoOptions = 
	{
		.FileNamePrefix = InConversionSettings.VideoFileNamePrefix,
		.Format = InConversionSettings.VideoFormat,
		.PixelFormat = UE::CaptureManager::EImagePixelFormat::Default
	};

	FIngestOptions Options =
	{
		.Location = InConversionSettings.WorkingDirectory,
		.Video = VideoOptions,
		.Audio = AudioOptions
	};

	IngestCapability->ImportTakeAsync(InTake.TakeId, MoveTemp(Options), OnImportFinished, TManagedDelegate<FTakeId, double>());
	ImportCompleteEvent->Wait();

	if (bImportSuccess)
	{
		return FLiveLinkHubScriptStatus::Success();
	}

	return FLiveLinkHubScriptStatus::Error(ErrorMessage);
}

FLiveLinkHubScriptStatus ULiveLinkHubCaptureDevice::FImpl::FetchTakes(TArray<FLiveLinkHubTakeMetadata>& OutTakes) const
{
	using namespace  UE::CaptureManager;

	if (!OutTakes.IsEmpty())
	{
		// Make sure the output array is in a valid state, in case anything goes wrong below
		OutTakes.Empty();
	}

	if (!Session)
	{
		return FLiveLinkHubScriptStatus::Error(NoSessionText);
	}

	FCaptureSourceHandle CaptureSourceHandle = CaptureSourceManager.GetCaptureSource(Session->CaptureSourceId);
	FIngestCapability* IngestCapability = CaptureSourceHandle.GetCapability<FIngestCapability>(FIngestCapability::Name);

	if (!IngestCapability)
	{
		return FLiveLinkHubScriptStatus::Error(IngestNotSupportedText);
	}

	FEventRef TakeListUpdatedEvent;
	TArray<FLiveLinkHubTakeMetadata> Takes;

	TManagedDelegate<TArray<FTakeId>> OnTakesListUpdated(
		[SessionId = Session->Id, IngestCapability, &Takes, &TakeListUpdatedEvent](const TArray<FTakeId>& InTakeIds)
		{
			for (const FTakeId& TakeId : InTakeIds)
			{
				TOptional<FTakeMetadata> TakeMetadataOpt = IngestCapability->GetTakeMetadata(TakeId);

				if (TakeMetadataOpt.IsSet())
				{
					const FTakeMetadata TakeMetadata = MoveTemp(TakeMetadataOpt.GetValue());

					FLiveLinkHubTakeMetadata Take;
					Take.SlateName = TakeMetadata.Slate;
					Take.TakeNumber = TakeMetadata.TakeNumber;
					Take.TakeId = TakeId;
					Take.SessionId = SessionId;
					Take.DateTime = TakeMetadata.DateTime.Get(FDateTime()).ToIso8601();

					Takes.Emplace(MoveTemp(Take));
				}
			}

			TakeListUpdatedEvent->Trigger();
		},
		EDelegateExecutionThread::InternalThread
	);

	IngestCapability->UpdateTakeListAsync(MoveTemp(OnTakesListUpdated));
	TakeListUpdatedEvent->Wait();

	OutTakes = MoveTemp(Takes);
	return FLiveLinkHubScriptStatus::Success();
}

ULiveLinkHubCaptureDevice::ULiveLinkHubCaptureDevice() :
	ImplPtr(MakePimpl<FImpl>())
{
}

ULiveLinkHubCaptureDevice::~ULiveLinkHubCaptureDevice() = default;

FLiveLinkHubScriptStatus ULiveLinkHubCaptureDevice::Start(const int32 InTimeoutSeconds)
{
	TMap<FString, FPropertyValue> ParamValues = GetCreationParameters();
	return ImplPtr->Start(InTimeoutSeconds, MoveTemp(ParamValues), FactoryId, Name);
}

FLiveLinkHubScriptStatus ULiveLinkHubCaptureDevice::Stop()
{
	return ImplPtr->Stop();
}

FLiveLinkHubScriptStatus ULiveLinkHubCaptureDevice::ImportTake(const FLiveLinkHubTakeMetadata& InTake, const FLiveLinkHubConversionSettings& InConversionSettings) const
{
	return ImplPtr->ImportTake(InTake, InConversionSettings);
}

FLiveLinkHubFetchTakesResult ULiveLinkHubCaptureDevice::FetchTakes() const
{
	TArray<FLiveLinkHubTakeMetadata> Takes;
	FLiveLinkHubScriptStatus Status = ImplPtr->FetchTakes(Takes);

	FLiveLinkHubFetchTakesResult Result;
	Result.Status = MoveTemp(Status);
	Result.Takes = MoveTemp(Takes);

	return Result;
}

#undef LOCTEXT_NAMESPACE
