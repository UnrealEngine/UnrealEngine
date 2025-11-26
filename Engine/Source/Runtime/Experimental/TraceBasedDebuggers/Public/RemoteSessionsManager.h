// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "IMessageContext.h"
#include "MessageEndpoint.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "TraceDataRelayTransport.h"
#include "StructUtils/InstancedStruct.h"

#include "RemoteSessionsManager.generated.h"

#define UE_API TRACEBASEDDEBUGGERS_API

class IMessageBus;
class IMessageContext;

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogTraceBasedDebuggers, Log, All);

namespace UE::TraceBasedDebuggers
{
struct FRemoteSessionsManager;
struct FTraceConnectionDetails;

USTRUCT(MinimalAPI)
struct FSessionPing
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid ControllerInstanceId;
};

USTRUCT(MinimalAPI)
struct FSessionPong
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid InstanceId;

	UPROPERTY()
	FGuid SessionId;

	UPROPERTY()
	FString SessionName;

	UPROPERTY()
	uint8 BuildTargetType = static_cast<uint8>(EBuildTargetType::Unknown);
};

USTRUCT(MinimalAPI)
struct FStopRecordingCommandMessage
{
	GENERATED_BODY()
};

USTRUCT(MinimalAPI)
struct FRecordingStatusMessage
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid InstanceId = FGuid();

	UPROPERTY()
	FGuid DebuggerId = FGuid();

	UPROPERTY()
	bool bIsRecording = false;

	UPROPERTY()
	float ElapsedTime = false;

	UPROPERTY()
	int64 BufferedDataBytesSize = 0;
};

USTRUCT(MinimalAPI)
struct FTraceConnectionDetailsMessage
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid InstanceId = FGuid();

	UPROPERTY()
	FTraceConnectionDetails TraceDetails;
};

USTRUCT(MinimalAPI)
struct FFullSessionInfoRequestMessage
{
	GENERATED_BODY()
};

USTRUCT(MinimalAPI)
struct FFullSessionInfoResponseMessage
{
	GENERATED_BODY()

	template <typename DataType>
	DataType* GetDebuggerData()
	{
		for (FInstancedStruct& InstancedDebuggerData : DebuggerSpecificData)
		{
			if (DataType* DebuggerData = InstancedDebuggerData.GetMutablePtr<DataType>())
			{
				return DebuggerData;
			}
		}
		return nullptr;
	}

	template <typename DataType>
	const DataType* GetDebuggerData() const
	{
		for (const FInstancedStruct& InstancedDebuggerData : DebuggerSpecificData)
		{
			if (const DataType* DebuggerData = InstancedDebuggerData.GetPtr<DataType>())
			{
				return DebuggerData;
			}
		}
		return nullptr;
	}

	UPROPERTY()
	FGuid InstanceId;

	UPROPERTY()
	FGuid DebuggerId = FGuid();

	UPROPERTY()
	TArray<FInstancedStruct> DebuggerSpecificData;

	UPROPERTY()
	bool bIsRecording = false;
};

USTRUCT(MinimalAPI)
struct FStartRecordingCommandMessage
{
	GENERATED_BODY()

	UPROPERTY()
	FString Target;

	UPROPERTY()
	ERecordingMode RecordingMode = ERecordingMode::Invalid;

	UPROPERTY()
	ETraceTransportMode TransportMode = ETraceTransportMode::Invalid;
};

UENUM()
enum class ERemoteSessionAttributes
{
	None = 0,
	SupportsDataChannelChange = 1 << 0,
	CanExpire = 1 << 1,
	IsMultiSessionWrapper = 1 << 2,
};
ENUM_CLASS_FLAGS(ERemoteSessionAttributes)

UENUM()
enum class ERemoteSessionReadyState : uint8
{
	/** The session is ready to execute commands */
	Ready,
	/** We are executing a command in the session we expect to take a while without hearing anything from the target. */
	Busy
};

/**
 * Session object that contains all the information needed to communicate with a remote instance, and the state of that instance
 */
