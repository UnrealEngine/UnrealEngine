// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <atomic>
#include "Async/Future.h"
#include "Containers/Queue.h"
#include "HAL/PlatformTime.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "Templates/Function.h"
#include "Tests/OnlineBeaconUnitTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

class FOnlineBeaconUnitTestSocketSubsystem;

class FInternetAddrBeaconUnitTest : public FInternetAddr
{
public:

	FInternetAddrBeaconUnitTest()
	{
	}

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
	virtual bool operator==(const FInternetAddr& Other) const override;
	virtual bool CompareEndpoints(const FInternetAddr& Other) const override;
	virtual uint32 GetTypeHash() const override;
	virtual bool IsValid() const override;
	virtual TSharedRef<FInternetAddr> Clone() const override;
	virtual FName GetProtocolType() const override
	{
		return Protocol;
	}
	//~ End FInternetAddr Interface

	void SetProtocolType(const FName& InProtocol)
	{
		Protocol = InProtocol;
	}

	bool operator==(const FInternetAddrBeaconUnitTest& Other) const
	{
		return Other.Port == Port;
	}
	bool operator!=(const FInternetAddrBeaconUnitTest& Other) const
	{
		return !(FInternetAddrBeaconUnitTest::operator==(Other));
	}

	friend uint32 GetTypeHash(const FInternetAddrBeaconUnitTest& A)
	{
		return A.GetTypeHash();
	}

private:
	static constexpr int32 InvalidPort = 0;
	int32 Port = InvalidPort;
	// Routing and equality are by port only; the family tells endpoints apart for address resolution tests.
	FName Protocol;
};

struct FUnitTestNetworkPacket
{
	static constexpr int32 MaxPacketSize = 65535;

	FInternetAddrBeaconUnitTest FromAddr;
	FInternetAddrBeaconUnitTest ToAddr;
	TArray<uint8> Data;
};

class FSocketBeaconUnitTest : public FSocket
{
public:
	FSocketBeaconUnitTest(ESocketType InSocketType, const FString& InSocketDescription, const FName& InSocketProtocol, const TSharedRef<FOnlineBeaconUnitTestSocketSubsystem>& InSubsystem);
	virtual ~FSocketBeaconUnitTest();

	//~ Begin FSocket Interface
	virtual bool Shutdown(ESocketShutdownMode Mode) override;
	virtual bool Close() override;
	virtual bool Bind(const FInternetAddr& Addr) override;
	virtual bool Connect(const FInternetAddr& Addr) override;
	virtual bool Listen(int32 MaxBacklog) override;
	virtual bool WaitForPendingConnection(bool& bHasPendingConnection, const FTimespan& WaitTime) override;
	virtual bool HasPendingData(uint32& PendingDataSize) override;
	virtual class FSocket* Accept(const FString& InSocketDescription) override;
	virtual class FSocket* Accept(FInternetAddr& OutAddr, const FString& InSocketDescription) override;
	virtual bool SendTo(const uint8* Data, int32 Count, int32& BytesSent, const FInternetAddr& Destination) override;
	virtual bool Send(const uint8* Data, int32 Count, int32& BytesSent) override;
	virtual bool RecvFrom(uint8* Data, int32 BufferSize, int32& BytesRead, FInternetAddr& Source, ESocketReceiveFlags::Type Flags = ESocketReceiveFlags::None) override;
	virtual bool Recv(uint8* Data, int32 BufferSize, int32& BytesRead, ESocketReceiveFlags::Type Flags = ESocketReceiveFlags::None) override;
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

	void SetUnitTestFlags(BeaconUnitTest::ESocketFlags UnitTestFlags);
	void FlushSendBuffer();

	/** Reference to our subsystem */
	TWeakPtr<FOnlineBeaconUnitTestSocketSubsystem> WeakSocketSubsystem;

	/** Our local address; session/port will be invalid when not bound */
	FInternetAddrBeaconUnitTest LocalAddress;

