// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CompositeCustomVersion.h"
#include "Serialization/CustomVersion.h"

const FGuid UE::Composite::FCompositeCustomVersion::GUID(0x67EC70DE, 0x41D74494, 0xE20292B6, 0x2D59C4FB);
FCustomVersionRegistration GRegisterCompositeCustomVersion(UE::Composite::FCompositeCustomVersion::GUID, UE::Composite::FCompositeCustomVersion::LatestVersion, TEXT("CompositeCustomVersion"));
