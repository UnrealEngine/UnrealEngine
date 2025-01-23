// Copyright Epic Games, Inc. All Rights Reserved.

#include "UIComponentCustomizationExtender.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "Extensions/UIComponent.h"
#include "Extensions/UIComponentUserWidgetExtension.h"
#include "PropertyHandle.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintEditor.h"

#define LOCTEXT_NAMESPACE "UIComponentCustomizationExtender"


TSharedPtr<FUIComponentCustomizationExtender> FUIComponentCustomizationExtender::MakeInstance()
{
	return MakeShared<FUIComponentCustomizationExtender>();
}

void FUIComponentCustomizationExtender::CustomizeDetails(IDetailLayoutBuilder& InDetailLayout, const TArrayView<UWidget*> InWidgets, const TSharedRef<FWidgetBlueprintEditor>& InWidgetBlueprintEditor)
{
	const UUserWidget* PreviewUserWidget = InWidgetBlueprintEditor->GetPreview();
	if (InWidgets.Num() != 1 || !PreviewUserWidget)
	{
		return;
	}

	Widget = InWidgets[0];
	WidgetBlueprintEditor = InWidgetBlueprintEditor;

	UWidgetBlueprint* WidgetBlueprint = InWidgetBlueprintEditor->GetWidgetBlueprintObj();
	
	// We use the UserWidgetExtension on the preview and it will be migrated to the WBP extension in MigrateFromChain
	if (const UUIComponentUserWidgetExtension* Extension = PreviewUserWidget->GetExtension<UUIComponentUserWidgetExtension>())
	{
		TArray<UUIComponent*> ComponentsOnWidget = Extension->GetComponentsFor(Widget.Get());
		for (int32 Index = ComponentsOnWidget.Num() - 1; Index >= 0; Index--)
		{
			if (UUIComponent* Component = ComponentsOnWidget[Index])
			{
				IDetailCategoryBuilder& ComponentCategory = InDetailLayout.EditCategory(Component->GetFName(), FText::GetEmpty(), ECategoryPriority::Important);

				IDetailPropertyRow* PropertyRow = ComponentCategory.AddExternalObjects({ Component }, EPropertyLocation::Default,
					FAddPropertyParams()
					.CreateCategoryNodes(false)
					.AllowChildren(true)
					.HideRootObjectNode(true));
			}
		}
	}
}
#undef LOCTEXT_NAMESPACE