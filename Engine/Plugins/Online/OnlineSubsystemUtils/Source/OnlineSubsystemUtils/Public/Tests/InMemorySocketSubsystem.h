// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Queue.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "IPAddress.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "UObject/NameTypes.h"

class FInMemorySocketSubsystem;

#if WITH_EDITOR

/** In-memory transport address. */
class FInternetAddrInMemory : public FInternetAddr
{
public:
	FInternetAddrInMemory() = default;

	//~ Begin FInternetAddr Interface
	virtual void SetIp(uint32 InAddr) override;
	virtual void SetIp(const TCHAR* InAddr, bool& bIsValid) override;
	virtual void GetIp(uint32& OutAddr) const override;
	virtual void SetPort(int32 InPort) override;
	virtual int32 GetPort() const override;
	virtual void SetRawIp(const TArray<uint8>& RawAddr) override;
	virtual TArray<uint8> GetRawIp() const override;
	virtual void SetAnyAddress() override;
	virtual void SetBroadcastAddress() override;
	virtual void SetLoopbackAddress() override;
	virtual FString ToString(bool bAppendPort) const override;
	virtual uint32 GetTypeHash() const override;
	virtual bool IsValid() const override;
	virtual TSharedRef<FInternetAddr> Clone() const override;
	virtual FName GetProtocolType() const override;
	//~ End FInternetAddr Interface

private:
	uint32 Ip = 0;
	int32 Port = 0;
};

/** Datagram socket over in-process port-keyed queues. SendTo delivers synchronously, so packet delivery is deterministic. */
class FInMemorySocket : public FSocket
{
public:
	FInMemorySocket(FInMemorySocketSubsystem* InSubsystem, const FString& InSocketDescription);
	virtual ~FInMemorySocket() override;

	//~ Begin FSocket Interface
	virtual bool Shutdown(ESocketShutdownMode Mode) override;
	virtual bool Close() override;
	virtual bool Bind(const FInternetAddr& Addr) override;
	virtual bool Connect(const FInternetAddr& Addr) override;
	virtual bool Listen(int32 MaxBacklog) override;
	virtual bool WaitForPendingConnection(bool& bHasPendingConnection, const FTimespan& WaitTime) override;
	virtual bool HasPendingData(uint32& PendingDataSize) override;
	virtual FSocket* Accept(const FString& InSocketDescription) override;
	virtual FSocket* Accept(FInternetAddr& OutAddr, const FString& InSocketDescription) override;
	virtual bool SendTo(const uint8* Data, int32 Count, int32& BytesSent, const FInternetAddr& Destination) override;
	virtual bool RecvFrom(uint8* Data, int32 BufferSize, int32& BytesRead, FInternetAddr& Source, ESocketReceiveFlags::Type Flags = ESocketReceiveFlags::None) override;
	virtual bool Wait(ESocketWaitConditions::Type Condition, FTimespan WaitTime) override;
	virtual ESocketConnectionState GetConnectionState() override;
	virtual void GetAddress(FInternetAddr& OutAddr) override;
	virtual bool GetPeerAddress(FInternetAddr& OutAddr) override;
	virtual bool SetNonBlocking(bool bIsNonBlocking = true) override;
	virtual bool SetBroadcast(bool bAllowBroadcast = true) override;
	virtual bool SetNoDelay(bool bIsNoDelay = true) override;
	virtual bool JoinMulticastGroup(const FInternetAddr& GroupAddress) override;
	virtual bool JoinMulticastGroup(const FInternetAddr& GroupAddress, const FInternetAddr& InterfaceAddress) override;
	virtual bool LeaveMulticastGroup(const FInternetAddr& GroupAddress) override;
	virtual bool LeaveMulticastGroup(const FInternetAddr& GroupAddress, const FInternetAddr& InterfaceAddress) override;
	virtual bool SetMulticastLoopback(bool bLoopback) override;
	virtual bool SetMulticastTtl(uint8 TimeToLive) override;
	virtual bool SetMulticastInterface(const FInternetAddr& InterfaceAddress) override;
	virtual bool SetReuseAddr(bool bAllowReuse = true) override;
	virtual bool SetLinger(bool bShouldLinger = true, int32 Timeout = 0) override;
	virtual bool SetRecvErr(bool bUseErrorQueue = true) override;
	virtual bool SetSendBufferSize(int32 Size, int32& NewSize) override;
	virtual bool SetReceiveBufferSize(int32 Size, int32& NewSize) override;
	virtual int32 GetPortNo() override;
	//~ End FSocket Interface

