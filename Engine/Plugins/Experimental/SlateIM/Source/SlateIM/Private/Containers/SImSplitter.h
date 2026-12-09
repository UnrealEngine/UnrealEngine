// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ISlateIMContainer.h"
#include "Widgets/Layout/SSplitter.h"

class SBox;

class SImSplitter : public SSplitter, public ISlateIMContainer
{
	SLATE_DECLARE_WIDGET(SImSplitter, SSplitter)
	SLATE_IM_TYPE_DATA(SImSplitter, ISlateIMContainer)

public:
	FName GetSplitterId() const { return SplitterId; }
	void SetSplitterId(FName InSplitterId) { SplitterId = InSplitterId; }

	// Slot-creation defaults consumed by UpdateChild's add-slot branch. NextSizeCoefficient is
	// honored only at creation so drag-adjusted SizeValue is preserved across frames.
	void SetNextSizeCoefficient(float InCoefficient) { NextSizeCoefficient = InCoefficient; }
	void SetNextChildMinSize(float InMinSize) { NextChildMinSize = InMinSize; }
	void SetNextSizeRule(SSplitter::ESizeRule InSizeRule) { NextSizeRule = InSizeRule; }

	// Live writes for an existing slot. The IM FWidgetScope skips UpdateChild when the slot's
	// alignment-data hash is unchanged, so these are how runtime changes to splitter-specific
	// knobs reach the slot. No-op if SlotIndex is not yet a valid slot
	void ApplyLiveSizeRule(int32 SlotIndex, SSplitter::ESizeRule SizeRule);
	void ApplyLiveMinSize(int32 SlotIndex, float MinSize);

	// Splitter-wide handle thickness. Reads/writes the protected SSplitter member.
	void SetPhysicalHandleSize(float InHandleSize);

	// ISlateIMContainer
	virtual int32 GetNumChildren() override;
	virtual FSlateIMChild GetChild(int32 Index) override;
	virtual void UpdateChild(FSlateIMChild Child, int32 Index, const FSlateIMSlotData& AlignmentData) override;
	virtual void RemoveUnusedChildren(int32 LastUsedChildIndex) override;
	virtual FSlateIMChild GetContainer() override { return AsShared(); }

private:
	FName SplitterId = NAME_None;
	float NextSizeCoefficient = 1.0f;
	float NextChildMinSize = 0.0f;
	SSplitter::ESizeRule NextSizeRule = SSplitter::FractionOfParent;
};
