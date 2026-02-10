// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreEventSubscribers/SubsonicEventSubscriberBase.h"
#include "Engine/Engine.h"
#include "SubsonicSubsystem.h"

namespace UE::Subsonic
{
	void USubsonicEventSubscriberBase::Initialize(FSubsystemCollectionBase& Collection)
	{
		if (USubsonicSubsystem* SubsonicSubsystem = GetSubsonicSubsystem())
		{
			SubsonicSubsystem->OnEventSubscriberRegistered(this);
		}
	}

	void USubsonicEventSubscriberBase::Deinitialize()
	{
		if (USubsonicSubsystem* SubsonicSubsystem = GetSubsonicSubsystem())
		{
			SubsonicSubsystem->OnEventSubscriberUnregistered(this);
		}
	}

	USubsonicSubsystem* USubsonicEventSubscriberBase::GetSubsonicSubsystem() const
	{
		if (GEngine)
		{
			return GEngine->GetEngineSubsystem<USubsonicSubsystem>();
		}

		return nullptr;
	}
} // namespace UE::Subsonic