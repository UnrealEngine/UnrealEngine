// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::CaptureManager
{

static const FString VideoCommandArgumentTemplate = TEXT("-noautorotate -i {InputFileName} -an {ConversionFilters} -q:v 1 -qmax 1 -qmin 1 -start_number 0 {OutputFileName}");
static const FString AudioCommandArgumentTemplate = TEXT("-i {InputFileName} -vn {OutputFileName}");

}

struct FCaptureThirdPartyNodeParams
{
	FString Encoder;
	FString CommandArguments;
};
