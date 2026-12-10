// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProtoCore/ProtoWireType.h"

namespace UE::Proto
{
	int32 VarintSize(uint64 Value)
	{
		// Each varint byte carries 7 bits of payload; size grows by one every 7 bits.
		int32 Bytes = 1;
		while (Value >= 0x80)
		{
			Value >>= 7;
			++Bytes;
		}
		return Bytes;
	}
}
