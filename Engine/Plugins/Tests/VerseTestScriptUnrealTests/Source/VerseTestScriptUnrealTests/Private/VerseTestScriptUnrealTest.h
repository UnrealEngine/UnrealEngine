// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseTestScriptModularTest.h"
#include "VerseTestScriptUnrealTest.generated.h"

UCLASS()
class UVerseTestScriptUnrealTest : public UVerseTestScriptModularTest
{
	GENERATED_BODY()

protected:
	virtual FString GetVerseTestsPluginName() const override { return TEXT("VerseTestScriptUnrealTests"); }
};
