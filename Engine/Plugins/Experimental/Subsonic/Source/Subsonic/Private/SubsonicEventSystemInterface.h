// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "UObject/Interface.h"
#include "SubsonicExecutor.h"

#include "SubsonicEventSystemInterface.generated.h"

namespace UE::Subsonic
{
	// Interface for all subscribers that respond to Subsonic events.
	UINTERFACE(MinimalAPI, BlueprintType, meta = (DisplayName = "Subsonic Event Subscriber Interface", CannotImplementInterfaceInBlueprint))
	class USubsonicEventSubscriberInterface : public UInterface
	{
		GENERATED_BODY()
	};

	class ISubsonicEventSubscriberInterface : public IInterface
	{
		GENERATED_BODY()

	public:
		virtual void OnCollectionRegistered(const FCollectionHandle& InCollection) { }
		virtual void OnCollectionUnregistered(const FCollectionHandle& InCollection) { }

		virtual void OnEventPreExecute(const FSubsonicExecutor& InExecutor, const FEventHandle& InHandle) { }
		virtual void OnEventPostExecute(const FSubsonicExecutor& InExecutor, const FEventHandle& InHandle) { }

		virtual void OnExecutorRegistered(const FSubsonicExecutor& InExecutor) { }
		virtual void OnExecutorUnregistered(const FSubsonicExecutor& InExecutor) { }
	};
} // namespace UE::Subsonic