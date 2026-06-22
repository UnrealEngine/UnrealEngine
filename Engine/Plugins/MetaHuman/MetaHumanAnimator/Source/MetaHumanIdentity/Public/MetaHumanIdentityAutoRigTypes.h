// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"

#include "MetaHumanIdentityAutoRigTypes.generated.h"

UENUM(BlueprintType)
enum class EMetaHumanAutoRigType : uint8
{
	JointsOnly,
	JointsAndBlendShapes,
};

