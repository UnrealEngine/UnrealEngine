// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Decorators/TedsHoverDecoratorWidget.h"

#include "Columns/WidgetDecoratorColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Widgets/SCompoundWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TedsHoverDecoratorWidget)

namespace UE::Editor::DataStorage::Private
{
	/** Keeps FTedsWidgetHoveredTag on its widget row while the mouse is over its content. */
	class STedsHoverDecorator : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(STedsHoverDecorator)
			: _WidgetRow(InvalidRowHandle)
		{}
			/** The widget row that receives FTedsWidgetHoveredTag. */
			SLATE_ARGUMENT(RowHandle, WidgetRow)
			/** The decorated widget. */
			SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			WidgetRow = InArgs._WidgetRow;

			ChildSlot
			[
				InArgs._Content.Widget
			];
		}

		virtual ~STedsHoverDecorator() override
		{
			// The widget can go away while hovered (scrolled out of view, decorators re-applied), so don't leave the tag behind
			SetHovered(false);
		}

		virtual void OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			SCompoundWidget::OnMouseEnter(MyGeometry, MouseEvent);
			SetHovered(true);
		}

		virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override
		{
			SCompoundWidget::OnMouseLeave(MouseEvent);
			SetHovered(false);
		}

	private:
		void SetHovered(bool bInHovered)
		{
			if (bIsHovered == bInHovered)
			{
				return;
			}
			bIsHovered = bInHovered;

			// Looked up each time rather than cached, since the widget can outlive the data storage during shutdown
			ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (Storage && Storage->IsRowAvailable(WidgetRow))
			{
				if (bIsHovered)
				{
					Storage->ChangeColumns(WidgetRow).AddZeroed<FTedsWidgetHoveredTag>().Commit();
				}
				else
				{
					Storage->ChangeColumns(WidgetRow).Remove<FTedsWidgetHoveredTag>().Commit();
				}
			}
		}

		RowHandle WidgetRow = InvalidRowHandle;
		bool bIsHovered = false;
	};
} // namespace UE::Editor::DataStorage::Private

void UTedsHoverDecoratorFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;

	// Decorators apply to descendant purposes too, so registering on General.Cell makes hover tracking available to any widget made for
	// General.Cell or a purpose under it (e.g. SceneOutliner.Cell, TableViewer.Row) that opts in with FTedsTrackHoverTag
	const RowHandle GeneralPurpose = DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID());
	if (DataStorage.IsRowAvailable(GeneralPurpose))
	{
		DataStorageUi.RegisterDecoratorWidgetFactory<FTedsTrackHoverTag>(GeneralPurpose, FTedsHoverDecorator::StaticStruct());
	}
}

FTedsHoverDecorator::FTedsHoverDecorator()
	: FTedsDecoratorWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FTedsHoverDecorator::CreateDecoratorWidget(TSharedPtr<SWidget> InChildWidget,
	UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle DataRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	return SNew(UE::Editor::DataStorage::Private::STedsHoverDecorator)
		.WidgetRow(WidgetRow)
		[
			InChildWidget ? InChildWidget.ToSharedRef() : SNullWidget::NullWidget
		];
}
