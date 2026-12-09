// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/** @return The tab widget drawn with this id in this group, or null if the group has no tab with this id. */
	UE_API TSharedPtr<SImTab> FindTab(FName TabId) const;

	/**
	 * Marks the tab as drawn this frame. Tabs not drawn in a frame are removed in FinalizeTabGroup.
	 * @return false if the tab was already drawn this frame (duplicate tab id), true otherwise.
	 */
	UE_API bool BeginTabDraw(FName TabId);

	/** @return true if the user closed this tab and it was not reopened since. */
	UE_API bool IsTabClosedByUser(FName TabId) const;

	/**
	 * Puts back a tab the user closed: next to a live tab of its declared stack (or of the group) as the foreground tab, else by a restore of the declared layout.
	 * @return true if the tab was closed by the user and is now reopened.
	 */
	UE_API bool ReopenTab(FName TabId);

	/** Called when the user closes a closable tab of this group. Programmatic closes of removed tabs are ignored. */
	UE_API void HandleTabClosed(TSharedRef<SDockTab> ClosedTab);

	/** @return A hidden tab, not in the layout, that receives the content of a tab drawn twice in one frame. */
	UE_API TSharedRef<SImTab> GetDuplicateTabSink();

	/** Has the duplicate tab id error been reported for this group. Used to report it once. */
	bool HasReportedDuplicateTabId() const
	{
		return bReportedDuplicateTabId;
	}

	void SetReportedDuplicateTabId()
	{
		bReportedDuplicateTabId = true;
	}

	/** @return The tab manager of this group. Used by tests. */
	UE_API TSharedPtr<FTabManager> GetTabManager() const;

private:
	/** Closes the tab, removes it from the declared layout and releases it */
	void RemoveTab(const FName& TabId);

	/** Inserts the tab in the live layout next to a live tab of its declared stack, or of the group. Returns false if there is no live tab. */
	bool InsertTabInLiveLayout(const FName& TabId);

	/** @return true if the tab is in the live layout: it has a parent and the user did not close it */
	bool IsTabLive(const FName& TabId) const;

	struct FImTab
	{
		/** The tab widget for this id. BeginTab and the tab spawner reuse it. */
		TSharedPtr<SImTab> TabWidget;

		/** The layout stack that holds this tab */
		TWeakPtr<FTabManager::FStack> Stack;

		/** Set when the tab is drawn this frame. A tab not drawn in a frame is removed in FinalizeTabGroup. */
		bool bDrawnThisFrame = false;

		/** Set when the tab id is drawn and was not in the group: FinalizeTabGroup inserts it in the live layout */
		bool bAddedThisFrame = false;

		/** Set when the user closed the tab. The tab stays closed while it is drawn every frame. */
		bool bClosedByUser = false;
	};
	struct FImTabLayoutNode
	{
		TSharedRef<FTabManager::FLayoutNode> Node;
		int32 CurrentChildIndex = 0;
	};
	TSharedPtr<FTabManager> TabManager;
	TSharedPtr<FTabManager::FLayout> TabLayout;
	TArray<FImTabLayoutNode> WorkingLayoutNodeStack;

	/** Tabs of the group by id: the only tab state. A tab keeps its widget and its place in the user's layout when its position changes */
	TMap<FName, FImTab> TabsById;

	/** Tabs in draw order. Only a slot view for GetChild and GetNumChildren; TabsById owns the tab state. */
	TArray<TSharedPtr<SImTab>> Tabs;

	TSharedPtr<SImTab> DuplicateTabSink;

	FName TabGroupId = NAME_None;
	float CurrentSizeCoefficient = 1.f;

	/** Whether the structure of the declared layout (splitters, stacks) changed since the last restore */
	bool bIsLayoutUpToDate = false;

	/** Whether the declared layout was restored once: tabs are then added to and removed from the live layout, which the user may have changed */
	bool bHasRestoredLayout = false;

	bool bReportedDuplicateTabId = false;
};

#undef UE_API
