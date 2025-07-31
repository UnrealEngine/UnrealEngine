// Copyright Epic Games, Inc. All Rights Reserved.

#include "Trace/ChaosVDTraceManager.h"

#include "ChaosVDEngine.h"
#include "ChaosVDModule.h"
#include "Features/IModularFeatures.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Modules/ModuleManager.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Trace/ChaosVDTraceModule.h"
#include "Trace/StoreClient.h"
#include "TraceServices/AnalysisService.h"
#include "TraceServices/ITraceServicesModule.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace Chaos::VD
{
	FAsyncProgressNotification::~FAsyncProgressNotification()
	{
		if (NotificationHandle.IsValid())
		{
			// FSlateNotificationManager is not thread safe, so we need to make sure this runs in the game thread
			if (IsInGameThread())
			{
				FSlateNotificationManager::Get().CancelProgressNotification(NotificationHandle);
			}
			else
			{
				constexpr float Delay = 0.0f;
                FTSTicker::GetCoreTicker().AddTicker(TEXT("CancelCVDAsyncNotification"), Delay, [HandleCopy = NotificationHandle](float DeltaTime)
                {
                	FSlateNotificationManager::Get().CancelProgressNotification(HandleCopy);
                	return false;
                });
			}
		}
	}

	void FAsyncProgressNotification::EnterProgress(int32 InCurrentProgress)
	{
		CurrentProgress = InCurrentProgress;
	}

	bool FAsyncProgressNotification::Tick(float DeltaTime)
	{
		constexpr int32 MaxProgress = 100;
		constexpr float TimeBetweenUpdatesSeconds = 0.5f;

		ElapsedTimeSinceLastUpdate += DeltaTime;
		if (ElapsedTimeSinceLastUpdate < TimeBetweenUpdatesSeconds)
		{
			return true;
		}

		ElapsedTimeSinceLastUpdate = 0.0f;
		
		if (CurrentProgress >= MaxProgress)
		{
			if (NotificationHandle.IsValid())
			{
				FSlateNotificationManager::Get().UpdateProgressNotification(NotificationHandle, MaxProgress, MaxProgress, NotificationTitle);
			}
			NotificationHandle = FProgressNotificationHandle();

			// We are done and we can stop ticking
			return false;
		}

		if (!NotificationHandle.IsValid())
		{
			NotificationHandle = FSlateNotificationManager::Get().StartProgressNotification(NotificationTitle, MaxProgress);
		}
		else
		{
			FSlateNotificationManager::Get().UpdateProgressNotification(NotificationHandle, CurrentProgress, MaxProgress, NotificationTitle);
		}

		return true;
	}
}

FChaosVDTraceManager::FChaosVDTraceManager() 
{
	ChaosVDTraceModule = MakeShared<FChaosVDTraceModule>();
	IModularFeatures::Get().RegisterModularFeature(TraceServices::ModuleFeatureName, ChaosVDTraceModule.Get());

	FString ChannelNameFString(TEXT("ChaosVD"));
	UE::Trace::ToggleChannel(ChannelNameFString.GetCharArray().GetData(), true);
}

FChaosVDTraceManager::~FChaosVDTraceManager()
{
	IModularFeatures::Get().UnregisterModularFeature(TraceServices::ModuleFeatureName, ChaosVDTraceModule.Get());
}

FString FChaosVDTraceManager::LoadTraceFile(const FString& InTraceFilename, const TSharedPtr<FChaosVDRecording>& ExistingRecordingPtr)
{
	CloseSession(InTraceFilename);

	IPlatformFile& FileSystem = IPlatformFile::GetPlatformPhysical();
	
	constexpr bool bAllowWrite = false;
	IFileHandle* Handle = FileSystem.OpenRead(*InTraceFilename, bAllowWrite);
	if (!Handle)
	{
		return FString();
	}

	return LoadTraceFile(TUniquePtr<IFileHandle>(Handle), InTraceFilename, ExistingRecordingPtr);
}

