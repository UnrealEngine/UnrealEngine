// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Model/AIAwarenessViewFilter.h"

#include "Model/AIAwarenessTimeline.h"

void FAIAwarenessViewFilter::SetMember(TSet<FString>& HiddenSet, const FString& Value, bool bVisible)
{
	if (bVisible)
	{
		HiddenSet.Remove(Value);
	}
	else
	{
		HiddenSet.Add(Value);
	}
}

bool FAIAwarenessViewFilter::IsCategoryVisible(const FString& Category) const
{
	return !HiddenCategories.Contains(Category);
}

void FAIAwarenessViewFilter::SetCategoryVisible(const FString& Category, bool bVisible)
{
	SetMember(HiddenCategories, Category, bVisible);
	++ChangeSerial;
}

bool FAIAwarenessViewFilter::IsSourceVisible(const FString& SourceKind) const
{
	return !HiddenSources.Contains(SourceKind);
}

void FAIAwarenessViewFilter::SetSourceVisible(const FString& SourceKind, bool bVisible)
{
	SetMember(HiddenSources, SourceKind, bVisible);
	++ChangeSerial;
}

bool FAIAwarenessViewFilter::IsTagVisible(const FString& Tag) const
{
	return !HiddenTags.Contains(Tag);
}

void FAIAwarenessViewFilter::SetTagVisible(const FString& Tag, bool bVisible)
{
	SetMember(HiddenTags, Tag, bVisible);
	++ChangeSerial;
}

void FAIAwarenessViewFilter::SetShowLostStimuli(bool bShow)
{
	bShowLostStimuli = bShow;
	++ChangeSerial;
}

void FAIAwarenessViewFilter::SetShowRejectedShares(bool bShow)
{
	bShowRejectedShares = bShow;
	++ChangeSerial;
}

void FAIAwarenessViewFilter::SetShowGroupReports(bool bShow)
{
	bShowGroupReports = bShow;
	++ChangeSerial;
}

bool FAIAwarenessViewFilter::IsShareVisible(const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareRecord& Share) const
{
	return IsCategoryVisible(UE::AIAwarenessInsights::NameDomains::SharingCategory)
		&& (Share.bAccepted || bShowRejectedShares)
		&& IsSourceVisible(Timeline.GetSourceKind(Share.TargetId));
}

bool FAIAwarenessViewFilter::IsGroupThreatVisible(const FAIAwarenessTimeline& Timeline, const FAIAwarenessGroupThreatRecord& Change) const
{
	if (!IsCategoryVisible(UE::AIAwarenessInsights::NameDomains::SharingCategory) || !IsSourceVisible(Timeline.GetSourceKind(Change.TargetId)))
	{
		return false;
	}
	return Change.Change == EAIAwarenessGroupThreatChangeKind::Forgotten || bShowGroupReports;
}

bool FAIAwarenessViewFilter::IsStimulusVisible(const FAIAwarenessTimeline& Timeline, const FAIAwarenessPerceivedRecord& Perceived) const
{
	if (!Perceived.bSensed)
	{
		return false;
	}

	const FString& Category = Timeline.GetStimulusCategory(Perceived.Sense);
	if (!IsCategoryVisible(Category) || !IsSourceVisible(Timeline.GetSourceKind(Perceived.SourceId)))
	{
		return false;
	}

	if (Category == UE::AIAwarenessInsights::NameDomains::HearingCategory)
	{
		return IsTagVisible(Perceived.Tag);
	}
	return bShowLostStimuli || Perceived.Strength > 0.f;
}

bool FAIAwarenessViewFilter::IsPerceptionChangeVisible(const FAIAwarenessTimeline& Timeline, const FAIAwarenessPerceptionStateRecord& Change) const
{
	return IsCategoryVisible(Timeline.GetStimulusCategory(Change.Cause)) && IsSourceVisible(Timeline.GetSourceKind(Change.TargetId));
}

bool FAIAwarenessViewFilter::IsNoiseVisible(const FAIAwarenessTimeline& Timeline, const FAIAwarenessNoiseRecord& Noise) const
{
	return IsCategoryVisible(UE::AIAwarenessInsights::NameDomains::HearingCategory)
		&& IsSourceVisible(Timeline.GetSourceKind(Noise.InstigatorId))
		&& IsTagVisible(Noise.Tag);
}
