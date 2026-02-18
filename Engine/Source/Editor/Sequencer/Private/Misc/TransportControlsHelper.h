// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class FTabManager;
class ISequencer;
class SPopoutTabInlineContent;
class SWidget;
struct EVisibility;

namespace UE::Sequencer
{

/**
 * Create a transport controls panel that can be popped out.
 * This ensures the Sequencer and Curve Editor use the same example popout widget settings.
 */
TSharedRef<SPopoutTabInlineContent> MakePopoutTransportControls(const TSharedRef<ISequencer>& InSequencer
	, const TSharedPtr<FTabManager>& InTabManager, const TSharedPtr<SWidget>& InOverriddenContent = nullptr);

/** @return Visibility the popout transport controls should have in Sequencer's curve editor: must be configured to be visible and not popped out. */
EVisibility GetPopoutTransportControlsVisibility_CurveEditor(const TSharedRef<ISequencer>& InSequencer);
/** Overload useful for shorthand delegate construction. */
EVisibility GetPopoutTransportControlsVisibility_CurveEditor(TWeakPtr<ISequencer> InWeakSequencer);
} // namespace UE::Sequencer
