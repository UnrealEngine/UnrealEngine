// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeLayerEditorUtils.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailGroup.h"
#include "Layers/CompositeLayerBase.h"
#include "UI/CompositeLayerPassListOwner.h"
#include "UI/SCompositePassTreePanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CompositeLayerEditorUtils"

namespace UE::Composite::Editor
{
	void HideLayerPassesProperty(IDetailLayoutBuilder& InDetailLayout)
	{
		// LayerPasses lives on UCompositeLayerBase, not on the customized derived class.
		// Pass the explicit class outer so HideProperty's lookup resolves correctly.
		InDetailLayout.HideProperty(
			GET_MEMBER_NAME_CHECKED(UCompositeLayerBase, LayerPasses),
			UCompositeLayerBase::StaticClass());
	}

	void AddPassesGroup(
		IDetailLayoutBuilder& InDetailLayout,
		IDetailCategoryBuilder& InCategory,
		UCompositeLayerBase* InLayer,
		TWeakPtr<SCompositePassTreePanel>& OutPassPanel,
		const FSimpleDelegate& InOnLayoutSizeChanged)
	{
		HideLayerPassesProperty(InDetailLayout);

		if (InLayer != nullptr)
		{
			IDetailGroup& PassesGroup = InCategory.AddGroup("Passes", LOCTEXT("PassesGroupName", "Passes"), false, true);

			TSharedRef<SCompositePassTreePanel> Panel =
				SNew(SCompositePassTreePanel, MakeShared<FCompositeLayerPassListOwner>(InLayer))
				.OnLayoutSizeChanged(InOnLayoutSizeChanged);

			OutPassPanel = Panel;

			PassesGroup.AddWidgetRow()
			.WholeRowContent()
			[
				Panel
			];
		}
		else
		{
			InCategory.AddCustomRow(LOCTEXT("PassesGroupName", "Passes"))
			.NameContent()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("PassesGroupName", "Passes"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
			.ValueContent()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("MultipleValues", "Multiple Values"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			];
		}
	}
}

#undef LOCTEXT_NAMESPACE