	/** Counts the datagrams this socket has sent that ClientRecvErrorByProtocol has yet to answer with an error. */
	int32 NumSendsAwaitingRecvError = 0;

	BeaconUnitTest::ESocketFlags UnitTestFlags = BeaconUnitTest::ESocketFlags::Default;

	TQueue<FUnitTestNetworkPacket> SendBuffer;
	TQueue<FUnitTestNetworkPacket> ReceiveBuffer;

	/** Shutdown sets it to end a Wait in progress on another thread. */
	std::atomic<bool> bReadShutdown = false;
};

class FOnlineBeaconUnitTestSocketSubsystem : public ISocketSubsystem, public TSharedFromThis<FOnlineBeaconUnitTestSocketSubsystem>
{
public:
	FOnlineBeaconUnitTestSocketSubsystem();
	virtual ~FOnlineBeaconUnitTestSocketSubsystem();

	static FOnlineBeaconUnitTestSocketSubsystem* Get();

	//~ Begin ISocketSubsystem Interface
	virtual bool Init(FString& Error) override;
	virtual void Shutdown() override;
	virtual FSocket* CreateSocket(const FName& SocketType, const FString& SocketDescription, const FName& ProtocolName) override;
	virtual void DestroySocket(class FSocket* Socket) override;
	virtual FAddressInfoResult GetAddressInfo(const TCHAR* HostName, const TCHAR* ServiceName = nullptr,
		EAddressInfoFlags QueryFlags = EAddressInfoFlags::Default,
		const FName ProtocolTypeName = NAME_None,
		ESocketType SocketType = ESocketType::SOCKTYPE_Unknown) override;
	virtual TSharedPtr<FInternetAddr> GetAddressFromString(const FString& IPAddress) override;
	virtual void GetAddressInfoAsync(FAsyncGetAddressInfoCallback Callback, const TCHAR* HostName, const TCHAR* ServiceName = nullptr,
		EAddressInfoFlags QueryFlags = EAddressInfoFlags::Default, const FName ProtocolTypeName = NAME_None,
		ESocketType SocketType = ESocketType::SOCKTYPE_Unknown) override;
	virtual class FResolveInfo* GetHostByName(const ANSICHAR* HostName) override;
	virtual bool RequiresChatDataBeSeparate() override;
	virtual bool RequiresEncryptedPackets() override;
	virtual bool GetHostName(FString& HostName) override;
	virtual TSharedRef<FInternetAddr> CreateInternetAddr() override;
	virtual TSharedRef<FInternetAddr> CreateInternetAddr(const FName ProtocolType) override;
	virtual bool HasNetworkDevice() override;
	virtual const TCHAR* GetSocketAPIName() const override;
	virtual ESocketErrors GetLastErrorCode() override;
	virtual ESocketErrors TranslateErrorCode(int32 Code) override;
	virtual bool GetLocalAdapterAddresses(TArray<TSharedPtr<FInternetAddr> >& OutAdresses) override;
	virtual TArray<TSharedRef<FInternetAddr>> GetLocalBindAddresses() override;
	virtual bool IsSocketWaitSupported() const override;
	//~ End ISocketSubsystem Interface

	void SetLastSocketError(const ESocketErrors NewSocketError);

	void DispatchTestPacket(FUnitTestNetworkPacket&& Packet);

	void FlushSendBuffers();

	/*
	 * Bind the socket to the requested test address. If the port is unset an ephemeral port will be bound.
	 * Once bound, the socket will be flushed for pending IO when Flush is called.
	 * Returns the resolved address.
	 */
	FInternetAddrBeaconUnitTest BindSocket(FSocketBeaconUnitTest* Socket, const FInternetAddrBeaconUnitTest& RequestedAddress);

	/** Test connections keep address resolution instead of synthesizing one address, and bind one socket per family. */
	bool bAddressResolution = false;

	/** One-way delivery delay for packets to addresses of this family; unlisted families deliver on the flush that sends them. */
	TMap<FName, double> DeliveryDelaySecondsByProtocol;

