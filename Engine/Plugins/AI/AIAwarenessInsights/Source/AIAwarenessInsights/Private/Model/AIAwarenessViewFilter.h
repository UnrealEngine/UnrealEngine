// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

class FAIAwarenessTimeline;
struct FAIAwarenessGroupThreatRecord;
struct FAIAwarenessNoiseRecord;
struct FAIAwarenessShareRecord;
struct FAIAwarenessPerceivedRecord;
struct FAIAwarenessPerceptionStateRecord;

/**
 * What the AI Awareness views show. Shared by the Spatial layer, its control panel and the timing tracks, so a filter
 * hides the same stimuli everywhere. Every view asks the Is*Visible questions rather than testing settings itself.
 */
class FAIAwarenessViewFilter
{
public:
	// Settings (the panel's controls). Everything is visible by default.
	bool IsCategoryVisible(const FString& Category) const;
	void SetCategoryVisible(const FString& Category, bool bVisible);

	bool IsSourceVisible(const FString& SourceKind) const;
	void SetSourceVisible(const FString& SourceKind, bool bVisible);

	/** Noise tags only apply to hearing. */
	bool IsTagVisible(const FString& Tag) const;
	void SetTagVisible(const FString& Tag, bool bVisible);

	/** Lost stimuli (strength 0, e.g. lost line of sight) of non-hearing senses. */
	bool ShouldShowLostStimuli() const { return bShowLostStimuli; }
	void SetShowLostStimuli(bool bShow);

	/** Shares the receiver turned down. Off by default: most shares are rejected, and they change nothing. */
	bool ShouldShowRejectedShares() const { return bShowRejectedShares; }
	void SetShowRejectedShares(bool bShow);

	/** NPCs reporting threats to their group. */
	bool ShouldShowGroupReports() const { return bShowGroupReports; }
	void SetShowGroupReports(bool bShow);

	// Questions views ask.
	bool IsStimulusVisible(const FAIAwarenessTimeline& Timeline, const FAIAwarenessPerceivedRecord& Perceived) const;
	bool IsPerceptionChangeVisible(const FAIAwarenessTimeline& Timeline, const FAIAwarenessPerceptionStateRecord& Change) const;
	bool IsNoiseVisible(const FAIAwarenessTimeline& Timeline, const FAIAwarenessNoiseRecord& Noise) const;
	bool IsShareVisible(const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareRecord& Share) const;
	/** Reports and reporters leaving; a group forgetting a target is always visible with the Sharing category. */
	bool IsGroupThreatVisible(const FAIAwarenessTimeline& Timeline, const FAIAwarenessGroupThreatRecord& Change) const;

	/** Changes whenever a setting changes, so views know to rebuild. */
	uint32 GetChangeSerial() const { return ChangeSerial; }

private:
	static void SetMember(TSet<FString>& HiddenSet, const FString& Value, bool bVisible);

	TSet<FString> HiddenCategories;
	TSet<FString> HiddenSources;
	TSet<FString> HiddenTags;
	bool bShowLostStimuli = true;
	bool bShowRejectedShares = false;
	bool bShowGroupReports = true;
	uint32 ChangeSerial = 0;
};
