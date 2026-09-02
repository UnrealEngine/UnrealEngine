// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeBodyAnimAttributesVersion.h"
#include "Serialization/CustomVersion.h"

const FGuid FRelativeBodyAnimAttributesCustomVersion::GUID(0x79cbe608,0x42a09613,0xa1e600ad,0xaf88672e);

FCustomVersionRegistration GRegisterRelativeBodyAnimAttributesCustomVersion(
	FRelativeBodyAnimAttributesCustomVersion::GUID,
	FRelativeBodyAnimAttributesCustomVersion::LatestVersion,
	TEXT("RelativeBodyAnimAttributesVer"));
