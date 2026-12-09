// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/OnlineServicesEOS.h"

#include "Online/AuthEOS.h"
#include "Online/EpicAccountIdResolverEOS.h"
#include "Online/EpicProductUserIdResolverEOS.h"
#include "Online/ExternalUIEpicAccount.h"
#include "Online/SocialEpicAccount.h"
#include "Online/PresenceEpicAccount.h"
#include "Online/UserInfoEOS.h"
#include "Online/CommerceEpicAccount.h"

namespace UE::Online {

FOnlineServicesEOS::FOnlineServicesEOS(FName InInstanceName, FName InInstanceConfigName)
	: Super(InInstanceName, InInstanceConfigName)
{
}

void FOnlineServicesEOS::RegisterComponents()
{
	Components.Register<FAuthEOS>(*this);
	Components.Register<FEpicAccountIdResolverEOS>(*this);
	Components.Register<FEpicProductUserIdResolverEOS>(*this);
	Components.Register<FExternalUIEpicAccount>(*this);
	Components.Register<FSocialEpicAccount>(*this);
	Components.Register<FPresenceEpicAccount>(*this);
	Components.Register<FUserInfoEOS>(*this);
	Components.Register<FCommerceEpicAccount>(*this);

	Super::RegisterComponents();
}

/* UE::Online */ }
