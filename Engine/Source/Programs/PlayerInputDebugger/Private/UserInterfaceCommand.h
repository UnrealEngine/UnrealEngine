// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
