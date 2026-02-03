// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "UObject/Interface.h"
#include "SubsonicHandles.h"

#include "SubsonicEventSystemInterface.generated.h"

// Interface for all subscribers that respond to Subsonic events.
UINTERFACE(MinimalAPI, BlueprintType, meta = (DisplayName = "Subsonic Event System Interface", CannotImplementInterfaceInBlueprint))
class USubsonicEventSystemInterface : public UInterface
{
	GENERATED_BODY()
};

class ISubsonicEventSystemInterface : public IInterface
{
	GENERATED_BODY()

public:
	virtual void OnEventPreExecute(const UE::Subsonic::FEventHandle& InHandle) = 0;
	virtual void OnEventPostExecute(const UE::Subsonic::FEventHandle& InHandle) = 0;

	virtual void OnCollectionRegistered(const UE::Subsonic::FCollectionHandle& InEvent) = 0;
	virtual void OnCollectionUnregistered(const UE::Subsonic::FCollectionHandle& InEvent) = 0;
};
