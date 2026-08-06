// Copyright Epic Games, Inc. All Rights Reserved.

#include "SlateInspectorToolsetInputScope.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SWidget.h"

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
