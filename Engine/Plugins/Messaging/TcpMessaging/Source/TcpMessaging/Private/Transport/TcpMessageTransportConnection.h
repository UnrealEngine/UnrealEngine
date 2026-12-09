// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Transport/TcpSerializedMessage.h"
#include "HAL/Runnable.h"
#include "Containers/Queue.h"
#include "Interfaces/IPv4/IPv4Endpoint.h"
#include "Net/Common/Sockets/SocketErrors.h"

#include <atomic>

class FArrayReader;

class FTcpDeserializedMessage;

/** Delegate type for announcing a connection state change */
DECLARE_DELEGATE(FOnTcpMessageTransportConnectionStateChanged)

/**
 * Implements a TCP message tunnel connection.
 */
class FTcpMessageTransportConnection
	: public FRunnable
	, public TSharedFromThis<FTcpMessageTransportConnection>
 {
public:

	/** Connection state */
	enum EConnectionState
	{
		STATE_Connecting,					// connecting but don't yet have RemoteNodeId
		STATE_Connected,					// connected and RemoteNodeId is valid
		STATE_DisconnectReconnectPending,	// disconnected with reconnect pending. Previous RemoteNodeId is retained
		STATE_Disconnected					// disconnected. Previous RemoteNodeId is retained
	};

	/**
	 * Creates and initializes a new instance.
	 *
	 * @param InSocket The socket to use for this connection.
	 * @param InRemoteAddress The IP endpoint of the remote client.
	 * @param int32 InConnectionRetryDelay Delay before retrying connection, 0 disables
	 * @param int32 InConnectionRetryPeriod period during which retrying connection, 0 means to retry only once
	 */
	FTcpMessageTransportConnection(FSocket* InSocket, const FIPv4Endpoint& InRemoteEndpoint, int32 InConnectionRetryDelay, int32 InConnectionRetryPeriod = 0);

	/** Virtual destructor. */
	virtual ~FTcpMessageTransportConnection();


	/**
	 * Starts processing of the connection. Needs to be called immediately after construction
	 */
	void Start();

	/**
	 * Receives a message from the connection's inbox.
	 *
	 * @param OutMessage will hold the received message, if any.
	 * @return true if a message was returned, false otherwise.
	 * @see Send
	 */
	bool Receive(TSharedPtr<FTcpDeserializedMessage, ESPMode::ThreadSafe>& OutMessage, FGuid& OutSenderNodeId);

	/**
	 * Sends a serialized message through this connection.
	 *
	 * @param Message The message to send.
	 * @see Receive
	 */
	bool Send(FTcpSerializedMessagePtr Message);

	/** Closes this connection. */
	void Close();

	/**
	* Gets the total number of bytes received from this connection.
	*
	* @return Number of bytes.
	*/
	uint64 GetTotalBytesReceived() const;

	/**
	* Gets the total number of bytes received from this connection.
	*
	* @return Number of bytes.
	*/
	uint64 GetTotalBytesSent() const;

	/**
	* Gets the human readable name of the connection.
	*
	* @return Connection name.
	*/
	FText GetName() const;

	/**
	* Gets the amount of time that the connection has been established.
	*
	* @return Time span.
	*/
	FTimespan GetUptime() const;

	/**
	* Gets the current state of the connection.
	*
	* @return EConnectionState current state.
	*/
	EConnectionState GetConnectionState() const;

	/**
	* Gets the remote node's id
	*
	* @return FGuid the remote node's id, or and invalid FGuid if there is no current valid remote node id.
	*/
	FGuid GetRemoteNodeId() const;

	/**
	* Gets the IP address and port of the remote connection
	*
	* @return FIPv4Endpoint remote connection's IP address and port
	*/
	FIPv4Endpoint GetRemoteEndpoint() const { return RemoteEndpoint; }

	/**
	* Gets the delegate which will be called whenever the connection state changes
	*
	* @return FOnTcpMessageTransportConnectionStateChanged delegate
	*/
	FOnTcpMessageTransportConnectionStateChanged& OnTcpMessageTransportConnectionStateChanged()
	{
		return ConnectionStateChangedDelegate;
	}

 protected:

	 /**
	 * Receives all pending messages from the socket.
	 *
	 * @return true on success, false otherwise.
	 * @see SendMessages
	 */
	 bool ReceiveMessages();

	 /**
	 * Sends header to the socket.
	 *
	 * @return true on success, false otherwise.
	 */
	 bool SendHeader();

private:

	//~ FRunnable interface

	virtual bool Init() override;
	virtual uint32 Run() override;
	virtual void Stop() override;
	virtual void Exit() override;

private:

	/** Outcome of a blocking send. */
	enum class EBlockingSendResult : uint8
	{
		/** Every byte was accepted. */
		Sent,
		/** The send call failed with SE_ENOBUFS; a later retry may succeed. */
		ShortOfBuffers,
		/** The chunked retry budget was spent while the socket kept reporting SE_ENOBUFS. */
		ShortageExhausted,
		/** The send call failed with another error; the connection is lost. */
		SendFailed,
		/** No bytes were accepted for the whole stall budget; the connection is lost, bytes out are in OutBytesSent
		 *  and the last send error in OutSendError. */
		Stalled,
		/** The connection is stopping; the write was abandoned where it was, and only bytes already out are recorded (as a cut-off). */
		Stopped
	};

	/** Records a failed write: bytes already out break framing; any error but a plain shortage loses the connection; a stop records nothing more. */
	void RecordSendFailure(EBlockingSendResult Result, bool bStreamCutOff);

	/** Describes a failed write for a log line. */
	static FString DescribeSendFailure(EBlockingSendResult Result, ESocketErrors SendError);

	/** Sends in 64 KB chunks while the socket keeps reporting SE_ENOBUFS, one stall budget covering the whole write, else gives up;
	 *  reports the bytes out and the failing send's error. */
	EBlockingSendResult ChunkedBlockingSend(const uint8* Data, int32 Count, int32& OutBytesSent, ESocketErrors& OutSendError);

	/** Blocks until all data is sent, a send fails, or no byte has been accepted since InOutLastProgressTime for the stall budget;
	 *  accepted bytes update that time, so a caller that retries keeps one budget across its calls. Stamps the time of a shortage. */
	EBlockingSendResult BlockingSend(const uint8* Data, int32 BytesToSend, int32& OutBytesSent, ESocketErrors& OutSendError,
		double& InOutLastProgressTime);

	/** Connection state changed delegate */
	FOnTcpMessageTransportConnectionStateChanged ConnectionStateChangedDelegate;

	/** Current connection state */
	EConnectionState ConnectionState;

	/** Holds the time at which the connection was closed. */
	FDateTime ClosedTime;

	/** Holds the collection of received Messages. */
	TQueue<TSharedPtr<FTcpDeserializedMessage, ESPMode::ThreadSafe>, EQueueMode::Mpsc> Inbox;

	/** Holds the time at which the connection was opened. */
	FDateTime OpenedTime;

	/** Holds the IP endpoint of the remote client. */
	FIPv4Endpoint RemoteEndpoint;

	/** Local Node Id */
	FGuid LocalNodeId;

	/** Remote Node Id */
	FGuid RemoteNodeId;

	/** Whether we've sent the initial header to the remote end */
	bool bSentHeader;

	/** Whether we've received the initial header from the remote end. Connection thread only. */
	bool bReceivedHeader;

	/** Set by the receive loop when the inbound stream no longer parses; only a reconnect restores it. Connection thread only. */
	bool bInboundStreamBroken;

	/** Why the outgoing side has given the connection up, if it has. */
	enum class ESendLoss : uint8
	{
		None,
		/** A header or message write failed after some bytes went out; only a new stream restores the peer's framing. */
		StreamCutOff,
		/** A send call failed with an error other than a shortage, a shortage outlasted the chunked retry budget, or the socket stalled. */
		SendFailed
	};

	/** Set under SendCriticalSection by a failed write; the connection thread acts on it and clears it when reconnecting. */
	std::atomic<ESendLoss> SendLoss;

	/** FPlatformTime::Seconds() of the last SE_ENOBUFS send on this socket, 0 when never; set under the send lock, read lock-free. */
	std::atomic<double> LastBufferShortageTime;

	/** True while a sender retries a message after SE_ENOBUFS; set under the send lock, read lock-free by the connection thread. */
	std::atomic<bool> bRetryingShortage;

	/** Peer's value for of ETcpMessagingVersion::LatestVersion */
	uint32 RemoteProtocolVersion;

	/** Holds the connection socket. */
	FSocket* Socket;

	/** Holds the thread object. */
	FRunnableThread* Thread;

	/** Holds the total number of bytes received from the connection. */
	uint64 TotalBytesReceived;

	/** Messages received whole on this connection that failed to deserialize and were dropped. */
	uint32 DroppedMessageCount;

	/** Holds the total number of bytes sent to the connection. */
	uint64 TotalBytesSent;

	/** thread should continue running. */
	std::atomic<bool> bRun;

	/** Delay before re-establishing connection if it drops, 0 disables */
	int32 ConnectionRetryDelay;

	/** Period during which re-establishing connection if it drops, 0 means it will retry only once */
	int32 ConnectionRetryPeriod;

	/** Message data we're currently in the process of receiving, if any */
	TSharedPtr<FArrayReader, ESPMode::ThreadSafe> RecvMessageData;

	/** The number of bytes of incoming message data we're still waiting on before we have a complete message */
	int32 RecvMessageDataRemaining;

	/** Critical section preventing multiple threads from sending simultaneously */
	FCriticalSection SendCriticalSection;
};

