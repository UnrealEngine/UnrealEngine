// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

enum class EElectraDecoderPlatformOutputHandleType
{
	CpuYuvOutput, // TSharedPtr<IElectraCpuYuvOutput, ESPMode::ThreadSafe>* owned by the decoder output.
};