	/** Drops this many packets to addresses of this family before delivering as usual: lost datagrams. */
	TMap<FName, int32> DropPacketsByProtocol;

	/** The clock the delivery delays run on; a test installs the clock its ticks advance so the delays count ticks, not wall time. */
	TFunction<double()> Now = []() { return FPlatformTime::Seconds(); };

	/** The family a hostname resolves to; when unset, a hostname resolves to one address per family, like a dual-stack host. */
	TOptional<FName> HostnameFamily;

	/** The one family address resolution binds a socket for (net.DisableIPv6=1 binds IPv4 alone); when unset, it binds one per family. */
	TOptional<FName> BindFamily;

	/** Whether sockets support Wait (IsSocketWaitSupported), which a net driver's receive thread needs; clearing it ends any Wait in progress. */
	std::atomic<bool> bSocketWait = false;

	/** Answers GetAddressInfoAsync from a thread pool task, as a platform's lookup does; when false, the caller's thread answers within the call. */
	bool bAsyncLookupOffThread = false;

	/**
	 * RecvFrom on a client socket of this family fails with the error once per datagram the socket has sent, which is how a socket reports
	 * ICMP unreachable errors. Client sockets are the ones bound to an ephemeral port. Unlisted families receive as usual.
	 */
	TMap<FName, ESocketErrors> ClientRecvErrorByProtocol;

	/** The number of errors ClientRecvErrorByProtocol still reports for a family. A family not listed here has no limit. */
	TMap<FName, int32> ClientRecvErrorLimitByProtocol;

	/** Counts the datagrams that client sockets have sent to each family. */
	TMap<FName, int32> ClientSendsByProtocol;

	int32 NumDelayedPackets() const { return DelayedPackets.Num(); }
	/** Counts the delayed packets addressed to this family. */
	int32 NumDelayedPackets(FName Protocol) const;

	/** Counts the sockets bound to an ephemeral port that still exist: the harness's client sockets, which a driver releases when it is destroyed. */
	int32 NumEphemeralPortSockets() const;

	/** Returns the ephemeral ports that sockets of this family hold: a client driver's bind socket and a race's own sockets. */
	TArray<int32> GetEphemeralPorts(FName Protocol) const;

	/** Whether the port is one AllocateEphemeralPort hands out to a socket bound without one, as the harness's clients are. */
	static bool IsEphemeralPort(const int32 Port) { return Port >= EphemeralPortStart; }

private:

	struct FSocketInfo
	{
		TSharedPtr<FSocketBeaconUnitTest> Socket;
		FInternetAddrBeaconUnitTest BoundAddress;
		bool bDestroyPendingFlush = false;
	};

	struct FDelayedPacket
	{
		double DeliverTime = 0.0;
		FUnitTestNetworkPacket Packet;
	};

	int32 AllocateEphemeralPort();
	void DestroySocket(class FSocket* Socket, bool bFlushTransmit);
	void UnbindSocket(FSocketInfo& SocketInfo);
	void DeliverTestPacket(FUnitTestNetworkPacket&& Packet);

	FSocketInfo* FindUnitTestSocketInfo(const FSocket* Socket);
	const FSocketInfo* FindUnitTestSocketInfo(const FSocket* Socket) const;
	FSocketInfo* FindUnitTestSocketInfo(const FInternetAddrBeaconUnitTest& Address);
	const FSocketInfo* FindUnitTestSocketInfo(const FInternetAddrBeaconUnitTest& Address) const;

	static FOnlineBeaconUnitTestSocketSubsystem* Singleton;
	TArray<FSocketInfo> Sockets;
	TArray<FDelayedPacket> DelayedPackets;
	/** The off-thread lookup in flight, if any; Shutdown waits for it. */
	TFuture<void> PendingLookup;

	// Start assignment outside of normal port range.
	static constexpr int32 EphemeralPortStart = 65536;
	int32 NextEphemeralPort = EphemeralPortStart;
};

#endif /* WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR */
