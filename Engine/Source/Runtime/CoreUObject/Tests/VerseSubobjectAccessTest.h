// Copyright Epic Games, Inc. All Rights Reserved.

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
