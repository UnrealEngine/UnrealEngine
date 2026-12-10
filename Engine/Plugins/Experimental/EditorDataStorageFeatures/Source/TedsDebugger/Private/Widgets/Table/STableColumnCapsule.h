// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Styling/SlateBrush.h"
#include "Styling/SlateColor.h"
#include "Widgets/SCompoundWidget.h"

class UScriptStruct;

namespace UE::Editor::DataStorage::Debug
{
	/** A single column of a table, shown as a chip so a table's whole composition can be read at a glance. */
	class STableColumnCapsule final : public SCompoundWidget
	{
	public:
		/** How the column compares to the table a card is being read against, when there is one. */
		enum class EState : uint8
		{
			/** Nothing to compare against. */
			Plain,
			/** The compared table has this column too, so it says nothing about the difference. */
			Shared,
			/** Here and not in the compared table. */
			Added,
			/** In the compared table and not here. */
			Removed
		};

		SLATE_BEGIN_ARGS(STableColumnCapsule)
		{}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const UScriptStruct* ColumnType, EState State);

	private:
		/** How a capsule marks out what kind of column it stands for. */
		struct FCapsuleStyle
		{
			const FSlateBrush* Icon = nullptr;
			FSlateColor Accent;
			FText Description;
		};

		/** The icon and the accent are chosen together, so a capsule's kind is decided in one place. */
		static FCapsuleStyle GetCapsuleStyle(const UScriptStruct* ColumnType);

		/** The glyph marking a column as gained or lost, or null for a column that is neither. */
		static const FSlateBrush* GetStateMarker(EState State);

		/** The color behind that glyph, green for gained and red for lost. */
		static FSlateColor GetStateMarkerBackground(EState State);

		/** The line added to the tooltip to say how the column compares, or empty text when there is nothing to compare. */
		static FText GetStateDescription(EState State);

		static constexpr float CapsuleCornerRadius = 4.0f;
		static constexpr float CapsuleOutlineWidth = 1.0f;
		static constexpr float IconSize = 12.0f;
		static constexpr float MarkerSize = 8.0f;
		static constexpr float MarkerCornerRadius = 2.0f;
		static constexpr float IconToNameSpacing = 3.0f;
		static constexpr float MarkerToIconSpacing = 3.0f;
		const FMargin CapsulePadding = FMargin(6.0f, 1.0f);
		const FMargin MarkerPadding = FMargin(2.0f, 1.0f);

		// Held by the widget because the brushes are built per capsule rather than taken from a style set.
		FSlateBrush CapsuleBrush;
		FSlateBrush MarkerBrush;
	};
} // namespace UE::Editor::DataStorage::Debug
