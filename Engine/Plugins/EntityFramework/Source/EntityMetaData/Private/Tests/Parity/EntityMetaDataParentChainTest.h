// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

class UScriptStruct;

namespace UE::EntityMetaData::Tests::Utils
{

/**
 * Overwrites, in the files of InPackageName and of the packages under its folder, every byte of the payload of InStruct the entity at
 * InEntityPath contributed, so that the scan finds that payload unreadable. False when no file holds one. A test that calls it opens its
 * content folder without the package tables check (FScopedTestContentFolder, bCheckPackageTables false). Defined with
 * ManualOnly.EntityMetaData.Parity.ParentChain.UnknownBase.
 */
bool DamagePayloadIn(FName InPackageName, const FSoftObjectPath& InEntityPath, const UScriptStruct& InStruct);

} // namespace UE::EntityMetaData::Tests::Utils

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