struct FSessionInfo
{
	explicit FSessionInfo() : InstanceId(FGuid()),
		SessionTypeAttributes(ERemoteSessionAttributes::CanExpire | ERemoteSessionAttributes::SupportsDataChannelChange)
	{
	}

	virtual ~FSessionInfo() = default;

protected:

	explicit FSessionInfo(ERemoteSessionAttributes InSessionTypeAttributes) : SessionTypeAttributes(InSessionTypeAttributes)
	{
	}

public:

	template <typename DataType>
	DataType* GetDebuggerData()
	{
		for (FInstancedStruct& InstancedDebuggerData : DebuggerSpecificSessionData)
		{
			if (DataType* DebuggerData = InstancedDebuggerData.GetMutablePtr<DataType>())
			{
				return DebuggerData;
			}
		}
		return nullptr;
	}

	/** Append or update data associated to a given debugger type */
	template <typename DataType>
	void SetDebuggerData(DataType&& NewSessionData)
	{
		if (DataType* ChaosData = GetDebuggerData<DataType>())
		{
			*ChaosData = MoveTemp(NewSessionData);
		}
		else
		{
			DebuggerSpecificSessionData.Emplace(FInstancedStruct::Make(MoveTemp(NewSessionData)));
		}
	}

	FGuid InstanceId;
	FString SessionName;
	FMessageAddress Address;
	FDateTime LastPingTime;
	EBuildTargetType BuildTargetType = EBuildTargetType::Unknown;
	ERemoteSessionReadyState ReadyState = ERemoteSessionReadyState::Ready;

	FRecordingStatusMessage LastKnownRecordingState;

	UE_API const FTraceConnectionDetails& GetTraceConnectionDetails();

	/** @return Whether any debugger, regardless of its type, is currently recording */
	UE_API virtual bool IsAnyDebuggerRecording() const;

	/** 
	 * Indicates whether a given debugger type is currently recording.
	 * @param DebuggerTypeId The identifier of the debugger type
	 * @return Whether the provided debugger type id is currently recording
	 */
	UE_API virtual bool IsRecording(const FGuid& DebuggerTypeId) const;

	UE_API virtual uint64 GetBufferedBytesNum() const;

	ERemoteSessionAttributes GetSessionTypeAttributes() const
	{
		return SessionTypeAttributes;
	}

	UE_API void SetReceivedBytesPerSecond(uint64 InNewBytesPerSecond);
	UE_API uint64 GetReceivedBytesPerSecond() const;

protected:

	TArray<FInstancedStruct> DebuggerSpecificSessionData;

	FTraceConnectionDetails LastKnownConnectionDetails;

	uint64 ReceivedBytesPerSecond = 0;

	const ERemoteSessionAttributes SessionTypeAttributes;

	friend struct FRemoteSessionsManager;
};

/**
 * Session object that is able to control and provide information about multiple session objects.
 * Used so the UI can use the same API to control multiple sessions like it does for single sessions.
 */
struct FMultiSessionInfo : FSessionInfo
{
	explicit FMultiSessionInfo() : FSessionInfo(ERemoteSessionAttributes::IsMultiSessionWrapper)
	{
	}

	virtual ~FMultiSessionInfo() override = default;

	UE_API virtual bool IsRecording(const FGuid& DebuggerTypeId) const override;
	UE_API virtual bool IsAnyDebuggerRecording() const override;

	UE_API virtual uint64 GetBufferedBytesNum() const override;

	template<typename TCallback>
	void EnumerateInnerSessions(const TCallback& Callback) const
	{
		for (const TPair<FGuid, TWeakPtr<FSessionInfo>>& InnerSessionWithID : InnerSessionsByInstanceID)
		{
			if (const TSharedPtr<FSessionInfo> SessionPtr = InnerSessionWithID.Value.Pin())
			{
				if (!Callback(SessionPtr.ToSharedRef()))
				{
					return;
				}
			}
		}
	}

	TMap<FGuid, TWeakPtr<FSessionInfo>> InnerSessionsByInstanceID;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FRecordingStateChangeDelegate, const TSharedPtr<FSessionInfo>&);
