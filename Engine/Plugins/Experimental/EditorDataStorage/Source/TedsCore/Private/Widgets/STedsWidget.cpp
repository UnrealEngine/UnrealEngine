// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "STedsWidget.h"

#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

namespace UE::Editor::DataStorage::TedsWidget::Private
{
	bool bUseDefaultAttributeBindings = false;

	static FAutoConsoleVariableRef CVarUseDefaultAttributeBindings(
		TEXT("TEDS.UI.UseDefaultAttributeBindings"),
		bUseDefaultAttributeBindings,
		TEXT("If true, widgets created through TEDS UI will provide a default set of attribute bindings. Does not apply to existing widgets retroactively"),
		ECVF_Default
	);
}

namespace UE::Editor::DataStorage::Widgets
{
	STedsWidget::~STedsWidget()
	{
		if (ICoreProvider* Storage = GetStorageIfAvailable())
		{
			if (Storage->IsRowAvailable(UiRowHandle))
			{
				// If this widget row is marked for deletion when the widget instance is deleted, remove the row
				if (Storage->HasColumns<FTypedElementSlateWidgetReferenceDeletesRowTag>(UiRowHandle))
				{
					Storage->RemoveRow(UiRowHandle);
				}
				// Otherwise unlink the widget reference columns
				else
				{
					Storage->RemoveColumns<FTypedElementSlateWidgetReferenceColumn, FTedsWidgetDataColumn>(UiRowHandle);
				}
			}
		}
	}

	void STedsWidget::Construct(const FArguments& InArgs)
	{
		UiRowHandle = InArgs._UiRowHandle;

		// If the Ui row wasn't already registered externally, register it with Teds
		if (UiRowHandle == InvalidRowHandle)
		{
			RegisterTedsWidget(InArgs._Content.Widget);
		}

		// Link this container to the row, regardless of whether the row was registered here or externally
		if (ICoreProvider* Storage = GetStorageIfAvailable())
		{
			if (FTedsWidgetDataColumn* TedsWidgetDataColumn = Storage->GetColumn<FTedsWidgetDataColumn>(UiRowHandle))
			{
				TedsWidgetDataColumn->TedsWidget = SharedThis(this);
			}
		}

		if (TedsWidget::Private::bUseDefaultAttributeBindings)
		{
			FAttributeBinder Binder(UiRowHandle, GetStorageIfAvailable());

			SetColorAndOpacity(Binder.BindData(&FSlateColorColumn::Color, [](const FSlateColor& InColor)
			{
				if(InColor.IsColorSpecified())
				{
					return InColor.GetSpecifiedColor();
				}

				return FLinearColor::White;
			}, FSlateColor::UseForeground()));
		}

		// Only set content when actual content was supplied at construction. Calling SetContent(SNullWidget) 
		// at this point would strip the widget constructor's additional columns that have been eagerly added,
		// this firing OnRemove observers (and decorator teardown) mid-construction; Skipping the empty init
		// leaves those columns in place. 
		// Explicit runtime SetContent(SNullWidget)  is a separate call and still clears the columns as intended.
		//
		if (InArgs._Content.Widget != SNullWidget::NullWidget)
		{
			SetContent(InArgs._Content.Widget);
		}
	}

	void STedsWidget::RegisterTedsWidget(const TSharedPtr<SWidget>& InContentWidget)
	{
		using namespace UE::Editor::DataStorage;
		ICoreProvider* Storage = GetStorageIfAvailable();
		IUiProvider* StorageUi = GetStorageUiIfAvailable();

		// If TEDS is not enabled, STedsWidget will just behave like a regular widget
		if (!Storage || !StorageUi)
		{
			return;
		}
		
		const TableHandle WidgetTable = StorageUi->GetWidgetTable();
		if (WidgetTable == InvalidTableHandle)
		{
			return;
		}
		
		UiRowHandle = Storage->AddRow(WidgetTable);
		
		if (FTypedElementSlateWidgetReferenceColumn* WidgetReferenceColumn = Storage->GetColumn<FTypedElementSlateWidgetReferenceColumn>(UiRowHandle))
		{
			WidgetReferenceColumn->Widget = InContentWidget;
		}
	}

	void STedsWidget::SetContent(const TSharedRef< SWidget >& InContent)
	{
		SetDecoratedContent(InContent, InContent);
	}

	void STedsWidget::SetDecoratedContent(const TSharedRef< SWidget >& InWidget, const TSharedRef< SWidget >& InDecoratedWidget)
	{
		if (ICoreProvider* Storage = GetStorageIfAvailable())
		{
			FTypedElementSlateWidgetReferenceColumn* WidgetReferenceColumn = Storage->GetColumn<FTypedElementSlateWidgetReferenceColumn>(UiRowHandle);
			const FTedsWidgetDataColumn* TedsWidgetDataColumn = Storage->GetColumn<FTedsWidgetDataColumn>(UiRowHandle);

			if (WidgetReferenceColumn && TedsWidgetDataColumn)
			{
				// First we set the widget reference on the column. This is the undecorated widget so decorators can be re-created around it.
				WidgetReferenceColumn->Widget = InWidget;

				if (IUiProvider::FWidgetConstructorPtr Constructor = TedsWidgetDataColumn->WidgetConstructor.Pin())
				{
					TConstArrayView<const UScriptStruct*> AdditionalColumns = Constructor->GetAdditionalColumnsList();
					
					// When we are setting valid content, we want to add the additional columns to the widget row so it gets picked up by any queries
					// the widget constructor requires.
					if (InWidget != SNullWidget::NullWidget)
					{
						Storage->AddColumns(UiRowHandle, AdditionalColumns);
					}
					// If we are setting to null content, i.e removing the widget we also remove the additional columns so the row stops matching any
					// queries designed to operate on the widget
					else
					{
						// RemoveColumns ensures if the columns don't exist on the row
						if (Storage->HasColumns(UiRowHandle, AdditionalColumns))
						{
							Storage->RemoveColumns(UiRowHandle, AdditionalColumns);
						}
					}
				}
			}
		}
		
		ChildSlot
		[
			InDecoratedWidget
		];
	}

	RowHandle STedsWidget::GetRowHandle() const
	{
		return UiRowHandle;
	}

	TSharedRef<SWidget> STedsWidget::AsWidget()
	{
		return SharedThis(this);
	}

	ICoreProvider* STedsWidget::GetStorageIfAvailable()
	{
		using namespace UE::Editor::DataStorage;
		return GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	}

	IUiProvider* STedsWidget::GetStorageUiIfAvailable()
	{
		using namespace UE::Editor::DataStorage;
		return GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
	}
}