// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NetDriverEOS.h"
#include "NetDriverEOSBase.generated.h"

class ISocketSubsystem;

UCLASS(MinimalAPI, Transient, Config=Engine)
class UE_DEPRECATED(All, "UNetDriverEOSBase is deprecated, please use UNetDriverEOS") UNetDriverEOSBase
	: public UNetDriverEOS
{
	GENERATED_BODY()

public:
};
