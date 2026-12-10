// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "DataStorage/Handles.h"
#include "Widgets/SCompoundWidget.h"

class FMenuBuilder;

namespace UE::Editor::DataStorage
{
	class FStatsWidgetQueryStack;
	class ICoreProvider;
	class IUiProvider;

	/**
	 * Lists the statistics of a single group along whichever axis the host has room for, so the same widget serves as a status bar
	 * strip and as a panel. The statistics one level below the group's root are listed, and anything below those details the entry
	 * above it.
	 *
	 * Example usage:
	 *	SNew(STedsStatsWidget)
	 *		.StatGroup("Tables")
	 *		.Orientation(Orient_Horizontal)
	 *
	 * A group that hasn't been added yet renders as nothing, as a group that only appears later in a session is a normal state.
	 */
	class STedsStatsWidget : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(STedsStatsWidget)
			: _StatGroup(NAME_None)
			, _Orientation(Orient_Horizontal)
		{
		}

		// Name the group's root is registered under in the statistics mapping domain.
		SLATE_ARGUMENT(FName, StatGroup)

		// Axis the statistics are listed along. Horizontal suits a status bar, vertical a panel.
		SLATE_ARGUMENT(EOrientation, Orientation)

		SLATE_END_ARGS()

		TEDSCOMPOSITEWIDGETS_API void Construct(const FArguments& InArgs);

		TEDSCOMPOSITEWIDGETS_API virtual void Tick(
			const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime) override;

	private:
		/** TEDS starts after the modules have loaded, which can be after this widget was built. */
		void ConnectToStorage();
		/** Looks up the group's root again and rebuilds the entries below it. */
		void RefreshEntries();
		TSharedRef<SWidget> CreateStatEntries() const;
		/**
		 * One statistic, showing the name it is published under followed by its value. The name takes any width the entry is
		 * given beyond what it needs, so values line up against the right edge wherever entries are stacked and sit against
		 * their name wherever the entry is only as wide as its contents.
		 */
		TSharedRef<SWidget> CreateStatEntry(RowHandle StatRow) const;
		/** A statistic that breaks down into others, shown as an entry that opens the breakdown as a menu. */
		TSharedRef<SWidget> CreateStatMenuEntry(RowHandle StatRow) const;
		TSharedRef<SWidget> CreateStatMenuContent(RowHandle StatRow) const;
		/** Lists a statistic's children, nesting a submenu wherever a child breaks down further. */
		void FillStatMenu(FMenuBuilder& MenuBuilder, RowHandle StatRow) const;
		/** The statistic's name as whoever registered a widget for that column presents it, tooltip and all. */
		TSharedRef<SWidget> CreateStatName(RowHandle StatRow) const;
		/**
		 * Builds a widget for each of the statistic's value columns, leaving what a value looks like to whoever registered a
		 * widget for the column carrying it, so a count, a percentage and a memory size all arrive here the same way.
		 */
		TSharedRef<SWidget> CreateStatValues(RowHandle StatRow) const;

		FName StatGroup;
		EOrientation Orientation = Orient_Horizontal;
		RowHandle GroupRow = InvalidRowHandle;
		FHierarchyHandle StatsHierarchy;
		TSharedPtr<FStatsWidgetQueryStack> StatsQueryStack;
		uint32 StatsRevision = 0;
		ICoreProvider* Storage = nullptr;
		IUiProvider* UiProvider = nullptr;
	};
} // namespace UE::Editor::DataStorage
