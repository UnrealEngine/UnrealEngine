// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER

#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateDestroyWindowInPostTickTest, "Slate.Window.DestroyInPostTick", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

namespace UE::Slate::Test::DestroyWindowInPostTick
{
	struct FState
	{
		TWeakPtr<SWindow> Window;
		FDelegateHandle PostTickHandle;
		int32 NumPostTicks = 0;
		int32 NumWaits = 0;
		int32 NumWaitsAfterDestroy = 0;
		bool bDestroyed = false;
	};
}

/**
 * Destroys a window from the post-tick event of a tick that drew it. The window's draw must already be submitted to the render thread by
 * then: destroying the window frees its viewport info, which an unsubmitted draw still references. Run with -stompmalloc to turn a
 * violation into a crash.
 */
bool FSlateDestroyWindowInPostTickTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::DestroyWindowInPostTick;

	if (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().GetRenderer())
	{
		AddInfo(TEXT("No Slate renderer, nothing to draw."));
		return true;
	}

	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(FText::FromString(TEXT("DestroyInPostTick")))
		.ClientSize(FVector2f(256.f, 256.f))
		.SupportsMaximize(false)
		.SupportsMinimize(false);
	FSlateApplication::Get().AddWindow(Window);

	TSharedRef<FState> State = MakeShared<FState>();
	State->Window = Window;
	State->PostTickHandle = FSlateApplication::Get().OnPostTick().AddLambda([State](float)
	{
		// Let a couple of ticks draw the window first, so its viewport info exists and the current tick's draw references it.
		++State->NumPostTicks;
		if (State->bDestroyed || State->NumPostTicks < 3)
		{
			return;
		}

		// Removing the binding here would destroy this lambda while it runs, so the latent command removes it.
		if (TSharedPtr<SWindow> PinnedWindow = State->Window.Pin())
		{
			FSlateApplication::Get().DestroyWindowImmediately(PinnedWindow.ToSharedRef());
		}
		State->bDestroyed = true;
	});

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]()
	{
		constexpr int32 MaxWaits = 600;
		if (State->bDestroyed)
		{
			FSlateApplication::Get().OnPostTick().Remove(State->PostTickHandle);

			// Let the render thread execute the frames that were in flight when the window was destroyed.
			return ++State->NumWaitsAfterDestroy > 2;
		}

		if (++State->NumWaits > MaxWaits)
		{
			FSlateApplication::Get().OnPostTick().Remove(State->PostTickHandle);
			if (TSharedPtr<SWindow> PinnedWindow = State->Window.Pin())
			{
				FSlateApplication::Get().DestroyWindowImmediately(PinnedWindow.ToSharedRef());
			}
			AddError(TEXT("Slate never ticked widgets after the window was added."));
			return true;
		}

		return false;
	}));

	return true;
}

#endif // WITH_AUTOMATION_WORKER
