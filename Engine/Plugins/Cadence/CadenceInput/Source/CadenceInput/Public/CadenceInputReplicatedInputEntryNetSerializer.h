// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Iris/Serialization/NetSerializer.h"

#include "CadenceInputReplicatedInputEntryNetSerializer.generated.h"

USTRUCT()
struct FVerseReplicatedInputEntryNetSerializerConfig : public FNetSerializerConfig
{
	GENERATED_BODY()
};

namespace UE::Net
{

UE_NET_DECLARE_SERIALIZER(FVerseReplicatedInputEntryNetSerializer, CADENCEINPUT_API);

}
