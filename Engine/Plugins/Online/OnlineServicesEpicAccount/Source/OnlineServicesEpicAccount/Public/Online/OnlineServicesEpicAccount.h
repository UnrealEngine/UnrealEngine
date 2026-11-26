// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Online/OnlineServicesEpicCommon.h"

#define UE_API ONLINESERVICESEPICACCOUNT_API

using IEOSPlatformHandlePtr = TSharedPtr<class IEOSPlatformHandle>;

namespace UE::Online {

class FOnlineServicesEpicAccount : public FOnlineServicesEpicCommon
{
public:
	using Super = FOnlineServicesEpicCommon;

	UE_API FOnlineServicesEpicAccount(FName InInstanceName, FName InInstanceConfigName);
	virtual ~FOnlineServicesEpicAccount() = default;

	UE_API virtual void RegisterComponents() override;
	virtual EOnlineServices GetServicesProvider() const override { return EOnlineServices::EpicAccount; }

	static const TCHAR* GetServiceConfigNameStatic() { return TEXT("EpicAccount"); }
};

/* UE::Online */ }

#undef UE_API
