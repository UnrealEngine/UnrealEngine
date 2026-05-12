// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeLayerSimplePassesCustomization.h"

#include "CompositeLayerEditorUtils.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "IPropertyUtilities.h"
#include "Layers/CompositeLayerBase.h"
#include "UI/SCompositePassTreePanel.h"

TSharedRef<IDetailCustomization> FCompositeLayerSimplePassesCustomization::MakeInstance()
{
	return MakeShared<FCompositeLayerSimplePassesCustomization>();
}

void FCompositeLayerSimplePassesCustomization::CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder)
{
	CachedDetailBuilder = DetailBuilder;
	IDetailCustomization::CustomizeDetails(DetailBuilder);
}

void FCompositeLayerSimplePassesCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	TArray<TWeakObjectPtr<UCompositeLayerBase>> Objects = DetailLayout.GetObjectsOfTypeBeingCustomized<UCompositeLayerBase>();

	IDetailCategoryBuilder& LayerCategory = (Objects.Num() > 0 && Objects[0].IsValid())
		? DetailLayout.EditCategory("Composite", Objects[0]->GetClass()->GetDisplayNameText())
		: DetailLayout.EditCategory("Composite");

	TArray<TSharedRef<IPropertyHandle>> LayerProperties;
	LayerCategory.GetDefaultProperties(LayerProperties, /* bSimpleProperties */ true, /* bAdvancedProperties */ false);
	for (const TSharedRef<IPropertyHandle>& Property : LayerProperties)
	{
		if (!Property->IsCustomized())
		{
			LayerCategory.AddProperty(Property);
		}
	}

	UCompositeLayerBase* Layer = (Objects.Num() == 1 && Objects[0].IsValid()) ? Objects[0].Get() : nullptr;

	UE::Composite::Editor::AddPassesGroup(
		DetailLayout,
		LayerCategory,
		Layer,
		PassPanel,
		FSimpleDelegate::CreateSP(this, &FCompositeLayerSimplePassesCustomization::OnLayoutSizeChanged));
}

TSharedPtr<SCompositePassTreePanel> FCompositeLayerSimplePassesCustomization::GetPassPanelWidget() const
{
	return PassPanel.Pin();
}

bool FCompositeLayerSimplePassesCustomization::IsCustomizingObject(UObject* InObject) const
{
	if (TSharedPtr<IDetailLayoutBuilder> Builder = CachedDetailBuilder.Pin())
	{
		TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
		Builder->GetObjectsBeingCustomized(ObjectsBeingCustomized);
		return ObjectsBeingCustomized.Contains(InObject);
	}
	return false;
}

void FCompositeLayerSimplePassesCustomization::OnLayoutSizeChanged()
{
	if (TSharedPtr<IDetailLayoutBuilder> Builder = CachedDetailBuilder.Pin())
	{
		Builder->GetPropertyUtilities()->RequestRefresh();
	}
}
