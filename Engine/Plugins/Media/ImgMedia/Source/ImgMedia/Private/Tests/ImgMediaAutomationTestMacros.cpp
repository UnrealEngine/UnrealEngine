// Copyright Epic Games, Inc. All Rights Reserved.

#include "ImgMediaAutomationTestMacros.h"
#include "Misc/AssertionMacros.h"
#include "Logging/LogCategory.h"

DEFINE_LOG_CATEGORY(LogImgMediaAutomationTest);

extern CORE_API bool GIgnoreDebugger;

FImgMediaTestEnsureScope::FImgMediaTestEnsureScope()
	: FEnsureScope(
		[](const FEnsureHandlerArgs& Args)
			{
				UE_LOGF(LogImgMediaAutomationTest, Display, "Ensure condition failed: %s\n%ls\n", Args.Expression, Args.Message);
				return true;
			}
	)
	, bIgnoreDebugger(GIgnoreDebugger)
{
	GIgnoreDebugger = true;
}

FImgMediaTestEnsureScope::~FImgMediaTestEnsureScope()
{
	GIgnoreDebugger = bIgnoreDebugger;
}
