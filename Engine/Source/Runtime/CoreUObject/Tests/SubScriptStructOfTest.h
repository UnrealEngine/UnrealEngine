// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "SubScriptStructOfTest.generated.h"

#if WITH_TESTS

USTRUCT()
struct FSubScriptStructOfTest_Base
{
	GENERATED_BODY()

public:
	
};

USTRUCT()
struct FSubScriptStructOfTest_ChildA : public FSubScriptStructOfTest_Base
{
	GENERATED_BODY()

public:
	
};

USTRUCT()
struct FSubScriptStructOfTest_ChildB : public FSubScriptStructOfTest_Base
{
	GENERATED_BODY()

public:
	
};

USTRUCT()
struct FSubScriptStructOfTest_GrandChildA : public FSubScriptStructOfTest_ChildA
{
	GENERATED_BODY()

public:
};

#endif