// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "VerseString.h"

#include "VerseVM/VVMProfilingLibrary.h"

#include "VerseProfilingLibrary.generated.h"

#define UE_API VERSENATIVE_API

UCLASS(MinimalAPI)
class USolarisProfilingLibrary : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(CustomThunk) static UE_API FSolarisProfilingData BeginProfileBlock(/* FProfileLocus* */ int64 LocusData );
	UFUNCTION(CustomThunk) static UE_API void EndProfileBlock(FSolarisProfilingData Data, /*FVerseStringProperty* */ int64 UserTag);

	DECLARE_FUNCTION(execBeginProfileBlock);
	DECLARE_FUNCTION(execEndProfileBlock);
};

#undef UE_API
