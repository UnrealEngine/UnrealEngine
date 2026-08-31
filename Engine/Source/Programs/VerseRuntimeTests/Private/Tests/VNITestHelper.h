// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/Defines.h"
#include "CoreMinimal.h"
#include "VerseVM/VVMNativeProcedure.h"

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
class AUTORTFM_DISABLE FVNITestHelper
{
public:
	static void Begin();
	static void End();
	static Verse::VFunction& FindFunctionChecked(Verse::FRunningContext Context, const char* QualifiedName);
};
#endif