DECLARE_MULTICAST_DELEGATE_OneParam(FSessionLifetimeDelegate, const TSharedPtr<FSessionInfo>&);

struct IRemoteSessionsHandler : TSharedFromThis<IRemoteSessionsHandler>
{
	virtual ~IRemoteSessionsHandler() = default;

	/** Callback to allow registered sessions handlers to add additional message handlers to the message endpoint builder */
	virtual void OnCreatingMessageEndpoint(const TSharedPtr<FRemoteSessionsManager>&, FMessageEndpointBuilder&) = 0;

	/** Callback to allow registered sessions handlers to subscribe to specific message types */
	virtual void OnSubscribingMessageTypes(const TSharedPtr<FRemoteSessionsManager>&, FMessageEndpoint&) = 0;

	/** Callback to allow registered sessions handlers to build the response for a session information request */
	virtual void OnBuildingFullSessionInfoResponseMessage(FFullSessionInfoResponseMessage&) = 0;

	/** Callback to allow registered sessions handlers to process the response for a session information request */
	virtual void OnHandlingFullSessionInfoResponseMessage(const FFullSessionInfoResponseMessage&, const TSharedPtr<FSessionInfo>&) = 0;
};

/** Object that is able to discover, issue and execute commands back and forth between the trace-based debuggers and client/server/editor instances */
struct FRemoteSessionsManager : TSharedFromThis<FRemoteSessionsManager>
{
	UE_API FRemoteSessionsManager();
	UE_API virtual ~FRemoteSessionsManager();

	UE_API void ReInitializeMessagingSystem(const TSharedPtr<IMessageBus>& InMessageBus);

	FSimpleMulticastDelegate& OnSessionsUpdated()
	{
		return SessionsUpdatedDelegate;
	}

	FSessionLifetimeDelegate& OnSessionDiscovered()
	{
		return SessionDiscoveredDelegate;
	}

	FSessionLifetimeDelegate& OnSessionExpired()
	{
		return SessionExpiredDelegate;
	}
	UE_API void RegisterExternalHandler(TSharedRef<IRemoteSessionsHandler> Handler);
	UE_API void UnregisterExternalHandler(TSharedRef<IRemoteSessionsHandler> Handler);

	typedef TFunction<void(const UScriptStruct*)> FVisitorFunction;

	/**
	 * Enumerate messages types allowed by this module.
	 * @param InVisitor
	 */
	UE_API void EnumerateMessageTypes(const FVisitorFunction& InVisitor);

	/**
	 * Starts sending ping requests that potential targets (client, servers or other editors) can answer to and report themselves as available
	 */
	UE_API void StartSessionDiscovery();

	/**
	 * Stop sending ping requests to potential targets (client, servers or other editors).
	 */
	UE_API void StopSessionDiscovery();

	/**
	 * Issues a command to the provided address to change the state of a data channel
	 * 	@param InDestinationAddress Message bus address that will execute the command
	 * 	@param InMessage New data channel state to apply in the receiving instance
	 */
	template <typename T>
	void SendCommand(const FMessageAddress& InDestinationAddress, const T& InMessage)
	{
		if (!MessageEndpoint)
		{
			UE_LOG(LogTraceBasedDebuggers, Error, TEXT("[%hs] Failed to send command | Invalid endpoint."), __FUNCTION__);
			return;
		}

		MessageEndpoint->Send(
			FMessageEndpoint::MakeMessage<T>(InMessage),
			T::StaticStruct(),
			EMessageFlags::Reliable,
			nullptr,
			TArrayBuilder<FMessageAddress>().Add(InDestinationAddress),
			FTimespan::Zero(),
			FDateTime::MaxValue());
	}

	/**
	 * Returns the session info object for the provided ID
	 * @param Id SessionID
	 */
	UE_API TWeakPtr<FSessionInfo> GetSessionInfo(FGuid Id);

	/**
	 * Returns the first available session info
	 */
	UE_API TWeakPtr<FSessionInfo> GetFirstAvailableSingleSessionInfo();

