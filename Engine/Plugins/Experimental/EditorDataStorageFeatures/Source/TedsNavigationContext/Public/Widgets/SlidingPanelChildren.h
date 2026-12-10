// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Layout/Children.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWidget.h"

#include <type_traits>

namespace UE::Editor::DataStorage::NavigationContext
{

template<typename HeaderType, typename ContentType>
class SSlidingPanelArea;

/** User-accessible Layout state a sliding panel area tracks for each of its panels. */
struct FSlidingPanelState
{
	/** Width the user resized the panel to. Panels without an override share the area's spare space. */
	TOptional<float> WidthOverride;

	/** When set, the panel fills the whole area except for the headers of the other panels. */
	bool bFull = false;
};

/** A single sliding panel: a narrow header strip followed by the panel content. */
template<typename HeaderType, typename ContentType>
struct TSlidingPanelEntry
{
	TSharedRef<HeaderType> Header;
	TSharedRef<ContentType> Content;
	FSlidingPanelState State;

	/**
	 * An area-unique ID for the entry.
	 */
	uint32 Id = 0;

	/**
	 * Set once the panel is removed. The area keeps a leaving panel laid out, but no longer counts it as a panel, while
	 * it slides out, then discards it.
	 */
	bool bIsLeaving = false;
};

namespace SlidingPanelPrivate
{
	/** @return the ancestor of Widget (or Widget itself) whose parent is Owner, or null if Widget isn't beneath Owner. */
	inline const SWidget* FindChildContaining(const SWidget& Owner, const SWidget& Widget)
	{
		const SWidget* Current = &Widget;
		TSharedPtr<SWidget> Parent = Current->GetParentWidget();
		while (Parent)
		{
			if (Parent.Get() == &Owner)
			{
				return Current;
			}

			Current = Parent.Get();
			Parent = Current->GetParentWidget();
		}
		return nullptr;
	}
} // namespace SlidingPanelPrivate

/**
 * Child container for SSlidingPanelArea. Each panel is stored as one entry that pairs its header and content
 * widgets with its layout state.
 *
 * Removed panels aren't dropped straight away. They stay attached, still painted but no longer counted as panels, until
 * the owning area has animated them out. Panel indices only ever count the current panels.
 */
template<typename HeaderType, typename ContentType>
class TSlidingPanelChildren final : public FChildren
{
public:
	using FEntry = TSlidingPanelEntry<HeaderType, ContentType>;

	explicit TSlidingPanelChildren(SWidget* InOwner)
		: FChildren(InOwner)
	{
		static_assert(std::is_base_of_v<SWidget, HeaderType>, "The sliding panel header type must derive from SWidget.");
		static_assert(std::is_base_of_v<SWidget, ContentType>, "The sliding panel content type must derive from SWidget.");
	}

	TSlidingPanelChildren(std::nullptr_t) = delete;

	// FChildren interface
	virtual int32 Num() const override
	{
		return Entries.Num() * WidgetsPerPanel;
	}

	virtual TSharedRef<SWidget> GetChildAt(int32 ChildIndex) override
	{
		return GetWidgetAt(ChildIndex);
	}

	virtual TSharedRef<const SWidget> GetChildAt(int32 ChildIndex) const override
	{
		return GetWidgetAt(ChildIndex);
	}
	// End of FChildren interface

	int32 NumPanels() const
	{
		int32 NumPanels = 0;
		for (const FEntry& Entry : Entries)
		{
			NumPanels += Entry.bIsLeaving ? 0 : 1;
		}
		return NumPanels;
	}

	bool IsValidPanelIndex(int32 PanelIndex) const
	{
		return FindEntryIndex(PanelIndex) != INDEX_NONE;
	}

	/** @return a counter that changes whenever panels are added, removed, moved, replaced or have their state changed. */
	uint32 GetLayoutVersion() const
	{
		return LayoutVersion;
	}

	/**
	 * @return a counter that changes whenever panels are added, removed or moved. Unlike the layout version, replacing a
	 * panel's widgets, changing its state or discarding a panel that has finished leaving doesn't change it.
	 */
	uint32 GetPanelListVersion() const
	{
		return PanelListVersion;
	}

