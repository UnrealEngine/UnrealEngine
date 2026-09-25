// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/InMemorySocketSubsystem.h"

#include "HAL/PlatformProcess.h"
#include "Misc/Char.h"
#include "Misc/CString.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "SocketSubsystemModule.h"

#if WITH_EDITOR

namespace UE::Net::Private
{
	// 127.0.0.1 in host byte order, the address every in-memory socket reports
	static constexpr uint32 InMemoryLoopbackIp = 0x7f000001;

	// Strict digits-only parse into [0, MaxValue]; rejects signs, whitespace, decimals and overflow
	static bool ParseStrictNumber(const FString& NumberString, int32 MaxValue, int32& OutValue)
	{
		if (NumberString.IsEmpty() || NumberString.Len() > 6)
		{
			return false;
		}

		for (const TCHAR Char : NumberString)
		{
			if (!FChar::IsDigit(Char))
			{
				return false;
			}
		}

		OutValue = FCString::Atoi(*NumberString);
		return OutValue <= MaxValue;
	}
}

//------------------------------------------------------------------------
// FInternetAddrInMemory
//------------------------------------------------------------------------

void FInternetAddrInMemory::SetIp(uint32 InAddr)
{
	Ip = InAddr;
}

void FInternetAddrInMemory::SetIp(const TCHAR* InAddr, bool& bIsValid)
{
	bIsValid = false;

	// Tolerate an appended port so ToString(true) output can round-trip through here
	const FString AddressString(InAddr);
	FString IpString = AddressString;
	FString PortString;
	AddressString.Split(TEXT(":"), &IpString, &PortString);

	TArray<FString> Octets;
	IpString.ParseIntoArray(Octets, TEXT("."), false /*bCullEmpty*/);
	if (Octets.Num() != 4)
	{
		return;
	}

	uint32 NewIp = 0;
	for (const FString& Octet : Octets)
	{
		int32 OctetValue = 0;
		if (!UE::Net::Private::ParseStrictNumber(Octet, 255, OctetValue))
		{
			return;
		}

		NewIp = (NewIp << 8) | uint32(OctetValue);
	}

	int32 NewPort = Port;
	if (!PortString.IsEmpty() && !UE::Net::Private::ParseStrictNumber(PortString, 65535, NewPort))
	{
		return;
	}

	Ip = NewIp;
	Port = NewPort;
	bIsValid = true;
}

void FInternetAddrInMemory::GetIp(uint32& OutAddr) const
{
	OutAddr = Ip;
}

void FInternetAddrInMemory::SetPort(int32 InPort)
{
	Port = InPort;
}

int32 FInternetAddrInMemory::GetPort() const
{
	return Port;
}

void FInternetAddrInMemory::SetRawIp(const TArray<uint8>& RawAddr)
{
	if (RawAddr.Num() == 4)
	{
		Ip = (uint32(RawAddr[0]) << 24) | (uint32(RawAddr[1]) << 16) | (uint32(RawAddr[2]) << 8) | uint32(RawAddr[3]);
	}
}

TArray<uint8> FInternetAddrInMemory::GetRawIp() const
{
	return { uint8(Ip >> 24), uint8(Ip >> 16), uint8(Ip >> 8), uint8(Ip) };
}

void FInternetAddrInMemory::SetAnyAddress()
{
	Ip = 0;
	Port = 0;
}

void FInternetAddrInMemory::SetBroadcastAddress()
{
	Ip = 0xffffffff;
	Port = 0;
}

void FInternetAddrInMemory::SetLoopbackAddress()
{
	Ip = UE::Net::Private::InMemoryLoopbackIp;
	Port = 0;
}

FString FInternetAddrInMemory::ToString(bool bAppendPort) const
{
	const FString AddressString = FString::Printf(TEXT("%u.%u.%u.%u"), (Ip >> 24) & 0xff, (Ip >> 16) & 0xff, (Ip >> 8) & 0xff, Ip & 0xff);
	return bAppendPort ? FString::Printf(TEXT("%s:%d"), *AddressString, Port) : AddressString;
}

uint32 FInternetAddrInMemory::GetTypeHash() const
{
	return HashCombine(::GetTypeHash(Ip), ::GetTypeHash(Port));
}

bool FInternetAddrInMemory::IsValid() const
{
	return Ip != 0 || Port != 0;
}

TSharedRef<FInternetAddr> FInternetAddrInMemory::Clone() const
{
	TSharedRef<FInternetAddrInMemory> NewAddress = MakeShared<FInternetAddrInMemory>();
	NewAddress->Ip = Ip;
	NewAddress->Port = Port;
	return NewAddress;
}

