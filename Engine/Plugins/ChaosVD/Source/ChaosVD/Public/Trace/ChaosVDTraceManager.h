// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/Serialization/SerializedDataBuffer.h"
#include "ChaosVDModule.h"
#include "Containers/SpscQueue.h"
#include "Containers/StringFwd.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Templates/SharedPointer.h"
#include "Trace/StoreClient.h"
#include "TraceDataStreamTypes.h"
#include "TraceSessionsManager.h"

struct FChaosVDRelayTraceDataMessage;
enum class EChaosVDLoadRecordedDataMode : uint8;
class FChaosVDEngine;
class FChaosVDTraceModule;

namespace TraceServices { class IAnalysisSession; }

/**
 * Objects that allows us to use TLS to temporarily store and access a ptr to an existing instance.
 * This is temporary to work around the lack of an API method we need in the trace API, and will be removed in the future.
 * Either when we add that to the API, or find another way to pass an existing CVD recording to the trace provider before analysis starts
 */
UE_EXPERIMENTAL(5.8, "This class is temporary and will be removed when a method in the trace API allows us to pass an existing recording to the trace provider before analysis starts.")
class FChaosVDTraceManagerThreadContext : public TThreadSingleton<FChaosVDTraceManagerThreadContext>
{
public:

	TWeakPtr<FChaosVDRecording> PendingExternalRecordingWeakPtr;
};

namespace Chaos::VD
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	struct UE_DEPRECATED(5.8, "This struct will no longer be exposed publicly") FAsyncProgressNotification : FTSTickerObjectBase
	{
		FAsyncProgressNotification(const FText&) {}
		void EnterProgress(int32 InCurrentProgress) {}
	};

	class UE_DEPRECATED(5.8, "Use UE::TraceBasedDebuggers::IRemoteSessionDataStream instead") IRemoteSessionDataStream : public UE::TraceBasedDebuggers::IRemoteSessionDataStream
	{
	};

	class UE_DEPRECATED(5.8, "Use UE::TraceBasedDebuggers::FSessionStreamStatsUpdater instead") FSessionStreamStatsUpdater : FTSTickerObjectBase
	{
	public:
		explicit FSessionStreamStatsUpdater(IRemoteSessionDataStream* const DataStreamInstance) {}
	};

	class UE_DEPRECATED(5.8, "Use UE::TraceBasedDebuggers::FDirectSocketStream instead") FDirectSocketStream : public UE::Trace::FDirectSocketStream, public IRemoteSessionDataStream
	{
	public:
		FDirectSocketStream() = delete;
		explicit FDirectSocketStream(FGuid) {}
		explicit FDirectSocketStream(FGuid, TUniquePtr<FArchiveFileWriterGeneric>&& InFileWriter)
			: UE::Trace::FDirectSocketStream(MoveTemp(InFileWriter))
		{
		}

		virtual int32 Read(void* Data, uint32 Size) override { return 0; }
		virtual FGuid GetOwningRemoteSessionID() const override { return FGuid{}; }
		virtual uint64 UpdateAndGetBytesReadSinceLastMeasurement() override { return 0; }
	};

	class UE_DEPRECATED(5.8, "Use UE::TraceBasedDebuggers::FRelayDataStream instead") FRelayDataStream : public UE::Trace::IInDataStream,  public IRemoteSessionDataStream
	{
	public:
		explicit FRelayDataStream(FGuid InRemoteSessionID) {}
		explicit FRelayDataStream(FGuid InRemoteSessionID, TUniquePtr<FArchiveFileWriterGeneric>&& InFileWriter) {}

		void EnqueueRelayedData(const TConstArrayView<uint8> InTraceDataBuffer) {}
		void EnqueueRelayedData(TArray<uint8>&& InTraceDataBuffer) {}

		virtual FGuid GetOwningRemoteSessionID() const override { return FGuid{}; }
		virtual uint64 UpdateAndGetBytesReadSinceLastMeasurement() override { return 0; }
	};
} // Chaos::VD

struct UE_DEPRECATED(5.8, "Use UE::TraceBasedDebuggers::FTraceSessionDescriptor instead") FChaosVDTraceSessionDescriptor : UE::TraceBasedDebuggers::FTraceSessionDescriptor
{
	friend bool operator==(const FChaosVDTraceSessionDescriptor& Lhs, const FChaosVDTraceSessionDescriptor& RHS)
	{
		return Lhs.SessionName == RHS.SessionName
			&& Lhs.RemoteSessionID == RHS.RemoteSessionID;
	}

	friend bool operator!=(const FChaosVDTraceSessionDescriptor& Lhs, const FChaosVDTraceSessionDescriptor& RHS)
	{
		return !(Lhs == RHS);
	}
};

class UE_DEPRECATED(5.8, "Use UE::TraceBasedDebuggers::FTraceSessionsManager instead") FChaosVDTraceManager : public UE::TraceBasedDebuggers::FTraceSessionsManager
{
public:
	FChaosVDTraceManager();
	~FChaosVDTraceManager();

	CHAOSVD_API FString LoadTraceFile(const FString& InTraceFilename, const TSharedPtr<FChaosVDRecording>& ExistingRecordingPtr = nullptr);

	FString LoadTraceFile(TUniquePtr<IFileHandle>&& InFileHandle, const FString& InTraceSessionName, const TSharedPtr<FChaosVDRecording>& ExistingRecordingPtr);

	FString ConnectToLiveSession(FStringView InSessionHost, uint32 SessionID, const TSharedPtr<FChaosVDRecording>& ExistingRecordingPtr = nullptr)
	{
		return FString();
	}

	UE_DEPRECATED(5.8, "Please use the version that takes a Remote Session ID")
	FString ConnectToLiveSession_Direct( uint16& OutSessionPort, const TSharedPtr<FChaosVDRecording>& ExistingRecordingPtr = nullptr)
	{
		return FString();
	};

	FString ConnectToLiveSession_Direct(FGuid RemoteSessionID, uint16& OutSessionPort, const TSharedPtr<FChaosVDRecording>& ExistingRecordingPtr = nullptr)
	{
		return FString();
	}

	FString ConnectToLiveSession_Relay(FGuid RemoteSessionID, const TSharedPtr<FChaosVDRecording>& ExistingRecordingPtr = nullptr)
	{
		return FString();
	}

	template<typename TVisitor>
	static void EnumerateActiveSessions(FStringView InSessionHost, TVisitor Callback)
	{
		// deprecated
	}

	static FString GetDefaultSaveDirectoryPath();
};
PRAGMA_ENABLE_DEPRECATION_WARNINGS