	/**
	 * Iterates through all active and valid sessions, and executes the provided callback to it.
	 * if the callbacks returns false, the iteration will stop
	* */
	template <typename CallbackType>
	void EnumerateActiveSessions(const CallbackType& Callback)
	{
		for (const TPair<FGuid, TSharedPtr<FSessionInfo>>& ActiveSession : ActiveSessionsById)
		{
			if (ActiveSession.Value)
			{
				bool bContinue = Callback(ActiveSession.Value.ToSharedRef());

				if (!bContinue)
				{
					return;
				}
			}
		}
	}

	/**
	 * Broadcast to the network a given message
	 * @param InMessage message to broadcast
	 */
	template <typename T>
	void PublishMessage(const T& InMessage)
	{
		if (ensure(MessageEndpoint))
		{
			MessageEndpoint->Publish(FMessageEndpoint::MakeMessage<T>(InMessage), EMessageScope::Network);
		}
	}

	/**
	 * Delegate that broadcast when a recording was started in a session (either local or remote)
	 */
	FRecordingStateChangeDelegate& OnSessionRecordingStarted()
	{
		return RecordingStartedDelegate;
	}

	/**
	 * Delegate that broadcast when a recording stops in a session (either local or remote)
	 */
	FRecordingStateChangeDelegate& OnSessionRecordingStopped()
	{
		return RecordingStoppedDelegate;
	}

	UE_API static const FString AllRemoteSessionsTargetName;
	UE_API static const FString AllRemoteServersTargetName;
	UE_API static const FString AllRemoteClientsTargetName;
	UE_API static const FString AllSessionsTargetName;
	UE_API static const FString CustomSessionsTargetName;
	UE_API static const FString LocalEditorSessionName;
	UE_API static const FName MessageBusEndpointName;
	UE_API static const FGuid AllRemoteSessionsWrapperGUID;
	UE_API static const FGuid AllRemoteServersWrapperGUID;
	UE_API static const FGuid AllRemoteClientsWrapperGUID;
	UE_API static const FGuid AllSessionsWrapperGUID;
	UE_API static const FGuid CustomSessionsWrapperGUID;
	UE_API static const FGuid InvalidSessionGUID;
	UE_API static const FGuid LocalEditorSessionID;

	DECLARE_MULTICAST_DELEGATE_TwoParams(FMessagingInitialized, TSharedPtr<IMessageBus> NewMessageBus, TSharedPtr<FMessageEndpoint> NewEndpoint);
	FMessagingInitialized& OnMessagingInitialized()
	{
		return MessagingInitializedDelegate;
	}

	TWeakPtr<IMessageBus> GetMessageBusInstance()
	{
		return MessageBusPtr;
	}

	TWeakPtr<FMessageEndpoint> GetMessageBusEndPoint()
	{
		return MessageEndpoint;
	}

	/**
	 * Returns true if this instance has controller capabilities (is either an editor or standalone application, which is also an editor)
	 */
	static constexpr bool IsController()
	{
#if WITH_EDITOR
		return true;
#else
		return false;
#endif
	}

	/**
	 * Adds a message type to the list of supported message types for this session system.
	 * @param ScriptStruct Message type info
	 */
	UE_API void RegisterExternalSupportedMessageType(const UScriptStruct* ScriptStruct);

	/**
	 * Adds a message type to the list of supported message types for this session system.
	 */
	template <typename TDataType>
	void RegisterExternalSupportedMessageType()
	{
		SupportedMessageTypes.Emplace(TBaseStructure<TDataType>::Get());
	}

private:
	void Initialize();
	void Shutdown();

	void RegisterBuiltInMessageTypes();

	void InitializeMessagingSystem(const TSharedPtr<IMessageBus>& InMessageBus);
	void ShutdownMessagingSystem();

	/**
	 * Sends a request to obtain the full session information to the provided message bus address
	 * @param InDestinationAddress
	 */
	void SendFullSessionStateRequestCommand(const FMessageAddress& InDestinationAddress);

