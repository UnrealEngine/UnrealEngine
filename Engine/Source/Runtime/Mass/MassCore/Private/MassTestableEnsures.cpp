// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassTestableEnsures.h"

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST

DEFINE_LOG_CATEGORY(LogMassTestableEnsures);

namespace UE::Mass::Test
{
	int32 TestsInProgress = 0;
}

#endif // !UE_BUILD_SHIPPING && !UE_BUILD_TEST