	/** Appends a panel. @return the index of the new panel. */
	int32 AddPanel(const TSharedRef<HeaderType>& Header, const TSharedRef<ContentType>& Content)
	{
		const int32 PanelIndex = NumPanels();
		InsertPanel(Header, Content, PanelIndex);
		return PanelIndex;
	}

	/** Inserts a panel with default layout state at the given index. */
	void InsertPanel(const TSharedRef<HeaderType>& Header, const TSharedRef<ContentType>& Content, int32 PanelIndex)
	{
		DiscardLeavingEntriesUsing(Header.Get());
		DiscardLeavingEntriesUsing(Content.Get());

		GetOwner().Invalidate(EInvalidateWidgetReason::ChildOrder);
		++LayoutVersion;
		++PanelListVersion;

		FEntry& Entry = Entries.Insert_GetRef(FEntry{ Header, Content, FSlidingPanelState(), NextPanelId++ }, GetInsertionEntryIndex(PanelIndex));
		AttachWidget(Entry.Header);
		AttachWidget(Entry.Content);
	}

	/** Moves a panel, keeping its widgets and layout state. ToIndex is the panel's index once the move is done. */
	void MovePanel(int32 FromIndex, int32 ToIndex)
	{
#if UE_WITH_SLATE_CHILDREN_DEBUGGING
		checkfSlow(!Debug_bIsIteratingChildren, TEXT("Moving a panel while iterating on the children will likely result in a crash"));
#endif
		if (FromIndex == ToIndex)
		{
			return;
		}

		GetOwner().Invalidate(EInvalidateWidgetReason::ChildOrder);
		++LayoutVersion;
		++PanelListVersion;

		const int32 FromEntryIndex = GetEntryIndex(FromIndex);
		FEntry Entry = MoveTemp(Entries[FromEntryIndex]);
		Entries.RemoveAt(FromEntryIndex);
		Entries.Insert(MoveTemp(Entry), GetInsertionEntryIndex(ToIndex));
	}

	/** Removes a panel. Its widgets stay attached until the area has animated it out. */
	void RemovePanelAt(int32 PanelIndex)
	{
#if UE_WITH_SLATE_CHILDREN_DEBUGGING
		checkfSlow(!Debug_bIsIteratingChildren, TEXT("Removing a panel while iterating on the children will likely result in a crash"));
#endif
		GetOwner().Invalidate(EInvalidateWidgetReason::Layout);
		++LayoutVersion;
		++PanelListVersion;

		Entries[GetEntryIndex(PanelIndex)].bIsLeaving = true;
	}

	/** Removes every panel. Their widgets stay attached until the area has animated them out. */
	void EmptyPanels()
	{
#if UE_WITH_SLATE_CHILDREN_DEBUGGING
		checkfSlow(!Debug_bIsIteratingChildren, TEXT("Emptying the children while iterating on them will likely result in a crash"));
#endif
		GetOwner().Invalidate(EInvalidateWidgetReason::Layout);
		++LayoutVersion;
		++PanelListVersion;

		for (FEntry& Entry : Entries)
		{
			Entry.bIsLeaving = true;
		}
	}

	/** Swaps the header of a panel while keeping its content and layout state. */
	void ReplaceHeader(int32 PanelIndex, const TSharedRef<HeaderType>& NewHeader)
	{
		if (GetHeader(PanelIndex) != NewHeader)
		{
			DiscardLeavingEntriesUsing(NewHeader.Get());
			ReplaceWidget(Entries[GetEntryIndex(PanelIndex)].Header, NewHeader);
		}
	}

	/** Swaps the content of a panel while keeping its header and layout state. */
	void ReplaceContent(int32 PanelIndex, const TSharedRef<ContentType>& NewContent)
	{
		if (GetContent(PanelIndex) != NewContent)
		{
			DiscardLeavingEntriesUsing(NewContent.Get());
			ReplaceWidget(Entries[GetEntryIndex(PanelIndex)].Content, NewContent);
		}
	}

	/** @return The header at the given Panel Index. */
	const TSharedRef<HeaderType>& GetHeader(int32 PanelIndex) const
	{
		return Entries[GetEntryIndex(PanelIndex)].Header;
	}

	/** @return The content at the given Panel Index. */
	const TSharedRef<ContentType>& GetContent(int32 PanelIndex) const
	{
		return Entries[GetEntryIndex(PanelIndex)].Content;
	}

