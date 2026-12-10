// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Table/STableColumnCapsule.h"

class SWrapBox;
class UScriptStruct;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::Editor::DataStorage::Debug
{
	class FTableContentWindow;

	/**
	 * Everything about a table that does not fit in a viewer cell: which foreign key domains it takes part in and what its
	 * composition is. Built from the table manager's pull API, since neither is mirrored into a column.
	 *
	 * Given a table to compare against, the columns are shown as the difference from it rather than as a plain list.
	 */
	class STableInfoCard final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(STableInfoCard)
			: _ComparedTable(InvalidTableHandle)
			, _MirrorRow(InvalidRowHandle)
		{}
			/** The table this card's columns are read against, or invalid to list them without comparing. */
			SLATE_ARGUMENT(TableHandle, ComparedTable)

			/** The mirrored row describing this table, which is where its live row count is read from. */
			SLATE_ARGUMENT(RowHandle, MirrorRow)

			/** The window this card shows the table's rows in, shared with every other card. */
			SLATE_ARGUMENT(TSharedPtr<FTableContentWindow>, ContentWindow)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, ICoreProvider& InStorage, TableHandle InTable);

	private:
		FText BuildForeignKeyText(bool bInherited) const;
		TSharedRef<SWidget> MakeDetailRow(const FText& Label, const FText& Value) const;

		/** Fills the box with one capsule per column, in the order the archetype reports them, and returns the heading for them. */
		FText BuildColumnCapsules(const TSharedRef<SWrapBox>& Capsules) const;

		/**
		 * Fills the box with this table's columns marked against ComparedTable, then the columns only that table has, and
		 * returns the heading with the added and removed counts.
		 */
		FText BuildComparedColumnCapsules(const TSharedRef<SWrapBox>& Capsules) const;

		void AddCapsule(const TSharedRef<SWrapBox>& Capsules, const UScriptStruct* ColumnType, STableColumnCapsule::EState State) const;

		/**
		 * Whether the table, or the table it's a variant of, holds the table viewer's own row or cell widgets. Showing such a table
		 * builds widgets that add rows to it, and each new row that comes into view builds more.
		 */
		bool HoldsTableViewerWidgets() const;

		bool HasRows() const;
		bool CanShowContent() const;
		FText GetShowContentToolTip() const;
		FReply OnShowContentClicked();

		static constexpr float LabelSpacing = 6.0f;
		const FMargin CardPadding = FMargin(6.0f);
		const FMargin SectionPadding = FMargin(0.0f, 0.0f, 0.0f, 4.0f);
		const FMargin CapsulePadding = FMargin(0.0f, 0.0f, 3.0f, 3.0f);
		const FMargin ButtonPadding = FMargin(0.0f, 4.0f, 0.0f, 0.0f);

		ICoreProvider* Storage = nullptr;
		TableHandle Table = InvalidTableHandle;
		TableHandle ComparedTable = InvalidTableHandle;
		RowHandle MirrorRow = InvalidRowHandle;
		TSharedPtr<FTableContentWindow> ContentWindow;
		bool bHoldsTableViewerWidgets = false;
	};
} // namespace UE::Editor::DataStorage::Debug