	/** Enqueues a datagram for this socket. Only called by the subsystem, under its port table lock. */
	void EnqueueDatagram(const uint8* Data, int32 Count, int32 FromPort);

private:
	struct FDatagram
	{
		TArray<uint8> Data;
		int32 FromPort = 0;
	};

	FInMemorySocketSubsystem* Subsystem = nullptr;

	/** Enqueued under the subsystem's port table lock, dequeued only by this socket's owner. */
	TQueue<FDatagram, EQueueMode::Mpsc> ReceiveQueue;

	int32 BoundPort = 0;
};

/**
 * Test-only socket subsystem that routes datagrams through in-process queues instead of the kernel, removing OS
 * loopback timing from the net test harness. Reach it through UInMemoryNetDriver.
 */
class FInMemorySocketSubsystem : public ISocketSubsystem
{
public:
	static ONLINESUBSYSTEMUTILS_API FInMemorySocketSubsystem* Get();

	//~ Begin ISocketSubsystem Interface
	virtual bool Init(FString& Error) override;
	virtual void Shutdown() override;
	virtual FSocket* CreateSocket(const FName& SocketType, const FString& SocketDescription, const FName& ProtocolName) override;
	virtual void DestroySocket(FSocket* Socket) override;
	virtual FAddressInfoResult GetAddressInfo(const TCHAR* HostName, const TCHAR* ServiceName = nullptr,
		EAddressInfoFlags QueryFlags = EAddressInfoFlags::Default,
		const FName ProtocolTypeName = NAME_None,
		ESocketType SocketType = ESocketType::SOCKTYPE_Unknown) override;
	virtual TSharedPtr<FInternetAddr> GetAddressFromString(const FString& InAddress) override;
	virtual bool RequiresChatDataBeSeparate() override;
	virtual bool RequiresEncryptedPackets() override;
	virtual bool GetHostName(FString& HostName) override;
	virtual TSharedRef<FInternetAddr> CreateInternetAddr() override;
	virtual bool HasNetworkDevice() override;
	virtual const TCHAR* GetSocketAPIName() const override;
	virtual ESocketErrors GetLastErrorCode() override;
	virtual ESocketErrors TranslateErrorCode(int32 Code) override;
	virtual bool IsSocketWaitSupported() const override;
	virtual bool GetLocalAdapterAddresses(TArray<TSharedPtr<FInternetAddr>>& OutAddresses) override;
	virtual TArray<TSharedRef<FInternetAddr>> GetLocalBindAddresses() override;
	//~ End ISocketSubsystem Interface

	/** Claims a port for the socket; 0 allocates an ephemeral one. Returns the bound port, or 0 if already in use. */
	int32 BindPort(FInMemorySocket* Socket, int32 RequestedPort);

	/** Releases a port previously claimed by BindPort. */
	void UnbindPort(FInMemorySocket* Socket, int32 Port);

	/** Synchronously enqueues into the socket bound to DestinationPort; unbound ports drop the datagram like UDP. */
	bool DeliverTo(int32 DestinationPort, const uint8* Data, int32 Count, int32 FromPort);

	void SetLastError(ESocketErrors Error);

	/** Number of currently bound ports, for leak diagnostics in tests. */
	int32 GetNumBoundPorts() const;

private:
	mutable FCriticalSection PortTableLock;

	TMap<int32, FInMemorySocket*> PortTable;

	int32 NextEphemeralPort = 49152;

	ESocketErrors LastError = SE_NO_ERROR;
};

#endif // WITH_EDITOR
