// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeBodyAnimAttributesVersion.h"
#include "Serialization/CustomVersion.h"

const FGuid FRelativeBodyAnimAttributesCustomVersion::GUID(0x79cbe608,0x42a09613,0xa1e600ad,0xaf88672e);

FCustomVersionRegistration GRegisterRelativeBodyAnimAttributesCustomVersion(
	FRelativeBodyAnimAttributesCustomVersion::GUID,
	FRelativeBodyAnimAttributesCustomVersion::LatestVersion,
	TEXT("RelativeBodyAnimAttributesVer"));
