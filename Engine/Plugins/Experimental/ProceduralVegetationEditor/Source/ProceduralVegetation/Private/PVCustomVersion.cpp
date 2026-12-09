// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVCustomVersion.h"

#include "Serialization/CustomVersion.h"

const FGuid FPVCustomVersion::GUID(0x7B1AEB5E, 0xC1304F6E, 0x91055AA4, 0x9ECB30BA);

FCustomVersionRegistration GRegisterPVCustomVersion(FPVCustomVersion::GUID, FPVCustomVersion::LatestVersion, TEXT("PVBaseVer"));
