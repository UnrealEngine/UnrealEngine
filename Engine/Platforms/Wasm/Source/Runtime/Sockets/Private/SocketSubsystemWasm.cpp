// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.3): the browser has no BSD sockets (PLATFORM_HAS_BSD_SOCKETS 0).
// UE 5.9: a socket subsystem without sockets. With no subsystem registered, ISocketSubsystem::Get()
// returns null, and the default plugins call it unchecked (OnlineSubsystemNull's identity and sessions, OnlineBase's
// LAN beacon, OnlineSubsystemUtils): a content-only project trapped at start-up (memory access out of bounds). This one
// answers address queries with the loopback address and creates no sockets, so those callers see "no network".

#include "CoreMinimal.h"
#include "IPAddress.h"
#include "SocketSubsystem.h"
#include "SocketSubsystemModule.h"
#include "Sockets.h"

namespace UE::Wasm::Sockets
{
	/** An IPv4 address and port; no socket uses it */
	class FInternetAddrWasm : public FInternetAddr
	{
	public:
		virtual void SetIp(uint32 InAddr) override { Addr = InAddr; }
		virtual void SetIp(const TCHAR* InAddr, bool& bIsValid) override
		{
			TArray<FString> Parts;
			FString(InAddr).Replace(TEXT(":"), TEXT(".")).ParseIntoArray(Parts, TEXT("."));
			bIsValid = Parts.Num() == 4 || Parts.Num() == 5;
			uint32 Result = 0;
			for (int32 Index = 0; bIsValid && Index < 4; ++Index)
			{
				const int32 Byte = FCString::Atoi(*Parts[Index]);
				bIsValid = Parts[Index].IsNumeric() && Byte >= 0 && Byte <= 255;
				Result = (Result << 8) | uint32(Byte);
			}
			if (bIsValid)
			{
				Addr = Result;
				if (Parts.Num() == 5)
				{
					Port = FCString::Atoi(*Parts[4]);
				}
			}
		}
		virtual void GetIp(uint32& OutAddr) const override { OutAddr = Addr; }
		virtual void SetPort(int32 InPort) override { Port = InPort; }
		virtual int32 GetPort() const override { return Port; }
		virtual void SetRawIp(const TArray<uint8>& RawAddr) override
		{
			if (RawAddr.Num() == 4)
			{
				Addr = (uint32(RawAddr[0]) << 24) | (uint32(RawAddr[1]) << 16) | (uint32(RawAddr[2]) << 8) | uint32(RawAddr[3]);
			}
		}
		virtual TArray<uint8> GetRawIp() const override
		{
			return { uint8(Addr >> 24), uint8(Addr >> 16), uint8(Addr >> 8), uint8(Addr) };
		}
		virtual void SetAnyAddress() override { Addr = 0; }
		virtual void SetBroadcastAddress() override { Addr = 0xffffffff; }
		virtual void SetLoopbackAddress() override { Addr = 0x7f000001; }
		virtual FString ToString(bool bAppendPort) const override
		{
			FString Result = FString::Printf(TEXT("%u.%u.%u.%u"), (Addr >> 24) & 0xff, (Addr >> 16) & 0xff, (Addr >> 8) & 0xff, Addr & 0xff);
			if (bAppendPort)
			{
				Result += FString::Printf(TEXT(":%d"), Port);
			}
			return Result;
		}
		virtual uint32 GetTypeHash() const override { return HashCombine(::GetTypeHash(Addr), ::GetTypeHash(Port)); }
		virtual bool IsValid() const override { return Addr != 0; }
		virtual TSharedRef<FInternetAddr> Clone() const override { return MakeShared<FInternetAddrWasm>(*this); }

	private:
		uint32 Addr = 0;
		int32 Port = 0;
	};

	class FSocketSubsystemWasm : public ISocketSubsystem
	{
	public:
		virtual bool Init(FString& Error) override { return true; }
		virtual void Shutdown() override {}
		virtual FSocket* CreateSocket(const FName& SocketType, const FString& SocketDescription, const FName& ProtocolName) override
		{
			return nullptr;
		}
		virtual void DestroySocket(FSocket* Socket) override
		{
			delete Socket;
		}
		virtual FAddressInfoResult GetAddressInfo(const TCHAR* HostName, const TCHAR* ServiceName, EAddressInfoFlags QueryFlags,
			const FName ProtocolTypeName, ESocketType SocketType) override
		{
			FAddressInfoResult Result(HostName, ServiceName);
			bool bIsValid = false;
			TSharedRef<FInternetAddr> Addr = CreateInternetAddr();
			if (HostName == nullptr || FCString::Stricmp(HostName, TEXT("localhost")) == 0)
			{
				Addr->SetLoopbackAddress();
				bIsValid = true;
			}
			else
			{
				Addr->SetIp(HostName, bIsValid);
			}
			if (bIsValid)
			{
				if (ServiceName != nullptr)
				{
					Addr->SetPort(FCString::Atoi(ServiceName));
				}
				Result.ReturnCode = SE_NO_ERROR;
				Result.Results.Emplace(Addr, sizeof(uint32), FNetworkProtocolTypes::IPv4, SocketType);
			}
			else
			{
				Result.ReturnCode = SE_HOST_NOT_FOUND;
			}
			return Result;
		}
		virtual TSharedPtr<FInternetAddr> GetAddressFromString(const FString& InAddress) override
		{
			TSharedRef<FInternetAddr> Addr = CreateInternetAddr();
			bool bIsValid = false;
			Addr->SetIp(*InAddress, bIsValid);
			return bIsValid ? TSharedPtr<FInternetAddr>(Addr) : nullptr;
		}
		virtual bool RequiresChatDataBeSeparate() override { return false; }
		virtual bool RequiresEncryptedPackets() override { return false; }
		virtual bool GetHostName(FString& HostName) override
		{
			HostName = TEXT("localhost");
			return true;
		}
		virtual TSharedRef<FInternetAddr> CreateInternetAddr() override { return MakeShared<FInternetAddrWasm>(); }
		virtual bool HasNetworkDevice() override { return false; }
		virtual const TCHAR* GetSocketAPIName() const override { return TEXT("Wasm (no sockets)"); }
		virtual ESocketErrors GetLastErrorCode() override { return SE_ENETDOWN; }
		virtual ESocketErrors TranslateErrorCode(int32 Code) override { return SE_ENETDOWN; }
		virtual bool GetLocalAdapterAddresses(TArray<TSharedPtr<FInternetAddr>>& OutAddresses) override
		{
			TSharedRef<FInternetAddr> Addr = CreateInternetAddr();
			Addr->SetLoopbackAddress();
			OutAddresses.Add(Addr);
			return true;
		}
		virtual bool IsSocketWaitSupported() const override { return false; }
	};

	static FSocketSubsystemWasm* GSocketSubsystem = nullptr;
}

FName CreateSocketSubsystem(FSocketSubsystemModule& SocketSubsystemModule)
{
	using namespace UE::Wasm::Sockets;
	const FName SubsystemName(TEXT("Wasm"));
	GSocketSubsystem = new FSocketSubsystemWasm();
	FString Error;
	GSocketSubsystem->Init(Error);
	SocketSubsystemModule.RegisterSocketSubsystem(SubsystemName, GSocketSubsystem);
	return SubsystemName;
}

void DestroySocketSubsystem(FSocketSubsystemModule& SocketSubsystemModule)
{
	using namespace UE::Wasm::Sockets;
	SocketSubsystemModule.UnregisterSocketSubsystem(FName(TEXT("Wasm")));
	delete GSocketSubsystem;
	GSocketSubsystem = nullptr;
}
