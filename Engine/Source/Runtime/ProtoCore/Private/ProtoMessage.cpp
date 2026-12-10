// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