FString FChaosVDTraceManager::LoadTraceFile(TUniquePtr<IFileHandle>&& InFileHandle, const FString& InTraceSessionName, const TSharedPtr<FChaosVDRecording>& ExistingRecordingPtr)
{
	if (InFileHandle->Size() == 0)
	{
		return FString();
	}

	ITraceServicesModule& TraceServicesModule = FModuleManager::LoadModuleChecked<ITraceServicesModule>("TraceServices");
	if (const TSharedPtr<TraceServices::IAnalysisService> TraceAnalysisService = TraceServicesModule.GetAnalysisService())
	{
		SetPendingExternalRecordingToProcess(ExistingRecordingPtr);

		if (const TSharedPtr<const TraceServices::IAnalysisSession> NewSession = TraceAnalysisService->StartAnalysis(~0, *InTraceSessionName, CreateFileDataStream(MoveTemp(InFileHandle))))
		{
			AnalysisSessionByName.Add(InTraceSessionName, NewSession.ToSharedRef());

			return NewSession->GetName();
		}
	}

	return FString();
}

const UE::Trace::FStoreClient::FSessionInfo* FChaosVDTraceManager::GetTraceSessionInfo(FStringView InSessionHost, FGuid TraceGuid)
{
	if (InSessionHost.IsEmpty())
	{
		UE_LOG(LogChaosVDEditor, Error, TEXT("[%s] Failed to connect to trace store. Provided session host is empty"), ANSI_TO_TCHAR(__FUNCTION__));
		return nullptr;
	}

	using namespace UE::Trace;
	const FStoreClient* StoreClient = FStoreClient::Connect(InSessionHost.GetData());

	if (!StoreClient)
	{
		UE_LOG(LogChaosVDEditor, Error, TEXT("[%s] Failed to connect to trace store at [%s]"), ANSI_TO_TCHAR(__FUNCTION__), InSessionHost.GetData())
		return nullptr;
	}

	return StoreClient->GetSessionInfoByGuid(TraceGuid);
}

TUniquePtr<UE::Trace::IInDataStream> FChaosVDTraceManager::CreateFileDataStream(TUniquePtr<IFileHandle>&& InFileHandle)
{
	check(InFileHandle);

	struct FFileDataStream : public UE::Trace::IInDataStream
	{
		explicit FFileDataStream(TUniquePtr<IFileHandle>&& FileHandle) :
			Handle(MoveTemp(FileHandle)),
			AsyncProgressNotification(Chaos::VD::FAsyncProgressNotification(NSLOCTEXT("ChaosVisualDebugger", "FileLoadingProgressNotification","Loading File")))
		{
			check(Handle);
			FileSize = Handle->Size();
			RemainingDataSize = FileSize;
			constexpr int32 FileFullyLoadedPercentage = 100;

			check(FileSize > 0);
			ProgressPercentagePerByte = static_cast<double>(FileFullyLoadedPercentage) / static_cast<double>(FileSize);
		}
		
		virtual int32 Read(void* Data, uint32 Size) override
		{
			if (RemainingDataSize <= 0)
			{
				return 0;
			}

			if (Size > RemainingDataSize)
			{
				Size = static_cast<uint32>(RemainingDataSize);
			}
		
			RemainingDataSize -= Size;

			double ProgressPercentage = static_cast<double>(FileSize - RemainingDataSize) * ProgressPercentagePerByte;
			AsyncProgressNotification.EnterProgress(FMath::CeilToInt32(ProgressPercentage));

			check(Handle);
			if (!Handle->Read(static_cast<uint8*>(Data), Size))
			{
				return 0;
			}
			return Size;
		}

		virtual void Close() override
		{
			Handle.Reset();
		}

	private:
		
		TUniquePtr<IFileHandle> Handle;
		uint64 RemainingDataSize = 0;
		uint64 FileSize = 0;
		double ProgressPercentagePerByte = 0.0;
	
		Chaos::VD::FAsyncProgressNotification AsyncProgressNotification;
	};

	FFileDataStream* FileStream = new FFileDataStream(MoveTemp(InFileHandle));

	TUniquePtr<UE::Trace::IInDataStream> DataStream(FileStream);

	return DataStream;
}

