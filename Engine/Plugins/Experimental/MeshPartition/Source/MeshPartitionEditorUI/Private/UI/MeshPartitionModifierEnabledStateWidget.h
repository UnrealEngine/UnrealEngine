// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Widgets/Images/SImage.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "MeshPartitionModifierEnabledStateWidget.generated.h"

struct FSlateBrush;

namespace UE::MeshPartition
{
	class UModifierComponent;

	USTRUCT()
	struct FMeshPartitionModifierEnabledStateHeaderConstructor : public FSimpleWidgetConstructor
	{
		GENERATED_BODY()

	public:
		FMeshPartitionModifierEnabledStateHeaderConstructor();
		~FMeshPartitionModifierEnabledStateHeaderConstructor() override = default;

		virtual TSharedPtr<SWidget> CreateWidget(
			UE::Editor::DataStorage::ICoreProvider* DataStorage,
			UE::Editor::DataStorage::IUiProvider* DataStorageUi,
			UE::Editor::DataStorage::RowHandle TargetRow,
			UE::Editor::DataStorage::RowHandle WidgetRow,
			const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	};

	USTRUCT()
	struct FMeshPartitionModifierEnabledStateWidgetConstructor : public FSimpleWidgetConstructor
	{
		GENERATED_BODY()

	public:
		FMeshPartitionModifierEnabledStateWidgetConstructor();
		~FMeshPartitionModifierEnabledStateWidgetConstructor() override = default;

		virtual TSharedPtr<SWidget> CreateWidget(
			UE::Editor::DataStorage::ICoreProvider* DataStorage,
			UE::Editor::DataStorage::IUiProvider* DataStorageUi,
			UE::Editor::DataStorage::RowHandle TargetRow,
			UE::Editor::DataStorage::RowHandle WidgetRow,
			const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	};

	/**
	 * Three-way enabled-state switch for a modifier row. Shows whether the modifier is enabled,
	 * temporarily disabled only in the editor, or fully disabled. Clicking cycles through the states:
	 * Enabled -> Disabled in Editor -> Disabled -> Enabled.
	 *
	 * While code (e.g. an executing PCG graph) holds a reusable modifier disabled, the widget shows a
	 * dimmed disabled-in-editor icon and ignores clicks; it reverts to the user-set state once released.
	 */
	class SMeshPartitionModifierEnabledStateWidget : public SImage
	{
		using RowHandle = UE::Editor::DataStorage::RowHandle;

	public:
		SLATE_BEGIN_ARGS(SMeshPartitionModifierEnabledStateWidget) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const RowHandle& InTargetRow);

	private:
		enum class EModifierState : uint8
		{
			Enabled,
			DisabledInEditor,
			Disabled,
			// Held disabled by code (e.g. an executing PCG graph); read-only until released.
			DisabledByCode
		};

		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;

		FReply HandleClick();

		/** @return the modifier backing TargetRow, or null if the row is gone */
		UModifierComponent* GetModifier() const;

		EModifierState GetState() const;

		const FSlateBrush* GetStateBrush() const;
		virtual FSlateColor GetForegroundColor() const override;
		FText GetStateToolTip() const;

		RowHandle TargetRow;
	};
}
