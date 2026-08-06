// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class SWidget;

/**
 * RAII scope that lets synthetic pointer events hit-test normally during PIE.
 *
 * When the game viewport holds mouse capture (e.g. FInputModeGameOnly), Slate
 * routes pointer events straight to the captor along its stored capture path and
 * skips hit-testing under the cursor, so a synthetic click aimed at a UMG widget
 * would be swallowed by the viewport.  Note the viewport is an ANCESTOR of the
 * UMG content it hosts, yet capture routing still delivers to the viewport, not
 * the descendant under the cursor -- so we must release whenever anything other
 * than the target itself holds capture.  While in scope capture is released, then
 * restored on destruction unless the synthetic input handed capture to something
 * new (a held button, an open menu, a started drag), in which case the new owner
 * keeps both capture and cursor state.  If the original captor is gone or no
 * longer reachable in a widget path, capture cannot be restored but the saved
 * cursor visibility still is, since that is global state the game relies on.
 * It only acts during a PIE/SIE session and is otherwise a no-op, so editor
 * interaction is unaffected.
 */
class FScopedSlateInputRedirect
{
public:

	explicit FScopedSlateInputRedirect(TSharedRef<SWidget> TargetWidget);
	~FScopedSlateInputRedirect();

	FScopedSlateInputRedirect(const FScopedSlateInputRedirect&) = delete;
	FScopedSlateInputRedirect& operator=(const FScopedSlateInputRedirect&) = delete;

private:

	/** The captor released on construction; weak so this scope never keeps a destroyed
	 *  widget alive. Restored on destruction only if still present and visible. */
	TWeakPtr<SWidget> SavedCaptor;

	/** True only when this scope released capture and is responsible for restoring it. */
	bool bReleasedCapture = false;

	/** Cursor visibility saved before releasing capture. */
	bool bSavedCursorVisible = true;
};
