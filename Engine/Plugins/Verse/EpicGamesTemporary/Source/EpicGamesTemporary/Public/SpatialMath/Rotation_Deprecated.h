// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "Math/Quat.h"

#include "Temporary.SpatialMath.rotation.gen.h"

#include "Rotation_Deprecated.generated.h"

USTRUCT()
struct FVerseRotation_Deprecated
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Transform")
	FQuat Quaternion = FQuat::Identity;
};
