// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/CoreMiscDefines.h"

namespace UE::GameAIToolsTests
{
	/**
	 * Routes the clipboard to the engine's in-process buffer for its scope, empties it so a copy that never reached it is
	 * detectable, and restores the buffer and the routing when destroyed. The OS clipboard is never touched: without
	 * Platform.UseInProcessClipboard the scope fails the test and does nothing.
	 */
	class FScopedClipboard
	{
	public:
		explicit FScopedClipboard(FAutomationTestBase& Test)
		{
			if (!InProcessClipboard)
			{
				Test.AddError(TEXT("Platform.UseInProcessClipboard is not registered; the copy-paste specs need the in-process clipboard"));
				return;
			}
			bSavedInProcess = InProcessClipboard->GetBool();
			bRaisedPriority = (InProcessClipboard->GetFlags() & ECVF_SetByMask) < ECVF_SetByCode;
			InProcessClipboard->SetWithCurrentPriority(true, NAME_None, ECVF_SetByConsole, ECVF_SetByCode);
			FPlatformApplicationMisc::ClipboardPaste(Saved);
			FPlatformApplicationMisc::ClipboardCopy(TEXT(""));
		}

		~FScopedClipboard()
		{
			if (!InProcessClipboard)
			{
				return;
			}
			FPlatformApplicationMisc::ClipboardCopy(*Saved);
			// a value the scope set at SetByCode is unset so lower-priority setters (ini, device profile) keep working afterwards
			if (bRaisedPriority)
			{
				InProcessClipboard->Unset(ECVF_SetByCode);
			}
			else
			{
				InProcessClipboard->SetWithCurrentPriority(bSavedInProcess, NAME_None, ECVF_SetByConsole, ECVF_SetByCode);
			}
		}

		UE_NONCOPYABLE(FScopedClipboard);

		/** Whether the clipboard is routed in-process; false when the scope failed the test instead. */
		bool IsInProcess() const
		{
			return InProcessClipboard != nullptr;
		}

		/** Whether the clipboard holds exported graph nodes. */
		static bool HoldsCopiedNodes()
		{
			FString Text;
			FPlatformApplicationMisc::ClipboardPaste(Text);
			return Text.Contains(TEXT("Begin Object"));
		}

	private:
		IConsoleVariable* InProcessClipboard = IConsoleManager::Get().FindConsoleVariable(TEXT("Platform.UseInProcessClipboard"));
		bool bSavedInProcess = false;
		bool bRaisedPriority = false;
		FString Saved;
	};
}
