// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/** Boots the standalone Slate application hosting the Player Input Debugger panel and runs its main loop. */
class FUserInterfaceCommand
{
public:
	static void Run();

private:
	static void InitializeSlateApplication(const FString& LayoutIni);
	static void ShutdownSlateApplication(const FString& LayoutIni);
};
