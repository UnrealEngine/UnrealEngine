// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OplogFormat/OplogKeyGenerators.h"

#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"

void FOplogKeyGenerators::Save(FCbWriter& Writer) const
{
	Writer << "Generators" << Generators;
}

bool FOplogKeyGenerators::TryLoad(FCbObjectView Object)
{
	return LoadFromCompactBinary(Object["Generators"], Generators);
}
