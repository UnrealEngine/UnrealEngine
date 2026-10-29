// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Docking/TabManager.h"
#include "ISlateIMContainer.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API SLATEIM_API

class SImTab;

class SImTabGroup : public SCompoundWidget, public ISlateIMContainer
{
	SLATE_DECLARE_WIDGET(SImTabGroup, SCompoundWidget)
	SLATE_IM_TYPE_DATA(SImTabGroup, ISlateIMContainer)
	
public:
	SLATE_BEGIN_ARGS(SImTabGroup)
		{}
		SLATE_ARGUMENT(FName, TabGroupId)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs);
	UE_API virtual ~SImTabGroup() override;

	UE_API void BeginTabGroupUpdates();
	UE_API void FinalizeTabGroup();

	UE_API virtual int32 GetNumChildren() override;
	UE_API virtual FSlateIMChild GetChild(int32 Index) override;
	UE_API virtual void UpdateChild(FSlateIMChild Child, int32 Index, const FSlateIMSlotData& AlignmentData) override;
	UE_API virtual void RemoveUnusedChildren(int32 LastUsedChildIndex) override;

	virtual FSlateIMChild GetContainer() override
	{
		return AsShared();
	}

	UE_API FName GetTabGroupId() const;
	UE_API bool IsTabForegrounded(const FName& TabId) const;

	UE_API void SetSizeCoefficient(float SizeCoefficient);
	
	UE_API void BeginTabSplitter(EOrientation Orientation);

	/** @param MinTabWidth See FTabManager::FStack::SetMinTabWidth */
	UE_API void BeginTabStack(float MinTabWidth);
	UE_API void EndTabLayoutNode();

	UE_API TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs& Args);
	UE_API TSharedPtr<SDockTab> ReuseTab(const FTabId& TabId) const;

	/** Tab of this group with this id, wherever it is in the group's children */
	UE_API TSharedPtr<SImTab> FindTab(const FName& TabId) const;

private:
	/** Closes the tab, removes it from the declared layout and releases it */
	void RemoveTab(const FName& TabId);

	/** Inserts the tab in the live layout next to a live tab of its declared stack, or of the group. Returns false if there is no live tab. */
	bool InsertTabInLiveLayout(const FName& TabId);

	bool IsTabLive(const FName& TabId) const;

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

	/** Tabs of the group by id, to reuse a tab when its position changes */
	TMap<FName, TSharedPtr<SImTab>> TabsById;

	/** Tab ids of the last update, to find the tabs added and removed */
	TArray<FName> PreviousTabIds;

	FName TabGroupId = NAME_None;
	float CurrentSizeCoefficient = 1.f;

	/** Whether the structure of the declared layout (splitters, stacks) changed since the last restore */
	bool bIsLayoutUpToDate = false;

	/** Whether the declared layout was restored once: tabs are then added to and removed from the live layout, which the user may have changed */
	bool bHasRestoredLayout = false;
};

#undef UE_API
