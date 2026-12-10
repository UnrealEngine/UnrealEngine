// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_TESTS

#include "VerseVM/VVMVerseSubobjectBase.h"

#include "VerseSubobjectAccessTest.generated.h"

/** Minimal concrete UBaseVerseSubobject fixture for Catch2 tests; never used by real content. */
UCLASS()
class UVerseSubobjectAccessTestObject : public UBaseVerseSubobject
{
	GENERATED_BODY()
};

#endif
