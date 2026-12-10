// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"


class FModelInterface;
class FUICommandList;
class SWidget;
class SWindow;

class FSubmitToolCommandHandler
{
public:
	void AddToCommandList(FModelInterface * InModelInterface, TSharedRef<FUICommandList> CommandList);

	static void OpenSettingsWindow();

private:

#if !UE_BUILD_SHIPPING
	static void OnWidgetReflectCommandPressed();
	static void OnForceCrashCommandPressed();
#endif

	static void OnHelpCommandPressed(FModelInterface* InModelInterface);
	static void OnExitCommandPressed();

	/** Modal windows block until closed. */
	static TSharedPtr<SWindow> OpenWindow(const FText& InTitle, const TSharedRef<SWidget>& InContent, bool bInModal);

	static TWeakPtr<SWindow> SettingsWindow;
};