void FChaosVDTraceManager::SetPendingExternalRecordingToProcess(const TSharedPtr<FChaosVDRecording>& ExistingRecordingPtr)
{
	TWeakPtr<FChaosVDRecording>& PendingRecording = FChaosVDTraceManagerThreadContext::Get().PendingExternalRecordingWeakPtr;
	ensureMsgf(!PendingRecording.Pin(), TEXT("Attempted to start a secondary trace session before a pending recording instance was processed"));
	PendingRecording = ExistingRecordingPtr;
}

FString FChaosVDTraceManager::ConnectToLiveSession(FStringView InSessionHost, uint32 SessionID, const TSharedPtr<FChaosVDRecording>& ExistingRecordingPtr)
{
	FString SessionName;

	if (InSessionHost.IsEmpty())
	{
		return SessionName;
	}

	using namespace UE::Trace;
	FStoreClient* StoreClient = FStoreClient::Connect(InSessionHost.GetData());

	if (!StoreClient)
	{
		return SessionName;
	}

	FStoreClient::FTraceData TraceData = StoreClient->ReadTrace(SessionID);
	if (!TraceData.IsValid())
	{
		return SessionName;
	}

	FString TraceName(StoreClient->GetStatus()->GetStoreDir());
	const FStoreClient::FTraceInfo* TraceInfo = StoreClient->GetTraceInfoById(SessionID);
	if (TraceInfo != nullptr)
	{
		const FUtf8StringView Utf8NameView = TraceInfo->GetName();
		FString Name(Utf8NameView);
		if (!Name.EndsWith(TEXT(".utrace")))
		{
			Name += TEXT(".utrace");
		}
		TraceName = FPaths::Combine(TraceName, Name);
		FPaths::NormalizeFilename(TraceName);
	}

	ITraceServicesModule& TraceServicesModule = FModuleManager::LoadModuleChecked<ITraceServicesModule>("TraceServices");
	if (const TSharedPtr<TraceServices::IAnalysisService> TraceAnalysisService = TraceServicesModule.GetAnalysisService())
	{
		// Close this session in case we were already analysing it
		CloseSession(TraceName);
		
		SetPendingExternalRecordingToProcess(ExistingRecordingPtr);
	
		if (const TSharedPtr<const TraceServices::IAnalysisSession> NewSession = TraceAnalysisService->StartAnalysis(SessionID, *TraceName, MoveTemp(TraceData)))
		{
			AnalysisSessionByName.Add(TraceName, NewSession.ToSharedRef());

			SessionName = NewSession->GetName();
		}
	}

	return SessionName;
}

FString FChaosVDTraceManager::GetLocalTraceStoreDirPath()
{
	UE::Trace::FStoreClient* StoreClient = UE::Trace::FStoreClient::Connect(TEXT("localhost"));

	if (!StoreClient)
	{
		UE_LOG(LogChaosVDEditor, Error, TEXT("[%s] Failed to connect to local Trace Store client"), ANSI_TO_TCHAR(__FUNCTION__));
		return TEXT("");
	}

	const UE::Trace::FStoreClient::FStatus* Status = StoreClient->GetStatus();
	if (!Status)
	{
		UE_LOG(LogChaosVDEditor, Error, TEXT("[%s] Failed to to get Trace Store status"), ANSI_TO_TCHAR(__FUNCTION__));
		return TEXT("");
	}

	return FString(Status->GetStoreDir());
}

TSharedPtr<const TraceServices::IAnalysisSession> FChaosVDTraceManager::GetSession(const FString& InSessionName)
{
	if (TSharedPtr<const TraceServices::IAnalysisSession>* FoundSession = AnalysisSessionByName.Find(InSessionName))
	{
		return *FoundSession;
	}

	return nullptr;
}

void FChaosVDTraceManager::CloseSession(const FString& InSessionName)
{
	if (const TSharedPtr<const TraceServices::IAnalysisSession>* Session = AnalysisSessionByName.Find(InSessionName))
	{
		if (Session->IsValid())
		{
			(*Session)->Stop(true);
		}

		AnalysisSessionByName.Remove(InSessionName);
	}
}

void FChaosVDTraceManager::StopSession(const FString& InSessionName)
{
	if (const TSharedPtr<const TraceServices::IAnalysisSession>* Session = AnalysisSessionByName.Find(InSessionName))
	{
		if (Session->IsValid())
		{
			(*Session)->Stop(true);
		}
	}
}
