// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OplogFormat/OplogAttachmentGenerated.h"

#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"

void FOplogAttachmentGenerated::Save(FCbWriter& Writer) const
{
	Writer << "PackageSavedHash" << PackageSavedHash;
	Writer << "ImportedClasses" << ImportedClasses;
	Writer << "IsMap" << bIsMap;
}

bool FOplogAttachmentGenerated::TryLoad(FCbObjectView Object)
{
	bool bOk = LoadFromCompactBinary(Object["PackageSavedHash"], PackageSavedHash);
	bOk = LoadFromCompactBinary(Object["ImportedClasses"], ImportedClasses) & bOk;
	bOk = LoadFromCompactBinary(Object["IsMap"], bIsMap) & bOk;
	return bOk;
}
