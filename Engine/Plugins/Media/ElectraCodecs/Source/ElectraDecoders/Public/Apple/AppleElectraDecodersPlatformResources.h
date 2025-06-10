// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreTypes.h"


class FElectraDecodersPlatformResourcesApple
{
public:
    static ELECTRADECODERS_API bool GetMetalDevice(void** OutMetalDevice);
};

using FElectraDecodersPlatformResources = FElectraDecodersPlatformResourcesApple;
