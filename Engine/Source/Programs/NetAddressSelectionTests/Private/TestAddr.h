// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPAddress.h"
#include "SocketSubsystem.h"
#include <catch2/catch_test_macros.hpp>

/** Returns the platform subsystem's address for the literal; fails the test if it does not parse. */
inline TSharedRef<FInternetAddr> Addr(const TCHAR* Ip, const int32 Port = 7777, const uint32 Scope = 0)
{
	TSharedRef<FInternetAddr> A = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr();
	bool bValid = false;
	A->SetIp(Ip, bValid);
	REQUIRE(bValid);
	A->SetPort(Port);
	if (Scope != 0)
	{
		A->SetScopeId(Scope);
	}
	return A;
}

/** An address of a platform relay's own protocol, as FInternetAddrEOS or FPlayFabPartyInternetAddr: no IP bytes, no IP family. */
class FRelayAddr final : public FInternetAddr
{
public:
	virtual void SetIp(uint32) override {}
	virtual void SetIp(const TCHAR*, bool& bIsValid) override { bIsValid = false; }
	virtual void GetIp(uint32& OutAddr) const override { OutAddr = 0; }
	virtual void SetPort(int32) override {}
	virtual int32 GetPort() const override { return 0; }
	virtual void SetRawIp(const TArray<uint8>&) override {}
	virtual TArray<uint8> GetRawIp() const override { return {}; }
	virtual void SetAnyAddress() override {}
	virtual void SetBroadcastAddress() override {}
	virtual void SetLoopbackAddress() override {}
	virtual FString ToString(bool) const override { return TEXT("relay-user-1"); }
	virtual uint32 GetTypeHash() const override { return 1; }
	virtual bool IsValid() const override { return true; }
	virtual TSharedRef<FInternetAddr> Clone() const override { return MakeShared<FRelayAddr>(*this); }
	virtual FName GetProtocolType() const override { return FName(TEXT("Relay")); }
};
