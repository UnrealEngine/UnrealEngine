// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckSceneTests.h"

#include "PlayCheckToolsetPythonTests.generated.h"

/**
 * Every PlayCheck tool Python can call takes its optional arguments as optional, as MCP callers do: each TOptional
 * parameter has a default Python reads, and every parameter after it has one too, since Python drops a default that
 * comes before a parameter without one.
 */
UCLASS()
class UPlayCheckToolsetTest_PythonCanLeaveOutOptionalArguments : public UPlayCheckSceneTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheck toolsets: Python can leave out every optional argument")); }
	virtual FString GetTags_Implementation() const override { return TEXT("[PlayCheck][Python]"); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};
