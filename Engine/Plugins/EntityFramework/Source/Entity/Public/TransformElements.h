// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/MathFwd.h"
#include "Misc/EnumClassFlags.h"

enum class ETransformElements : uint8
{
	None = 0x00,
	Translation = 0x01,
	Rotation = 0x02,
	Scale = 0x04,

	All = Translation | Rotation | Scale,
};
ENUM_CLASS_FLAGS(ETransformElements);

ENTITY_API ETransformElements GetChangedTransformElements(const FTransform &Transform1, const FTransform &Transform2);