	/**
	 * Registers a session object that is able to control multiple session instances
	 * @param InSessionInfoRef Multi Session object
	 */
	void RegisterSessionInMultiSessionWrapper(const TSharedRef<FSessionInfo>& InSessionInfoRef);

	/**
	 * Deregisters a session object that is able to control multiple session instances
	 * @param InSessionInfoRef Multi Session object
	 */
	void DeRegisterSessionInMultiSessionWrapper(const TSharedRef<FSessionInfo>& InSessionInfoRef);

	/**
	 * Creates a session object that is able to control multiple other session objects.
	 * @param InstanceId Instance ID for this object
	 * @param SessionName Session name that will be used in the UI
	 * @return
	 */
	TSharedPtr<FSessionInfo> CreatedWrapperSessionInfo(FGuid InstanceId, FStringView SessionName);

	/**
	 * Creates the message bus endpoint this session manager will use
	 */
	TSharedPtr<FMessageEndpoint> CreateEndPoint(const TSharedRef<IMessageBus>& InMessageBus);

	bool Tick(float DeltaTime);

	/**
	 * Usually used by the controller. Broadcast to the network this controller exists.
	 */
	void SendPing();

	/**
	 * Broadcast to the network a small subset of this instance information, in to a received session ping.
	 * @param InMessage Ping message that was received
	 */
	void SendPong(const FSessionPing& InMessage);

	void HandleSessionPongMessage(const FSessionPong& InMessage, const TSharedRef<IMessageContext>& InContext);
	void HandleSessionPingMessage(const FSessionPing& InMessage, const TSharedRef<IMessageContext>& InContext);
	void HandleRecordingStatusUpdateMessage(const FRecordingStatusMessage& InMessage, const TSharedRef<IMessageContext>& InContext);
	void HandleConnectionDetailsUpdateMessage(const FTraceConnectionDetailsMessage& InMessage, const TSharedRef<IMessageContext>& InContext);
	void HandleFullSessionStateRequestMessage(const FFullSessionInfoRequestMessage& InMessage, const TSharedRef<IMessageContext>& InContext);
	void HandleFullSessionStateResponseMessage(const FFullSessionInfoResponseMessage& InMessage, const TSharedRef<IMessageContext>& InContext);

	enum class ERemoveSessionOptions : uint8
	{
		None = 0,
		ForceRemoveAll = 1 << 0
	};
	FRIEND_ENUM_CLASS_FLAGS(ERemoveSessionOptions)

	void RemoveExpiredSessions(ERemoveSessionOptions Options = ERemoveSessionOptions::None);

	void ProcessPendingMessagesForSession(const FSessionPong& InMessage, const TSharedRef<FSessionInfo>& InSessionInfoPtr);

	TArray<TSharedRef<IRemoteSessionsHandler>> Handlers;

	/** Holds the time at which the last ping was sent. */
	FDateTime LastPingTime;

	/** Holds a pointer to the message bus. */
	TWeakPtr<IMessageBus> MessageBusPtr;

	/** Holds the messaging endpoint. */
	TSharedPtr<FMessageEndpoint> MessageEndpoint;

	TMap<FGuid, TSharedPtr<FSessionInfo>> ActiveSessionsById;
	TMap<FGuid, FRecordingStatusMessage> PendingRecordingStatusMessages;
	TMap<FGuid, FTraceConnectionDetails> PendingRecordingConnectionDetailsMessages;

	FSimpleMulticastDelegate SessionsUpdatedDelegate;
	FSessionLifetimeDelegate SessionDiscoveredDelegate;
	FSessionLifetimeDelegate SessionExpiredDelegate;

	FRecordingStateChangeDelegate RecordingStartedDelegate;
	FRecordingStateChangeDelegate RecordingStoppedDelegate;

	FTSTicker::FDelegateHandle TickHandle;

	FMessagingInitialized MessagingInitializedDelegate;

	TArray<const UScriptStruct*> SupportedMessageTypes;

	bool bInitialized = false;
};

} // namespace UE::TraceBasedDebuggers
#undef UE_API