FName FInternetAddrInMemory::GetProtocolType() const
{
	return FNetworkProtocolTypes::IPv4;
}

//------------------------------------------------------------------------
// FInMemorySocket
//------------------------------------------------------------------------

FInMemorySocket::FInMemorySocket(FInMemorySocketSubsystem* InSubsystem, const FString& InSocketDescription)
	: FSocket(SOCKTYPE_Datagram, InSocketDescription, FNetworkProtocolTypes::IPv4)
	, Subsystem(InSubsystem)
{
}

FInMemorySocket::~FInMemorySocket()
{
	Close();
}

bool FInMemorySocket::Shutdown(ESocketShutdownMode Mode)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return false;
}

bool FInMemorySocket::Close()
{
	if (BoundPort != 0)
	{
		Subsystem->UnbindPort(this, BoundPort);
		BoundPort = 0;
	}

	ReceiveQueue.Empty();
	return true;
}

bool FInMemorySocket::Bind(const FInternetAddr& Addr)
{
	// BindNextPort retries with new ports on the same socket, so release any previous claim first
	if (BoundPort != 0)
	{
		Subsystem->UnbindPort(this, BoundPort);
		BoundPort = 0;
	}

	BoundPort = Subsystem->BindPort(this, Addr.GetPort());
	return BoundPort != 0;
}

bool FInMemorySocket::Connect(const FInternetAddr& Addr)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return false;
}

bool FInMemorySocket::Listen(int32 MaxBacklog)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return false;
}

bool FInMemorySocket::WaitForPendingConnection(bool& bHasPendingConnection, const FTimespan& WaitTime)
{
	bHasPendingConnection = false;
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return false;
}

bool FInMemorySocket::HasPendingData(uint32& PendingDataSize)
{
	PendingDataSize = 0;

	if (const FDatagram* Front = ReceiveQueue.Peek())
	{
		PendingDataSize = uint32(Front->Data.Num());
		return true;
	}

	return false;
}

FSocket* FInMemorySocket::Accept(const FString& InSocketDescription)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return nullptr;
}

FSocket* FInMemorySocket::Accept(FInternetAddr& OutAddr, const FString& InSocketDescription)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return nullptr;
}

bool FInMemorySocket::SendTo(const uint8* Data, int32 Count, int32& BytesSent, const FInternetAddr& Destination)
{
	// Deliver synchronously. An unbound destination drops the datagram, matching UDP semantics.
	Subsystem->DeliverTo(Destination.GetPort(), Data, Count, BoundPort);
	BytesSent = Count;
	return true;
}

bool FInMemorySocket::RecvFrom(uint8* Data, int32 BufferSize, int32& BytesRead, FInternetAddr& Source, ESocketReceiveFlags::Type Flags)
{
	BytesRead = 0;

	const FDatagram* Front = ReceiveQueue.Peek();
	if (Front == nullptr)
	{
		Subsystem->SetLastError(SE_EWOULDBLOCK);
		return false;
	}

	BytesRead = FMath::Min(BufferSize, Front->Data.Num());
	FMemory::Memcpy(Data, Front->Data.GetData(), BytesRead);

	Source.SetIp(UE::Net::Private::InMemoryLoopbackIp);
	Source.SetPort(Front->FromPort);

	if (Flags != ESocketReceiveFlags::Peek)
	{
		ReceiveQueue.Pop();
	}

	return true;
}

bool FInMemorySocket::Wait(ESocketWaitConditions::Type Condition, FTimespan WaitTime)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return false;
}

ESocketConnectionState FInMemorySocket::GetConnectionState()
{
	return SCS_NotConnected;
}

void FInMemorySocket::GetAddress(FInternetAddr& OutAddr)
{
	OutAddr.SetLoopbackAddress();
	OutAddr.SetPort(BoundPort);
}

bool FInMemorySocket::GetPeerAddress(FInternetAddr& OutAddr)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return false;
}

bool FInMemorySocket::SetNonBlocking(bool bIsNonBlocking)
{
	return true;
}

bool FInMemorySocket::SetBroadcast(bool bAllowBroadcast)
{
	return true;
}

bool FInMemorySocket::SetNoDelay(bool bIsNoDelay)
{
	return true;
}

bool FInMemorySocket::JoinMulticastGroup(const FInternetAddr& GroupAddress)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return false;
}

bool FInMemorySocket::JoinMulticastGroup(const FInternetAddr& GroupAddress, const FInternetAddr& InterfaceAddress)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return false;
}

bool FInMemorySocket::LeaveMulticastGroup(const FInternetAddr& GroupAddress)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return false;
}

