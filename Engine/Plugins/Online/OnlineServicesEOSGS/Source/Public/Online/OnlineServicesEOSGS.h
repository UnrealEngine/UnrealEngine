// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Online/OnlineServicesEpicCommon.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_sdk.h"

#if WITH_ENGINE
class FSocketSubsystemEOS;
#endif

using IEOSPlatformHandlePtr = TSharedPtr<class IEOSPlatformHandle>;

namespace UE::Online {

using IPlayerReportsPtr = TSharedPtr<class IPlayerReports>;
using IPlayerSanctionsPtr = TSharedPtr<class IPlayerSanctions>;

class ONLINESERVICESEOSGS_API FOnlineServicesEOSGS : public FOnlineServicesEpicCommon
{
public:
	using Super = FOnlineServicesEpicCommon;

	FOnlineServicesEOSGS(FName InstanceName, FName InstanceConfigName);
	virtual ~FOnlineServicesEOSGS() = default;

	virtual bool PreInit() override;
	virtual void Destroy() override;
	virtual void RegisterComponents() override;
	virtual TOnlineResult<FGetResolvedConnectString> GetResolvedConnectString(FGetResolvedConnectString::Params&& Params) override;
	virtual EOnlineServices GetServicesProvider() const override { return EOnlineServices::Epic; }

	IPlayerReportsPtr GetPlayerReportsInterface();
	IPlayerSanctionsPtr GetPlayerSanctionsInterface(); 

	UE_DEPRECATED(5.5, "Please call GetServiceConfigNameStatic instead")
	static const TCHAR* GetConfigNameStatic() { return GetServiceConfigNameStatic(); }
	static const TCHAR* GetServiceConfigNameStatic() { return TEXT("EOS"); }

protected:
	virtual void FlushTick(float DeltaSeconds) override;

	void WarnIfEncryptionKeyMissing(const FString& InterfaceName) const;

#if WITH_ENGINE
	TSharedPtr<FSocketSubsystemEOS, ESPMode::ThreadSafe> SocketSubsystem;
#endif
};

/* UE::Online */ }
