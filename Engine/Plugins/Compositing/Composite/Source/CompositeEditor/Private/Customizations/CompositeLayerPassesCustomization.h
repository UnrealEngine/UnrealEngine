// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailCustomization.h"
#include "IDetailGroup.h"
#include "IPropertyUtilities.h"
#include "UI/CompositeLayerPassListOwner.h"
#include "UI/SCompositePassTreePanel.h"
#include "Widgets/Text/STextBlock.h"

/**
 * Generic detail customization for layer types that only have a LayerPasses array (no actor picker).
 * Covers UCompositeLayerMainRender and UCompositeLayerProcessing.
 */
template<typename LayerClass>
class TCompositeLayerPassesCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance()
	{
		return MakeShared<TCompositeLayerPassesCustomization<LayerClass>>();
	}

	virtual void CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder) override
	{
		CachedDetailBuilder = DetailBuilder;
		IDetailCustomization::CustomizeDetails(DetailBuilder);
	}

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override
	{
		DetailLayout.HideProperty(GET_MEMBER_NAME_CHECKED(LayerClass, LayerPasses));

		TArray<TWeakObjectPtr<LayerClass>> Objects = DetailLayout.GetObjectsOfTypeBeingCustomized<LayerClass>();

		IDetailCategoryBuilder& LayerCategory = DetailLayout.EditCategory("Composite", LayerClass::StaticClass()->GetDisplayNameText());

		TArray<TSharedRef<IPropertyHandle>> LayerProperties;
		LayerCategory.GetDefaultProperties(LayerProperties, true, false);
		for (const TSharedRef<IPropertyHandle>& Property : LayerProperties)
		{
			if (!Property->IsCustomized())
			{
				LayerCategory.AddProperty(Property);
			}
		}

		if (Objects.Num() == 1 && Objects[0].IsValid())
		{
			LayerClass* Layer = Cast<LayerClass>(Objects[0].Get());

			IDetailGroup& PassesGroup = LayerCategory.AddGroup("Passes", NSLOCTEXT("CompositeLayerPassesCustomization", "PassesGroupName", "Passes"), false, true);

			PassesGroup.AddWidgetRow()
			.WholeRowContent()
			[
				SAssignNew(PassPanel, SCompositePassTreePanel, MakeShared<TCompositeLayerPassListOwner<LayerClass>>(Layer))
				.OnLayoutSizeChanged(this, &TCompositeLayerPassesCustomization::OnLayoutSizeChanged)
			];
		}
		else
		{
			LayerCategory.AddCustomRow(NSLOCTEXT("CompositeLayerPassesCustomization", "PassesGroupName", "Passes"))
			.NameContent()
			[
				SNew(STextBlock)
				.Text(NSLOCTEXT("CompositeLayerPassesCustomization", "PassesGroupName", "Passes"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
			.ValueContent()
			[
				SNew(STextBlock)
				.Text(NSLOCTEXT("CompositeLayerPassesCustomization", "MultipleValues", "Multiple Values"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			];
		}
	}

	bool IsCustomizingObject(UObject* InObject) const
	{
		if (TSharedPtr<IDetailLayoutBuilder> Builder = CachedDetailBuilder.Pin())
		{
			TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
			Builder->GetObjectsBeingCustomized(ObjectsBeingCustomized);
			return ObjectsBeingCustomized.Contains(InObject);
		}
		return false;
	}

	TSharedPtr<SCompositePassTreePanel> GetPassPanelWidget() const { return PassPanel.Pin(); }

private:
	void OnLayoutSizeChanged()
	{
		if (TSharedPtr<IDetailLayoutBuilder> Builder = CachedDetailBuilder.Pin())
		{
			Builder->GetPropertyUtilities()->RequestRefresh();
		}
	}

	TWeakPtr<IDetailLayoutBuilder> CachedDetailBuilder;
	TWeakPtr<SCompositePassTreePanel> PassPanel;
};