bool FInMemorySocket::LeaveMulticastGroup(const FInternetAddr& GroupAddress, const FInternetAddr& InterfaceAddress)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return false;
}

bool FInMemorySocket::SetMulticastLoopback(bool bLoopback)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return false;
}

bool FInMemorySocket::SetMulticastTtl(uint8 TimeToLive)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return false;
}

bool FInMemorySocket::SetMulticastInterface(const FInternetAddr& InterfaceAddress)
{
	Subsystem->SetLastError(SE_EOPNOTSUPP);
	return false;
}

bool FInMemorySocket::SetReuseAddr(bool bAllowReuse)
{
	return true;
}

bool FInMemorySocket::SetLinger(bool bShouldLinger, int32 Timeout)
{
	return true;
}

bool FInMemorySocket::SetRecvErr(bool bUseErrorQueue)
{
	return true;
}

bool FInMemorySocket::SetSendBufferSize(int32 Size, int32& NewSize)
{
	NewSize = Size;
	return true;
}

bool FInMemorySocket::SetReceiveBufferSize(int32 Size, int32& NewSize)
{
	NewSize = Size;
	return true;
}

int32 FInMemorySocket::GetPortNo()
{
	return BoundPort;
}

void FInMemorySocket::EnqueueDatagram(const uint8* Data, int32 Count, int32 FromPort)
{
	FDatagram Datagram;
	Datagram.Data.Append(Data, Count);
	Datagram.FromPort = FromPort;
	ReceiveQueue.Enqueue(MoveTemp(Datagram));
}

//------------------------------------------------------------------------
// FInMemorySocketSubsystem
//------------------------------------------------------------------------

FInMemorySocketSubsystem* FInMemorySocketSubsystem::Get()
{
	static FInMemorySocketSubsystem* Singleton = []()
	{
		static FInMemorySocketSubsystem Instance;

		// Best-effort debug registration; the registry never owns it and its shutdown only calls the no-op Shutdown()
		if (FSocketSubsystemModule* SocketSubsystemModule = FModuleManager::GetModulePtr<FSocketSubsystemModule>("Sockets"))
		{
			SocketSubsystemModule->RegisterSocketSubsystem(GetSubsystemName(), &Instance);
		}

		return &Instance;
	}();

	return Singleton;
}

FName FInMemorySocketSubsystem::GetSubsystemName()
{
	static const FName SubsystemName("InMemory");
	return SubsystemName;
}

bool FInMemorySocketSubsystem::Init(FString& Error)
{
	return true;
}

void FInMemorySocketSubsystem::Shutdown()
{
}

FSocket* FInMemorySocketSubsystem::CreateSocket(const FName& SocketType, const FString& SocketDescription, const FName& ProtocolName)
{
	if (SocketType != NAME_DGram)
	{
		SetLastError(SE_ESOCKTNOSUPPORT);
		return nullptr;
	}

	return new FInMemorySocket(this, SocketDescription);
}

void FInMemorySocketSubsystem::DestroySocket(FSocket* Socket)
{
	if (Socket != nullptr)
	{
		Socket->Close();
		delete Socket;
	}
}

FAddressInfoResult FInMemorySocketSubsystem::GetAddressInfo(const TCHAR* HostName, const TCHAR* ServiceName,
	EAddressInfoFlags QueryFlags, const FName ProtocolTypeName, ESocketType SocketType)
{
	FAddressInfoResult Result(HostName, ServiceName);

	// Numeric-only resolution, there is no name service behind this subsystem
	FString AddressString(HostName ? HostName : TEXT(""));
	if (AddressString.IsEmpty() && EnumHasAnyFlags(QueryFlags, EAddressInfoFlags::BindableAddress))
	{
		AddressString = TEXT("0.0.0.0");
	}

	TSharedPtr<FInternetAddr> Address = GetAddressFromString(AddressString);
	if (Address.IsValid())
	{
		if (ServiceName != nullptr && FCString::IsNumeric(ServiceName))
		{
			Address->SetPort(FCString::Atoi(ServiceName));
		}

		Result.ReturnCode = SE_NO_ERROR;
		Result.Results.Emplace(Address.ToSharedRef(), SIZE_T(0), FName(FNetworkProtocolTypes::IPv4), SOCKTYPE_Datagram);
	}
	else
	{
		Result.ReturnCode = SE_HOST_NOT_FOUND;
	}

	return Result;
}

TSharedPtr<FInternetAddr> FInMemorySocketSubsystem::GetAddressFromString(const FString& InAddress)
{
	TSharedRef<FInternetAddrInMemory> Address = MakeShared<FInternetAddrInMemory>();

	bool bIsValid = false;
	Address->SetIp(*InAddress, bIsValid);
	if (!bIsValid)
	{
		SetLastError(SE_HOST_NOT_FOUND);
		return nullptr;
	}

	return Address;
}

