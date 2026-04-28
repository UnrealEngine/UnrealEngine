// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeLayerSingleLightShadowCustomization.h"

#include "CompositeRenderTargetResolutionCustomization.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailGroup.h"
#include "IPropertyUtilities.h"
#include "Layers/CompositeLayerSingleLightShadow.h"
#include "UI/CompositeLayerPassListOwner.h"
#include "UI/SCompositeActorPickerTable.h"
#include "UI/SCompositePassTreePanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FCompositeLayerSingleLightShadowCustomization"

TSharedRef<IDetailCustomization> FCompositeLayerSingleLightShadowCustomization::MakeInstance()
{
	return MakeShared<FCompositeLayerSingleLightShadowCustomization>();
}

void FCompositeLayerSingleLightShadowCustomization::CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder)
{
	CachedDetailBuilder = DetailBuilder;
	IDetailCustomization::CustomizeDetails(DetailBuilder);
}

void FCompositeLayerSingleLightShadowCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	DetailLayout.RegisterInstancedCustomPropertyTypeLayout(NAME_IntPoint, FOnGetPropertyTypeCustomizationInstance::CreateLambda([]
		{
			return MakeShared<FResolutionTypeCustomization>();
		}),
		MakeShared<FResolutionPropertyIdentifier>());

	static TArray<FName> HiddenProperties =
	{
		GET_MEMBER_NAME_CHECKED(UCompositeLayerSingleLightShadow, ShadowCastingActors),
		GET_MEMBER_NAME_CHECKED(UCompositeLayerSingleLightShadow, LayerPasses)
	};

	for (const FName& PropertyName : HiddenProperties)
	{
		DetailLayout.HideProperty(PropertyName);
	}

	TArray<TWeakObjectPtr<UCompositeLayerSingleLightShadow>> Objects = DetailLayout.GetObjectsOfTypeBeingCustomized<UCompositeLayerSingleLightShadow>();

	IDetailCategoryBuilder& LayerCategory = DetailLayout.EditCategory("Composite", UCompositeLayerSingleLightShadow::StaticClass()->GetDisplayNameText());

	// Add all default simple properties ahead of the custom group
	TArray<TSharedRef<IPropertyHandle>> LayerProperties;
	LayerCategory.GetDefaultProperties(LayerProperties, /* bSimpleProperties */ true, /* bAdvancedProperties */ false);
	for (const TSharedRef<IPropertyHandle>& Property : LayerProperties)
	{
		if (!HiddenProperties.Contains(Property->GetProperty()->GetNameCPP()))
		{
			LayerCategory.AddProperty(Property);
		}
	}

	if (Objects.Num() == 1 && Objects[0].IsValid())
	{
		UCompositeLayerSingleLightShadow* SingleLightShadow = Cast<UCompositeLayerSingleLightShadow>(Objects[0].Get());

		IDetailGroup& ActorListGroup = LayerCategory.AddGroup("ActorContent", LOCTEXT("ActorListGroupName", "Shadow Casting Content"), false, true);
		FCompositeActorPickerListRef ActorListRef(SingleLightShadow, GET_MEMBER_NAME_CHECKED(UCompositeLayerSingleLightShadow, ShadowCastingActors), &SingleLightShadow->ShadowCastingActors);

		ActorListGroup.SetToolTip(ActorListRef.GetToolTipText());
		ActorListGroup.AddWidgetRow()
		.WholeRowContent()
		[
			SNew(SCompositeActorPickerTable, ActorListRef)
			.OnLayoutSizeChanged(this, &FCompositeLayerSingleLightShadowCustomization::OnLayoutSizeChanged)
		];

		IDetailGroup& PassesGroup = LayerCategory.AddGroup("Passes", LOCTEXT("PassesGroupName", "Passes"), false, true);

		PassesGroup.AddWidgetRow()
		.WholeRowContent()
		[
			SAssignNew(PassPanel, SCompositePassTreePanel, MakeShared<TCompositeLayerPassListOwner<UCompositeLayerSingleLightShadow>>(SingleLightShadow))
			.OnLayoutSizeChanged(this, &FCompositeLayerSingleLightShadowCustomization::OnLayoutSizeChanged)
		];
	}
	else
	{
		// Can't display actor list if multiple layers are selected, so simply put a "Multiple Values" entry in the property list
		LayerCategory.AddCustomRow(LOCTEXT("ActorListGroupName", "Shadow Casting Content"))
		.NameContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ActorListGroupName", "Shadow Casting Content"))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		]
		.ValueContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("MultipleValues", "Multiple Values"))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		];

		// Can't display pass panel if multiple layers are selected, so simply put a "Multiple Values" entry in the property list
		LayerCategory.AddCustomRow(LOCTEXT("PassesGroupName", "Passes"))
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

bool FCompositeLayerSingleLightShadowCustomization::IsCustomizingObject(UObject* InObject) const
{
	if (TSharedPtr<IDetailLayoutBuilder> Builder = CachedDetailBuilder.Pin())
	{
		TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
		Builder->GetObjectsBeingCustomized(ObjectsBeingCustomized);

		return ObjectsBeingCustomized.Contains(InObject);
	}

	return false;
}

TSharedPtr<SCompositePassTreePanel> FCompositeLayerSingleLightShadowCustomization::GetPassPanelWidget() const
{
	return PassPanel.Pin();
}

void FCompositeLayerSingleLightShadowCustomization::OnLayoutSizeChanged()
{
	TSharedPtr<IDetailLayoutBuilder> PinnedDetailBuilder = CachedDetailBuilder.Pin();
	if (PinnedDetailBuilder.IsValid())
	{
		PinnedDetailBuilder->GetPropertyUtilities()->RequestRefresh();
	}
}

#undef LOCTEXT_NAMESPACE