	/** @return The state at the given Panel Index. */
	const FSlidingPanelState& GetPanelState(int32 PanelIndex) const
	{
		return Entries[GetEntryIndex(PanelIndex)].State;
	}

	/**
	 * @return the index of the panel whose header or content is, or contains, the given widget, or INDEX_NONE.
	 * Relies on Slate's parent links, so widgets hosted outside the area's hierarchy (e.g. in menus) aren't found.
	 */
	int32 FindPanelContaining(const TSharedRef<SWidget>& Widget) const
	{
		const SWidget* PanelWidget = SlidingPanelPrivate::FindChildContaining(GetOwner(), Widget.Get());
		return PanelWidget ? FindPanelOf(*PanelWidget) : INDEX_NONE;
	}

	/** @return the index of the panel whose header or content is exactly the given widget, or INDEX_NONE. */
	int32 FindPanel(const TSharedRef<SWidget>& Widget) const
	{
		return FindPanelOf(Widget.Get());
	}
	
	/** @return The panel index of the header identified by the supplied predicate. */
	int32 FindPanelIndexOfHeader(TFunctionRef<bool (const TSharedRef<HeaderType>&)> Predicate) const
	{
		int32 PanelIndex = INDEX_NONE;
		for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
		{
			if (Entries[EntryIndex].bIsLeaving) continue;
			
			++PanelIndex;
			
			if (Predicate(Entries[EntryIndex].Header))
			{
				return PanelIndex;
			}
		}
		return INDEX_NONE;
	}
	
	// FChildren interface
	virtual int32 NumSlot() const override
	{
		return 0;
	}

	virtual const FSlotBase& GetSlotAt(int32 ChildIndex) const override
	{
		// Panels are slotless; Slate only reaches this through NumSlot(), which reports none.
		static FSlotBase NullSlot;
		check(false);
		return NullSlot;
	}

protected:
	virtual FWidgetRef GetChildRefAt(int32 ChildIndex) override
	{
		return FWidgetRef(ReferenceConstruct, GetWidgetAt(ChildIndex).Get());
	}

	virtual FConstWidgetRef GetChildRefAt(int32 ChildIndex) const override
	{
		return FConstWidgetRef(ReferenceConstruct, GetWidgetAt(ChildIndex).Get());
	}
	// End of FChildren interface

private:
	friend class SSlidingPanelArea<HeaderType, ContentType>;

	/** Leaving panels aren't panels anymore, so they are never found. */
	int32 FindPanelOf(const SWidget& Widget) const
	{
		int32 PanelIndex = 0;
		for (const FEntry& Entry : Entries)
		{
			if (Entry.bIsLeaving)
			{
				continue;
			}

			if (UsesWidget(Entry, Widget))
			{
				return PanelIndex;
			}
			++PanelIndex;
		}
		return INDEX_NONE;
	}

	static bool UsesWidget(const FEntry& Entry, const SWidget& Widget)
	{
		return static_cast<const SWidget*>(&Entry.Header.Get()) == &Widget
			|| static_cast<const SWidget*>(&Entry.Content.Get()) == &Widget;
	}

	/** Entries are every panel still laid out, in order: the current panels plus any that are still leaving. */
	int32 NumEntries() const
	{
		return Entries.Num();
	}

	const FEntry& GetEntry(int32 EntryIndex) const
	{
		return Entries[EntryIndex];
	}

	bool IsEntryLeaving(int32 EntryIndex) const
	{
		return Entries[EntryIndex].bIsLeaving;
	}

	/** Like FindEntryIndex, but the panel index must be valid. */
	int32 GetEntryIndex(int32 PanelIndex) const
	{
		const int32 EntryIndex = FindEntryIndex(PanelIndex);
		checkf(EntryIndex != INDEX_NONE, TEXT("Invalid sliding panel index %d."), PanelIndex);
		return EntryIndex;
	}

	/** @return the entry of a panel, or INDEX_NONE if there is no such panel. */
	int32 FindEntryIndex(int32 PanelIndex) const
	{
		int32 RemainingPanels = PanelIndex;
		for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
		{
			if (!Entries[EntryIndex].bIsLeaving && RemainingPanels-- == 0)
			{
				return EntryIndex;
			}
		}
		return INDEX_NONE;
	}

