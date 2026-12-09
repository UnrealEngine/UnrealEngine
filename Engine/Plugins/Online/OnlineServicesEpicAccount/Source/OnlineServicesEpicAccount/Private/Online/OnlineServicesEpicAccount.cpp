// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/OnlineServicesEpicAccount.h"

#include "Online/AuthEpicAccount.h"
#include "Online/EpicAccountIdResolverEpicAccount.h"
#include "Online/ExternalUIEpicAccount.h"
#include "Online/OnlineServicesLog.h"
#include "Online/SocialEpicAccount.h"
#include "Online/PresenceEpicAccount.h"
#include "Online/UserInfoEpicAccount.h"
#include "Online/CommerceEpicAccount.h"

namespace UE::Online {

	FOnlineServicesEpicAccount::FOnlineServicesEpicAccount(FName InInstanceName, FName InInstanceConfigName)
		: Super(GetServiceConfigNameStatic(), InInstanceName, InInstanceConfigName)
	{
	}

	void FOnlineServicesEpicAccount::RegisterComponents()
	{
		Components.Register<FAuthEpicAccount>(*this);
		Components.Register<FCommerceEpicAccount>(*this);
		Components.Register<FEpicAccountIdResolverEpicAccount>(*this);
		Components.Register<FExternalUIEpicAccount>(*this);
		Components.Register<FPresenceEpicAccount>(*this);
		Components.Register<FSocialEpicAccount>(*this);
		Components.Register<FUserInfoEpicAccount>(*this);

		Super::RegisterComponents();
	}

	/* UE::Online */
}
