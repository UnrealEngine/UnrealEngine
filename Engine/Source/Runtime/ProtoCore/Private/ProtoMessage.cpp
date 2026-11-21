// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProtoCore/ProtoMessage.h"

bool FProtoMessage::SerializeToArray(TArray<uint8>& OutBytes) const
{
	OutBytes.Reset();
	OutBytes.Reserve(GetSerializedSize());
	FProtoWriter Writer(OutBytes);
	return SerializeTo(Writer);
}

bool FProtoMessage::ParseFromArray(TArrayView<const uint8> InBytes)
{
	FProtoReader Reader(InBytes);
	return MergeFrom(Reader);
}
