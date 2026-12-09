// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Widgets/SCompoundWidget.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "MeshPartitionSccStatusWidget.generated.h"

struct FSccStateColumn;
struct FSlateBrush;

namespace UE::MeshPartition
{

	USTRUCT()
	struct FMeshPartitionSccStatusHeaderConstructor : public FSimpleWidgetConstructor
	{
		GENERATED_BODY()

	public:
		FMeshPartitionSccStatusHeaderConstructor();
		~FMeshPartitionSccStatusHeaderConstructor() override = default;

		virtual TSharedPtr<SWidget> CreateWidget(
			UE::Editor::DataStorage::ICoreProvider* DataStorage,
			UE::Editor::DataStorage::IUiProvider* DataStorageUi,
			UE::Editor::DataStorage::RowHandle TargetRow,
			UE::Editor::DataStorage::RowHandle WidgetRow,
			const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	};

	USTRUCT()
	struct FMeshPartitionSccStatusWidgetConstructor : public FSimpleWidgetConstructor
	{
		GENERATED_BODY()

	public:
		FMeshPartitionSccStatusWidgetConstructor();
		~FMeshPartitionSccStatusWidgetConstructor() override = default;

		virtual TSharedPtr<SWidget> CreateWidget(
			UE::Editor::DataStorage::ICoreProvider* DataStorage,
			UE::Editor::DataStorage::IUiProvider* DataStorageUi,
			UE::Editor::DataStorage::RowHandle TargetRow,
			UE::Editor::DataStorage::RowHandle WidgetRow,
			const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	};


	/**
	 * Revision control status icon for the package that owns the row's object. For modifier rows the
	 * object is the modifier component, whose package is the owning actor's (external) package, so this
	 * shows the revision control status of the actor file - mirroring the level editor outliner's column.
	 */
	class SMeshPartitionSccStatusWidget : public SCompoundWidget
	{
		using RowHandle = UE::Editor::DataStorage::RowHandle;

	public:
		SLATE_BEGIN_ARGS(SMeshPartitionSccStatusWidget) {}
		SLATE_END_ARGS()

		/** Construct this widget */
		void Construct(const FArguments& InArgs, const RowHandle& InTargetRow);

	private:
		RowHandle TargetRow;

		/** @return the revision control state of the package owning TargetRow's object, or null if unavailable */
		const FSccStateColumn* GetSccState() const;

		const FSlateBrush* GetStatusBrush() const;
		const FSlateBrush* GetStatusOverlayBrush() const;
		FText GetStatusTooltip() const;

		static UE::Editor::DataStorage::ICoreProvider* GetDataStorage();
	};
}
