// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DNA3AssetCustomVersion.h"

#include "Serialization/CustomVersion.h"

const FGuid FDNA3AssetCustomVersion::GUID(0x9A0DA6A6, 0xD5DB4D64, 0xB7106EC5, 0x23245764);

static FCustomVersionRegistration GRegisterDNA3AssetCustomVersion(FDNA3AssetCustomVersion::GUID, FDNA3AssetCustomVersion::LatestVersion, TEXT("DNA3AssetVersion"));
