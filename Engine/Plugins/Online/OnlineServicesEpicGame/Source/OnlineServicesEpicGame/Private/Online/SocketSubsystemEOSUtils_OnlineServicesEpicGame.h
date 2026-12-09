// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_ENGINE

#include "SocketSubsystemEOSUtils.h"

namespace UE::Online {

class FOnlineServicesEpicGame;

class FSocketSubsystemEOSUtils_OnlineServicesEpicGame : public ISocketSubsystemEOSUtils
{
public:
	FSocketSubsystemEOSUtils_OnlineServicesEpicGame(FOnlineServicesEpicGame& InServicesEOS);
	virtual ~FSocketSubsystemEOSUtils_OnlineServicesEpicGame();

#if WITH_EOS_P2P
	virtual EOS_ProductUserId GetLocalUserId() override;
#endif // WITH_EOS_P2P
	virtual FString GetSessionId() override;
	virtual FName GetSubsystemInstanceName() override;
	virtual bool IsLoggedIn() override;

private:
	FOnlineServicesEpicGame& ServicesEpicGame;
};

/* UE::Online */}

#endif // WITH_ENGINE
