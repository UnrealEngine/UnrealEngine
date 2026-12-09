// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/OnlineServicesEpicCommon.h"

#define UE_API ONLINESERVICESEPICGAME_API

using IEOSPlatformHandlePtr = TSharedPtr<class IEOSPlatformHandle>;

#if WITH_ENGINE
class FSocketSubsystemEOS;
#endif

namespace UE::Online {

class FOnlineServicesEpicGame : public FOnlineServicesEpicCommon
{
public:
	using Super = FOnlineServicesEpicCommon;

	UE_API FOnlineServicesEpicGame(FName InInstanceName, FName InInstanceConfigName);
	virtual ~FOnlineServicesEpicGame() = default;

	// FOnlineServicesEpicCommon
	UE_API virtual bool PreInit() override;

	// FOnlineServicesCommon
	UE_API virtual void RegisterComponents() override;

	// IOnlineServices
	UE_API virtual void Destroy() override;
	UE_API virtual TOnlineResult<FGetResolvedConnectString> GetResolvedConnectString(FGetResolvedConnectString::Params&& Params) override;

	virtual EOnlineServices GetServicesProvider() const override { return EOnlineServices::EpicGame; }

	static const TCHAR* GetServiceConfigNameStatic() { return TEXT("EpicGame"); }

protected:
#if WITH_ENGINE
	TSharedPtr<FSocketSubsystemEOS, ESPMode::ThreadSafe> SocketSubsystem;
#endif
};

/* UE::Online */ }

#undef UE_API
