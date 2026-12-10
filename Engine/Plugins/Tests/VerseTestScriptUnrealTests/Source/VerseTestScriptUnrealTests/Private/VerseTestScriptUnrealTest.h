// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
