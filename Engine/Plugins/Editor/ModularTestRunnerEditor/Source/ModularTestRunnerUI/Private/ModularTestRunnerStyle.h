// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"

class FModularTestRunnerStyle : public FSlateStyleSet
{
public:
	FModularTestRunnerStyle();
	static void Initialize();
	static void Shutdown();
	static const FModularTestRunnerStyle& Get();

private:
	void Init();
	static TSharedPtr<FModularTestRunnerStyle> StyleInstance;
};