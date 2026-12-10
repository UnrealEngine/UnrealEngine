// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimParityComparison.h"
#include "AnimParityScrubState.h"
#include "Containers/Ticker.h"
#include "SAnimParityPanelWidgets.h"
#include "Styling/SlateColor.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/SCompoundWidget.h"

class AActor;
class UAnimParityComponent;
class UWorld;

namespace UE::AnimParity::Editor
{

/** Starts and stops a comparison on any actor in the running play session, with a live readout. Settings persist per project. */
class SAnimParitySetupPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAnimParitySetupPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FAnimParityScrubState>& InScrubState);
	virtual ~SAnimParitySetupPanel() override;

private:
	struct FTargetOption
	{
		TWeakObjectPtr<AActor> Actor;
		FText Label;

		/** Follows the local player's pawn. */
		bool bPlayerPawn = false;
	};

	enum class EStatus : uint8
	{
		WaitingForPlay,
		Ready,
		Comparing,
		Problem,
	};

	TSharedRef<SWidget> MakeTargetRow();
	TSharedRef<SWidget> MakeOptionsRows();
	TSharedRef<SWidget> MakeSettingCheckBox(const FText& InLabel, const FText& InToolTip, bool* InValue);
	TSharedRef<SWidget> MakeScrubStateCheckBox(const FText& InLabel, const FText& InToolTip, bool FAnimParityScrubState::* InFlag);
	TSharedRef<SWidget> MakeActionBar();

	static UWorld* FindPlayWorld();
	static bool ResolveSide(const FAnimParitySideSettings& InSide, const FText& InSideName, FSystemChoice& OutChoice, FText& OutError);
	static FSlateColor GetStatusFillColor(EStatus InStatus);
	static FSlateColor GetStatusTextColor(EStatus InStatus);

	void RefreshTargets();
	AActor* ResolveTarget() const;
	UAnimParityComponent* FindComparison() const;

	FReply OnStartClicked();
	FReply OnStopClicked();
	void StartOn(AActor& InTarget);
	void SetProblem(const FText& InMessage);

	void OnPlayStarted(bool bIsSimulating);
	void OnPlayEnded(bool bIsSimulating);
	bool TickPendingAutoStart(float InDeltaTime);
	EActiveTimerReturnType UpdateStatus(double InCurrentTime, float InDeltaTime);

	void LoadSettings();
	void SaveSettings() const;

	TSharedPtr<FAnimParityScrubState> ScrubState;

	TSharedPtr<SComboBox<TSharedPtr<FTargetOption>>> TargetCombo;
	TArray<TSharedPtr<FTargetOption>> TargetOptions;
	TSharedPtr<FTargetOption> SelectedTarget;

	FAnimParitySideSettings Baseline;
	FAnimParitySideSettings Candidate;
	bool bStartOnPlay = false;
	bool bRecordInRewindDebugger = true;
	bool bShowCandidateInGame = false;

	EStatus Status = EStatus::WaitingForPlay;
	FText StatusText;

	// A failed start or a stop keeps its message until the next action or the end of play.
	bool bHoldStatusMessage = false;

	// Play-start setup, such as a mesh turning its animation off, applies at the end of the frame, so auto start waits a frame.
	FTSTicker::FDelegateHandle PendingAutoStartHandle;
	uint64 AutoStartAfterFrame = 0;
};

} // namespace UE::AnimParity::Editor
