// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Models/PresubmitHubPick.h"
#include "Styling/SlateColor.h"

class SWidget;
class SWindow;

/// A window that lays Presubmit Hub's suggestions out as one card each and returns the one the user launches.
class FPresubmitHubPicker
{
public:
	struct FHeader
	{
		FString Title;
		FString Stream;
		FString Description;
		int32 ShelvedFileCount = 0;
	};

	/// What ShowModal returns when the user wants Horde's own page instead of one of the suggestions.
	static constexpr int32 OtherTemplate = -2;

	/// Blocks until a card's Launch button, "I want a different template" or Cancel is pressed. Returns the card's index,
	/// OtherTemplate, or INDEX_NONE for Cancel or for closing the window.
	/// The window opens over the middle of InParent when it is given. The pick the hub sources from SubmitTool's own rules is marked as recommended.
	static int32 ShowModal(const FHeader& InHeader, const TArray<FPresubmitHubPick>& InPicks, const TSharedPtr<SWindow>& InParent);

private:
	static TSharedRef<SWidget> MakeHeader(const FHeader& InHeader);
	/// Says why card 1 is SubmitTool's recommendation and not the hub's best-evidenced pick.
	static TSharedRef<SWidget> MakeRolloutNote();
	static TSharedRef<SWidget> MakeCard(const FPresubmitHubPick& InPick, int32 InDisplayRank, float InCardWidth, float InMaxBodyHeight, TFunction<void()> InOnLaunch);

	/// The file pattern and failure lift behind a pick, and the files SubmitTool's rule matched. Empty when the hub gave none.
	static FString GetEvidenceText(const FPresubmitHubPick& InPick);
	/// What the hub's strong, moderate or weak says about the pick.
	static FString GetConfidenceMeaning(const FPresubmitHubPick& InPick);

	/// The hub's source code as the card's caption: "submittool-default" reads "Default - SubmitTool ruleset".
	static FString GetSourceCaption(const FString& InSource);
	/// The wording and colour for the hub's strong, moderate or weak. False when the hub gave none.
	static bool DescribeConfidence(const FPresubmitHubPick& InPick, FString& OutLabel, FSlateColor& OutColor);
	/// What the score bar measures, as the Presubmit Hub page words it.
	static FString GetScoreTooltip(const FPresubmitHubPick& InPick);
};
