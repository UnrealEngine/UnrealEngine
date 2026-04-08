// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class FSequencer;
class FUICommandInfo;
class UToolableTimelineMenuContext;
struct FFrameTime;
struct FToolMenuSection;

namespace UE::Sequencer::SimpleView
{

class FSimpleViewTimeline;

/** Extension for Sequencer toolbar extensions */
class FSequencerToolbarExtension
{
public:
	static const FName SequencerToolbarMenuName;
	static const FName SequencerToolbarOwner;
	static const FName SimpleViewSectionName;

	static void AddExtension();
	static void RemoveExtension();

protected:
	static void BuildSimpleViewSection(FToolMenuSection& InSection);

	static void CreateKeyTranslateSection(FToolMenuSection& InSection, const UToolableTimelineMenuContext& InContext);
	static void CreateKeyScaleSection(FToolMenuSection& InSection, const UToolableTimelineMenuContext& InContext);

	static void ExecuteSimpleViewAction(const TWeakPtr<FSimpleViewTimeline> InWeakTimeline
		, const TSharedRef<FUICommandInfo> InAction);
	static bool CanExecuteSimpleViewAction(const TWeakPtr<FSimpleViewTimeline> InWeakTimeline
		, const TArray<TSharedPtr<FUICommandInfo>> InActions);

	static TSharedPtr<FSequencer> GetSequencerFromTimeline(const TWeakPtr<FSimpleViewTimeline>& InWeakTimeline);

	static void TransformSelection(const TWeakPtr<FSimpleViewTimeline> InWeakTimeline
		, const FFrameTime& InDeltaTime, const float InScale);
};

} // namespace UE::Sequencer::SimpleView
