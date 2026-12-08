// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModularTest.h"
#include "VerseTestScriptModularTest.generated.h"

UCLASS(Abstract, MinimalAPI)
class UVerseTestScriptModularTest : public UModularTest
{
	GENERATED_BODY()

public:
	VERSETESTSCRIPTRUNNER_API virtual TArray<FName> GetParameterNames_Implementation() const override;
	VERSETESTSCRIPTRUNNER_API virtual float GetPhaseTimeout_Implementation() const override;
	VERSETESTSCRIPTRUNNER_API virtual void RunTest_Implementation(UModularTestSuite* Suite) override;

protected:
	virtual FString GetVerseTestsPluginName() const PURE_VIRTUAL(UVerseTestScriptModularTest::GetVerseTestsPluginName, return FString(););

private:
	FString GetVerseTestsDirectory() const;
};
