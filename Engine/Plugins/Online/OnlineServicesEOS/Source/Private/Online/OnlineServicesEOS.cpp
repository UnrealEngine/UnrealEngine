// Copyright Epic Games, Inc. All Rights Reserved.

#include "Online/OnlineServicesEOS.h"

#include "Online/AuthEOS.h"
#include "Online/EpicAccountIdResolverEOS.h"
#include "Online/EpicProductUserIdResolverEOS.h"
#include "Online/ExternalUIEOS.h"
#include "Online/SocialEOS.h"
#include "Online/PresenceEOS.h"
#include "Online/UserInfoEOS.h"
#include "Online/CommerceEOS.h"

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
	Components.Register<FExternalUIEOS>(*this);
	Components.Register<FSocialEOS>(*this);
	Components.Register<FPresenceEOS>(*this);
	Components.Register<FUserInfoEOS>(*this);
	Components.Register<FCommerceEOS>(*this);

	Super::RegisterComponents();
}

EOS_OnlinePlatformType EOnlinePlatformType_To_EOS_OnlinePlatformType(const EOnlinePlatformType& InType)
{
	switch (InType)
	{
	case EOnlinePlatformType::Epic:		return EOS_OPT_Epic;
	case EOnlinePlatformType::Steam:	return EOS_OPT_Steam;
	case EOnlinePlatformType::PSN:		return EOS_OPT_PSN;
	case EOnlinePlatformType::Nintendo:	return EOS_OPT_Nintendo;
	case EOnlinePlatformType::XBL:		return EOS_OPT_XBL;
	default:							checkNoEntry(); // Intentional fall-through
	case EOnlinePlatformType::Unknown:	return EOS_OPT_Unknown;
	}
}

EOnlinePlatformType EOS_OnlinePlatformType_To_EOnlinePlatformType(const EOS_OnlinePlatformType& InType)
{
	if (InType == EOS_OPT_Epic)
	{
		return EOnlinePlatformType::Epic;
	}
	else if (InType == EOS_OPT_Steam)
	{
		return EOnlinePlatformType::Steam;
	}
	else if (InType == EOS_OPT_PSN)
	{
		return EOnlinePlatformType::PSN;
	}
	else if (InType == EOS_OPT_Nintendo)
	{
		return EOnlinePlatformType::Nintendo;
	}
	else if (InType == EOS_OPT_XBL)
	{
		return EOnlinePlatformType::XBL;
	}
	else if (InType == EOS_OPT_Unknown)
	{
		return EOnlinePlatformType::Unknown;
	}
	else
	{
		checkNoEntry();
		return EOnlinePlatformType::Unknown;
	}
}

/* UE::Online */ }
