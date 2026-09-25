// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM/Testing.h"
#include "Misc/AssertionMacros.h"

#if WITH_DEV_AUTOMATION_TESTS

UE_COLD void AutoRTFM::Testing::AssertionFailure(const char* Expression, const char* File, int Line)
{
	FDebug::AssertFailed(Expression, File, Line, PLATFORM_RETURN_ADDRESS());
}

#endif
