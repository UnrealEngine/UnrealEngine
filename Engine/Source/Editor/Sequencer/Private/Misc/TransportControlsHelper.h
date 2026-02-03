// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class FTabManager;
class ISequencer;
class SPopoutTabInlineContent;
class SWidget;

namespace UE::Sequencer
{

/**
 * Create a transport controls panel that can be popped out.
 * This ensures the Sequencer and Curve Editor use the same example popout widget settings.
 */
TSharedRef<SPopoutTabInlineContent> MakePopoutTransportControls(const TSharedRef<ISequencer>& InSequencer
	, const TSharedPtr<FTabManager>& InTabManager, const TSharedPtr<SWidget>& InOverriddenContent = nullptr);

}
