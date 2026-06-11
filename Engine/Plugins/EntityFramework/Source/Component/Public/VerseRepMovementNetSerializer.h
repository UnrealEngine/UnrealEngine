// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Iris/Serialization/NetSerializer.h"
#include "VerseRepMovementNetSerializer.generated.h"

USTRUCT()
struct FVerseRepMovementNetSerializerConfig : public FNetSerializerConfig
{
	GENERATED_BODY()
};

namespace UE::Net
{

UE_NET_DECLARE_SERIALIZER(FVerseRepMovementNetSerializer, COMPONENT_API);

}
