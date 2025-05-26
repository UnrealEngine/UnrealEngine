// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Docking/TabManager.h"
#include "ISlateIMContainer.h"
#include "Widgets/SCompoundWidget.h"

class SImTab;

class SLATEIM_API SImTabGroup : public SCompoundWidget, public ISlateIMContainer
{
	SLATE_DECLARE_WIDGET(SImTabGroup, SCompoundWidget)
	SLATE_IM_TYPE_DATA(SImTabGroup, ISlateIMContainer)
	
public:
	SLATE_BEGIN_ARGS(SImTabGroup)
		{}
		SLATE_ARGUMENT(FName, TabGroupId)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SImTabGroup() override;

	void BeginTabGroupUpdates();
	void FinalizeTabGroup();

	virtual int32 GetNumChildren() override;
	virtual FSlateIMChild GetChild(int32 Index) override;
	virtual void UpdateChild(FSlateIMChild Child, int32 Index, const FSlateIMSlotData& AlignmentData) override;
	virtual void RemoveUnusedChildren(int32 LastUsedChildIndex) override;

	virtual FSlateIMChild GetContainer() override
	{
		return AsShared();
	}

	FName GetTabGroupId() const;
	bool IsTabForegrounded(const FName& TabId) const;

	void SetSizeCoefficient(float SizeCoefficient);
	
	void BeginTabSplitter(EOrientation Orientation);
	void BeginTabStack();
	void EndTabLayoutNode();

	TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs& Args);
	TSharedPtr<SDockTab> ReuseTab(const FTabId& TabId) const;

private:
	struct FImTab
	{
		FName TabId = NAME_None;
		TSharedPtr<SImTab> TabWidget;
	};
	struct FImTabLayoutNode
	{
		TSharedRef<FTabManager::FLayoutNode> Node;
		int32 CurrentChildIndex = 0;
	};
	TSharedPtr<FTabManager> TabManager;
	TSharedPtr<FTabManager::FLayout> TabLayout;
	TArray<FImTabLayoutNode> WorkingLayoutNodeStack;
	TArray<FImTab> Tabs;
	FName TabGroupId = NAME_None;
	float CurrentSizeCoefficient = 1.f;
	bool bIsLayoutUpToDate = false;
};
