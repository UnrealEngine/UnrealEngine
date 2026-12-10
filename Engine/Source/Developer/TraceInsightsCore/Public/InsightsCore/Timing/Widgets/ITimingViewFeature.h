// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/SharedPointer.h"

class FExtender;
class FUICommandList;

namespace UE::Insights
{

class SBaseTimingView;

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * A feature of a timing view: a piece of functionality, such as Go To Frame, whose commands, menu entries and logic
 * are in one object that can be added to any SBaseTimingView with SBaseTimingView::AddFeature.
 *
 * A feature belongs to the one view it is added to. A Timing::ITimingViewExtender, by contrast, is a modular feature:
 * every view calls the registered extenders. The view calls its features at fixed points and passes itself to each
 * call. A feature uses the view only through the view's public API and through what it was given when it was created.
 * A feature that needs the analysis session calls the view's GetAnalysisSession() each time; it never stores the
 * session.
 *
 * Lifetime: the view keeps a shared reference to each feature until the view is destroyed. A feature must not keep a
 * shared reference to its view, because that makes a cycle. Bind delegates weakly (CreateSP, TWeakPtr), both to the
 * view and to the feature: the view releases its features before its command list. The view does not call the
 * feature's BindCommands or ExtendContextMenu while it is being destroyed, and it releases its features after its
 * destructor has run, so a feature's destructor must not use the view.
 */
class ITimingViewFeature
{
public:
	virtual ~ITimingViewFeature() = default;

	/**
	 * Maps the feature's commands into the view's command list. Called once. For a feature added before the view
	 * creates its command list, SBaseTimingView::BindCommands calls it after it maps the view's generic commands. For a
	 * feature added later, AddFeature calls it. FBaseTimingViewCommands is already registered when this is called.
	 * A feature that maps commands of another context registers that context here, before it maps them.
	 * Map only commands that the view and its other features do not map: FUICommandList::MapAction replaces an
	 * existing mapping without a warning, so the mapping made last wins (see SBaseTimingView::BindCommands and
	 * AddFeature for when each feature binds).
	 * SBaseTimingView::OnKeyDown handles some keys itself, before it gives the key event to the command list, so a
	 * command with one of these chords is not executed from the keyboard: the arrow keys, Enter, Space, =, - and the
	 * + and - keys of the numeric keypad (each with any modifiers), F without Ctrl or Shift, C and A with Ctrl, and
	 * D with Ctrl+Shift. A derived view can handle more keys in its OnKeyDown override. The default maps nothing.
	 *
	 * @param InView        The view that added the feature.
	 * @param InCommandList The view's command list.
	 */
	virtual void BindCommands(const TSharedRef<SBaseTimingView>& InView, FUICommandList& InCommandList) {}

	/**
	 * Adds menu extensions for the view's context menu. Called each time the context menu opens, before the menu is
	 * built. The features are called in the order they were added, and then the view's own ExtendContextMenu adds to
	 * the same extender. Extensions at the same hook and position apply in that order. Anchor entries on the extension
	 * hooks that SBaseTimingView::ExtendContextMenu lists. The default adds nothing.
	 *
	 * @param InView     The view that added the feature.
	 * @param InExtender The extender of the menu being opened.
	 */
	virtual void ExtendContextMenu(const TSharedRef<SBaseTimingView>& InView, TSharedRef<FExtender> InExtender) {}
};

} // namespace UE::Insights
