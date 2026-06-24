// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Net/NetIDVariant.h"

class UObject;
class UWorld;

namespace UE::MTF::Private
{
	UE::Net::FNetIDVariant MakeNetIDFromUObject(UObject* Object);

	UObject* ResolveUObjectFromNetIDInWorld(const UE::Net::FNetIDVariant& NetID, UWorld* TargetWorld);
}
