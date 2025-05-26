// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISlateIMContainer.h"
#include "Widgets/Docking/SDockTab.h"

class SImStackBox;

class SLATEIM_API SImTab : public SDockTab, public ISlateIMContainer
{
	SLATE_DECLARE_WIDGET(SImTab, SDockTab)
	SLATE_IM_TYPE_DATA(SImTab, ISlateIMContainer)
	
public:
	virtual int32 GetNumChildren() override;
	virtual FSlateIMChild GetChild(int32 Index) override;
	virtual void UpdateChild(FSlateIMChild Child, int32 Index, const FSlateIMSlotData& AlignmentData) override;
	virtual void RemoveUnusedChildren(int32 LastUsedChildIndex) override;

	virtual FSlateIMChild GetContainer() override
	{
		return AsShared();
	}

	void ForceCloseTab();

	FName TabId = NAME_None;
	FSlateIcon TabIcon;
	FText TabTitle = FText::GetEmpty();

private:
	TSharedPtr<SImStackBox> Container;
};
