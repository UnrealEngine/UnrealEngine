// Copyright Epic Games, Inc. All Rights Reserved.

#include "SlateInspectorToolsetInputScope.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SWidget.h"

#if PLATFORM_MAC
#include "Mac/CocoaThread.h"
#include "Mac/MacApplication.h"

namespace UE::SlateInspectorToolset::Private
{

static void MoveMacCursorAndRefreshWindowUnderCursor(const FVector2D& ScreenPosition)
{
	FSlateApplication::Get().SetCursorPos(ScreenPosition);

	// FMacApplication caches the window under the cursor and only re-reads it when Cocoa delivers
	// the next event, which is after this tool call has hit-tested and routed its input. DeferEvent
	// re-reads it first; a nil object queues an empty event that ProcessEvent ignores.
	if (MacApplication)
	{
		MainThreadCall(^{ MacApplication->DeferEvent(nil); }, /* bWait */ true, NSDefaultRunLoopMode);
	}
}

} // namespace UE::SlateInspectorToolset::Private
#endif

FScopedSlateInputRedirect::FScopedSlateInputRedirect(TSharedRef<SWidget> TargetWidget)
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}

	// Only intervene during a PIE/SIE session. The persistent mouse capture this
	// scope works around is specific to the game viewport (FInputModeGameOnly);
	// editor widgets only capture transiently during a live user drag, which cannot
	// be in flight between synchronous tool calls. Restricting to PIE guarantees we
	// never disturb editor capture state.
	if (GEditor == nullptr || GEditor->PlayWorld == nullptr)
	{
		return;
	}

	TSharedPtr<FSlateUser> CursorUser = FSlateApplication::Get().GetCursorUser();
	if (!CursorUser.IsValid() || !CursorUser->HasCursorCapture())
	{
		return;
	}

	TSharedPtr<SWidget> Captor = CursorUser->GetCursorCaptor();
	if (!Captor.IsValid())
	{
		return;
	}

	// Only the target itself holding capture already routes the click to the right
	// place. For anything else -- including an ancestor such as the PIE game viewport
	// that hosts the target UMG widget -- capture routing delivers to the captor, not
	// the descendant under the cursor, so we must release for the click to land.
	if (Captor == TargetWidget)
	{
		return;
	}

	SavedCaptor = Captor;
	bSavedCursorVisible = CursorUser->IsCursorVisible();

	CursorUser->ReleaseCursorCapture();
	bReleasedCapture = true;
}

FScopedSlateInputRedirect::~FScopedSlateInputRedirect()
{
	if (!bReleasedCapture || !FSlateApplication::IsInitialized())
	{
		return;
	}

	TSharedPtr<FSlateUser> CursorUser = FSlateApplication::Get().GetCursorUser();
	if (!CursorUser.IsValid())
	{
		return;
	}

	// The synthetic input may have handed capture to something new (a held button,
	// an open menu, a started drag). In that case leave capture and cursor state to
	// that new owner rather than stomping it.
	if (CursorUser->HasCursorCapture())
	{
		return;
	}

	// Restore the capture we released so the game.
	if (TSharedPtr<SWidget> Captor = SavedCaptor.Pin())
	{
		FWidgetPath CaptorPath;
		if (FSlateApplication::Get().FindPathToWidget(Captor.ToSharedRef(), CaptorPath))
		{
			CursorUser->SetCursorCaptor(Captor.ToSharedRef(), CaptorPath);
		}
	}

	CursorUser->SetCursorVisibility(bSavedCursorVisible);
}

FScopedSlateDetachedCursor::FScopedSlateDetachedCursor()
{
	// Mac hit-tests against the window under the OS cursor, so it has to keep moving that cursor;
	// see MovePlatformCursorForPointerInput.
	if (PLATFORM_MAC || !FSlateApplication::IsInitialized())
	{
		return;
	}

	// Leave a cursor user that is already on a faux cursor alone (e.g. CommonInput in PIE), so the
	// destructor does not force the platform cursor back and desync whoever swapped it.
	if (!FSlateApplication::Get().IsUsingPlatformCursorForCursorUser())
	{
		return;
	}

	// Save the pointer position before detaching; afterwards synthetic input moves Slate's tracked
	// position and the platform cursor position is no longer readable.
	SavedPosition = FSlateApplication::Get().GetCursorPos();

	FSlateApplication::Get().UsePlatformCursorForCursorUser(false);
	bDetached = true;
}

FScopedSlateDetachedCursor::~FScopedSlateDetachedCursor()
{
	// Synthetic input inside the scope may have reattached the platform cursor already; restoring
	// the position then would move the OS cursor.
	if (!bDetached || !FSlateApplication::IsInitialized() || FSlateApplication::Get().IsUsingPlatformCursorForCursorUser())
	{
		return;
	}

	// Restore Slate's pointer position before reattaching the platform cursor, so the write goes
	// to the faux cursor and the OS cursor never moves.
	FSlateApplication::Get().SetCursorPos(SavedPosition);
	FSlateApplication::Get().UsePlatformCursorForCursorUser(true);
}

void FScopedSlateDetachedCursor::SetCursorPos(const FVector2D& Position) const
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}

#if PLATFORM_MAC
	UE::SlateInspectorToolset::Private::MoveMacCursorAndRefreshWindowUnderCursor(Position);
#else
	if (!FSlateApplication::Get().IsUsingPlatformCursorForCursorUser())
	{
		FSlateApplication::Get().SetCursorPos(Position);
	}
#endif
}

namespace UE::SlateInspectorToolset::Private
{

void MovePlatformCursorForPointerInput(const FVector2D& ScreenPosition)
{
#if PLATFORM_MAC
	if (FSlateApplication::IsInitialized())
	{
		MoveMacCursorAndRefreshWindowUnderCursor(ScreenPosition);
	}
#endif
}

} // namespace UE::SlateInspectorToolset::Private