	/** @return the panel index of an entry, or INDEX_NONE for a leaving entry. */
	int32 GetPanelIndex(int32 EntryIndex) const
	{
		if (Entries[EntryIndex].bIsLeaving)
		{
			return INDEX_NONE;
		}

		int32 PanelIndex = 0;
		for (int32 PreviousIndex = 0; PreviousIndex < EntryIndex; ++PreviousIndex)
		{
			PanelIndex += Entries[PreviousIndex].bIsLeaving ? 0 : 1;
		}
		return PanelIndex;
	}

	/** Only for writes; handing out mutable state is treated as a layout change. */
	FSlidingPanelState& GetMutableEntryState(int32 EntryIndex)
	{
		++LayoutVersion;
		return Entries[EntryIndex].State;
	}

	/** Drops a leaving entry for good, detaching its widgets. */
	void DiscardLeavingEntry(int32 EntryIndex)
	{
#if UE_WITH_SLATE_CHILDREN_DEBUGGING
		checkfSlow(!Debug_bIsIteratingChildren, TEXT("Removing a panel while iterating on the children will likely result in a crash"));
#endif
		if (!ensure(Entries[EntryIndex].bIsLeaving))
		{
			return;
		}

		GetOwner().Invalidate(EInvalidateWidgetReason::ChildOrder);
		++LayoutVersion;

		// Holding a copy keeps the widgets alive until they are fully out of the array,
		// in case their destructors query the children.
		const FEntry RemovedEntry = Entries[EntryIndex];
		DetachWidget(RemovedEntry.Header);
		DetachWidget(RemovedEntry.Content);
		Entries.RemoveAt(EntryIndex);
	}

	/** A widget can only have one parent, so a leaving entry gives up a widget as soon as it is reused. */
	void DiscardLeavingEntriesUsing(const SWidget& Widget)
	{
		for (int32 EntryIndex = Entries.Num() - 1; EntryIndex >= 0; --EntryIndex)
		{
			if (Entries[EntryIndex].bIsLeaving && UsesWidget(Entries[EntryIndex], Widget))
			{
				DiscardLeavingEntry(EntryIndex);
			}
		}
	}

	/** New panels go after any leaving entries in their way, so they draw over them. */
	int32 GetInsertionEntryIndex(int32 PanelIndex) const
	{
		const int32 EntryIndex = FindEntryIndex(PanelIndex);
		return EntryIndex != INDEX_NONE ? EntryIndex : Entries.Num();
	}

	TSharedRef<SWidget> GetWidgetAt(int32 ChildIndex) const
	{
		const FEntry& Entry = Entries[ChildIndex / WidgetsPerPanel];
		if (ChildIndex % WidgetsPerPanel == 0)
		{
			return Entry.Header;
		}
		return Entry.Content;
	}

	template<typename WidgetType>
	void ReplaceWidget(TSharedRef<WidgetType>& Slot, const TSharedRef<WidgetType>& NewWidget)
	{
		if (Slot == NewWidget)
		{
			return;
		}

		GetOwner().Invalidate(EInvalidateWidgetReason::ChildOrder);
		++LayoutVersion;

		const TSharedRef<WidgetType> OldWidget = Slot;
		DetachWidget(OldWidget);
		Slot = NewWidget;
		AttachWidget(NewWidget);
	}

	void AttachWidget(const TSharedRef<SWidget>& Widget)
	{
		if (Widget != SNullWidget::NullWidget)
		{
			Widget->AssignParentWidget(GetOwner().AsShared());
		}
	}

	void DetachWidget(const TSharedRef<SWidget>& Widget)
	{
		if (Widget != SNullWidget::NullWidget)
		{
			Widget->ConditionallyDetatchParentWidget(&GetOwner());
		}
	}

	/** Header and content. */
	static constexpr int32 WidgetsPerPanel = 2;

	/** Every panel still laid out, in order. Panels are the entries that aren't leaving. */
	TArray<FEntry> Entries;
	uint32 NextPanelId = 1;
	uint32 LayoutVersion = 0;
	uint32 PanelListVersion = 0;
};

} // namespace UE::Editor::DataStorage::NavigationContext