bool FInMemorySocketSubsystem::RequiresChatDataBeSeparate()
{
	return false;
}

bool FInMemorySocketSubsystem::RequiresEncryptedPackets()
{
	return false;
}

bool FInMemorySocketSubsystem::GetHostName(FString& HostName)
{
	HostName = FPlatformProcess::ComputerName();
	return true;
}

TSharedRef<FInternetAddr> FInMemorySocketSubsystem::CreateInternetAddr()
{
	return MakeShared<FInternetAddrInMemory>();
}

bool FInMemorySocketSubsystem::HasNetworkDevice()
{
	return true;
}

const TCHAR* FInMemorySocketSubsystem::GetSocketAPIName() const
{
	return TEXT("InMemory");
}

ESocketErrors FInMemorySocketSubsystem::GetLastErrorCode()
{
	return LastError;
}

ESocketErrors FInMemorySocketSubsystem::TranslateErrorCode(int32 Code)
{
	return static_cast<ESocketErrors>(Code);
}

bool FInMemorySocketSubsystem::IsSocketWaitSupported() const
{
	return false;
}

bool FInMemorySocketSubsystem::GetLocalAdapterAddresses(TArray<TSharedPtr<FInternetAddr>>& OutAddresses)
{
	TSharedRef<FInternetAddr> Loopback = CreateInternetAddr();
	Loopback->SetLoopbackAddress();
	OutAddresses.Add(Loopback);
	return true;
}

TArray<TSharedRef<FInternetAddr>> FInMemorySocketSubsystem::GetLocalBindAddresses()
{
	TSharedRef<FInternetAddr> AnyAddress = CreateInternetAddr();
	AnyAddress->SetAnyAddress();

	TArray<TSharedRef<FInternetAddr>> Addresses;
	Addresses.Add(AnyAddress);
	return Addresses;
}

int32 FInMemorySocketSubsystem::BindPort(FInMemorySocket* Socket, int32 RequestedPort)
{
	if (RequestedPort < 0 || RequestedPort > 65535)
	{
		SetLastError(SE_EADDRNOTAVAIL);
		return 0;
	}

	FScopeLock Lock(&PortTableLock);

	int32 PortToBind = RequestedPort;
	if (PortToBind == 0)
	{
		constexpr int32 FirstEphemeralPort = 49152;
		constexpr int32 LastEphemeralPort = 65535;
		constexpr int32 EphemeralPortCount = LastEphemeralPort - FirstEphemeralPort + 1;

		for (int32 Attempt = 0; Attempt < EphemeralPortCount; ++Attempt)
		{
			const int32 Candidate = FirstEphemeralPort + ((NextEphemeralPort - FirstEphemeralPort + Attempt) % EphemeralPortCount);
			if (!PortTable.Contains(Candidate))
			{
				PortToBind = Candidate;
				NextEphemeralPort = FirstEphemeralPort + ((Candidate - FirstEphemeralPort + 1) % EphemeralPortCount);
				break;
			}
		}

		if (PortToBind == 0)
		{
			LastError = SE_EADDRINUSE;
			return 0;
		}
	}
	else if (PortTable.Contains(PortToBind))
	{
		LastError = SE_EADDRINUSE;
		return 0;
	}

	PortTable.Add(PortToBind, Socket);
	return PortToBind;
}

void FInMemorySocketSubsystem::UnbindPort(FInMemorySocket* Socket, int32 Port)
{
	FScopeLock Lock(&PortTableLock);

	if (FInMemorySocket* const* BoundSocket = PortTable.Find(Port); BoundSocket && *BoundSocket == Socket)
	{
		PortTable.Remove(Port);
	}
}

bool FInMemorySocketSubsystem::DeliverTo(int32 DestinationPort, const uint8* Data, int32 Count, int32 FromPort)
{
	// The lock also keeps the destination socket alive for the enqueue, since unbinding takes it too
	FScopeLock Lock(&PortTableLock);

	if (FInMemorySocket* const* DestinationSocket = PortTable.Find(DestinationPort))
	{
		(*DestinationSocket)->EnqueueDatagram(Data, Count, FromPort);
		return true;
	}

	return false;
}

void FInMemorySocketSubsystem::SetLastError(ESocketErrors Error)
{
	LastError = Error;
}

int32 FInMemorySocketSubsystem::GetNumBoundPorts() const
{
	FScopeLock Lock(&PortTableLock);
	return PortTable.Num();
}

#endif // WITH_EDITOR
