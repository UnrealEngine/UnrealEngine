// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "MeshPartitionSccStatusWidget.h"

#include "DataStorage/Features.h"
#include "ISourceControlModule.h"
#include "RevisionControlStyle/RevisionControlStyle.h"
#include "SourceControlMonitoringPolicy.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Images/SLayeredImage.h"
#include "Widgets/Layout/SBox.h"

#include "Columns/SlateHeaderColumns.h"
#include "Elements/Columns/TedsRevisionControlColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"

#define LOCTEXT_NAMESPACE "MeshPartitionSccStatusWidget"

namespace UE::MeshPartition
{

	//
	// FMeshPartitionSccStatusHeaderConstructor
	//

	FMeshPartitionSccStatusHeaderConstructor::FMeshPartitionSccStatusHeaderConstructor()
		: Super(StaticStruct())
	{
	}

	TSharedPtr<SWidget> FMeshPartitionSccStatusHeaderConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow, 
		UE::Editor::DataStorage::RowHandle WidgetRow, 
		const UE::Editor::DataStorage::FMetaDataView& Arguments)
	{
		DataStorage->AddColumn(WidgetRow, FHeaderWidgetSizeColumn
			{
				.ColumnSizeMode = EColumnSizeMode::Fixed,
				.Width = 24.0f
			});

		// matches the header of the level editor outliner's revision control column (TypedElementSCCWidget.cpp)
		const TSharedRef<SLayeredImage> HeaderRowIcon = SNew(SLayeredImage)
			.ColorAndOpacity(FSlateColor::UseForeground())
			.Image(FRevisionControlStyleManager::Get().GetBrush("RevisionControl.Icon"));

		HeaderRowIcon->AddLayer(TAttribute<const FSlateBrush*>::CreateLambda([]() -> const FSlateBrush*
		{
			if (ISourceControlModule::Get().IsEnabled())
			{
				return FRevisionControlStyleManager::Get().GetBrush("RevisionControl.Icon.ConnectedBadge");
			}
			return nullptr;
		}));

		return SNew(SBox)
			.MinAspectRatio(1.0f)
			.MaxAspectRatio(1.0f)
			.ToolTipText(LOCTEXT("MeshPartitionSccStatusWidget_Header", "Revision Control"))
			[
				HeaderRowIcon
			];
	}

	//
	// FMeshPartitionSccStatusWidgetConstructor
	//

	FMeshPartitionSccStatusWidgetConstructor::FMeshPartitionSccStatusWidgetConstructor()
		: Super(StaticStruct())
	{
	}

	TSharedPtr<SWidget> FMeshPartitionSccStatusWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments)
	{
		return SNew(SMeshPartitionSccStatusWidget, TargetRow);
	}

	//
	// SMeshPartitionSccStatusWidget
	//

	void SMeshPartitionSccStatusWidget::Construct(const FArguments& InArgs, const RowHandle& InTargetRow)
	{
		TargetRow = InTargetRow;

		// Request a fresh revision control status for this row's package
		if (Editor::RevisionControl::IsLazySCCProviderActive())
		{
			if (Editor::DataStorage::ICoreProvider* const DataStorage = GetDataStorage())
			{
				DataStorage->AddColumn<FSCCStatusUpdateRequiredTag>(TargetRow);
			}
		}

		const TSharedRef<SLayeredImage> StatusImage = SNew(SLayeredImage)
			.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
			.Image(this, &SMeshPartitionSccStatusWidget::GetStatusBrush)
			.ToolTipText(this, &SMeshPartitionSccStatusWidget::GetStatusTooltip);
		StatusImage->AddLayer(TAttribute<const FSlateBrush*>::CreateSP(this, &SMeshPartitionSccStatusWidget::GetStatusOverlayBrush));

		ChildSlot
			[
				SNew(SBox)
				.WidthOverride(16.0f)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					StatusImage
				]
			];
	}

	const FSccStateColumn* SMeshPartitionSccStatusWidget::GetSccState() const
	{
		Editor::DataStorage::ICoreProvider* DataStorage = GetDataStorage();
		if (DataStorage)
		{
			const FTypedElementPackageReference* PackageReference = DataStorage->GetColumn<FTypedElementPackageReference>(TargetRow);
			if (PackageReference)
			{
				return DataStorage->GetColumn<FSccStateColumn>(PackageReference->Row);
			}
		}
		return nullptr;
	}

	const FSlateBrush* SMeshPartitionSccStatusWidget::GetStatusBrush() const
	{
		const FSccStateColumn* State = GetSccState();
		if (State != nullptr && !State->IconStyleName.IsNone())
		{
			return FSlateIcon(State->IconStyleSetName, State->IconStyleName).GetIcon();
		}
		return nullptr;
	}

	const FSlateBrush* SMeshPartitionSccStatusWidget::GetStatusOverlayBrush() const
	{
		const FSccStateColumn* State = GetSccState();
		if (State != nullptr && !State->IconOverlayName.IsNone())
		{
			return FSlateIcon(State->IconStyleSetName, State->IconStyleName, NAME_None, State->IconOverlayName).GetOverlayIcon();
		}
		return nullptr;
	}

	FText SMeshPartitionSccStatusWidget::GetStatusTooltip() const
	{
		const FSccStateColumn* State = GetSccState();
		return State != nullptr ? State->DisplayTooltip : FText::GetEmpty();
	}

	UE::Editor::DataStorage::ICoreProvider* SMeshPartitionSccStatusWidget::GetDataStorage()
	{
		using namespace UE::Editor::DataStorage;
		return GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	}

}

#undef LOCTEXT_NAMESPACE
