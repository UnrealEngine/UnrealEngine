// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ITransportControl.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class UCharacterAnimationPreviewTool;

/**
 * Transport and scrub bar for a UCharacterAnimationPreviewTool. It holds no playback state: every value is
 * polled from the tool, and every interaction is forwarded to it.
 */
class SCharacterAnimationPreviewBar : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCharacterAnimationPreviewBar) {}
		/**
		 * Resolved every frame, so hosts can create the bar before the tool exists or swap it later.
		 * Weak because Slate widgets do not keep UObjects alive or observe their destruction.
		 */
		SLATE_ATTRIBUTE(TWeakObjectPtr<UCharacterAnimationPreviewTool>, Tool)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs);

private:
	TSharedRef<SWidget> MakeStopButton();
	UCharacterAnimationPreviewTool* GetTool() const;

	bool IsPreviewAvailable() const;
	EVisibility GetUnavailableMessageVisibility() const;
	EPlaybackMode::Type GetPlaybackMode() const;
	float GetCurrentPlayTime() const;
	float GetAnimationLength() const;
	uint32 GetNumberOfKeys() const;

	FReply HandleForwardClicked();
	FReply HandleBackwardClicked();
	FReply HandleStopClicked();
	void HandleScrubValueChanged(float InTimeSeconds);
	void HandleScrubBegin();
	void HandleScrubEnd(float InTimeSeconds);

	TAttribute<TWeakObjectPtr<UCharacterAnimationPreviewTool>> Tool;
};

#undef UE_API
