// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OplogFormat/OplogAttachmentGenerator.h"

#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"

void FOplogAttachmentGenerator::Save(FCbWriter& Writer) const
{
	Writer << "GeneratedPackages" << GeneratedPackages;
}

bool FOplogAttachmentGenerator::TryLoad(FCbObjectView Object)
{
	return LoadFromCompactBinary(Object["GeneratedPackages"], GeneratedPackages);
}
