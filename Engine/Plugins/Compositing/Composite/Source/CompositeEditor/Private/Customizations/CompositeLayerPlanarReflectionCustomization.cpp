// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeLayerPlanarReflectionCustomization.h"

#include "CompositeRenderTargetResolutionCustomization.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailGroup.h"
#include "IPropertyUtilities.h"
#include "Layers/CompositeLayerPlanarReflection.h"
#include "UI/CompositeLayerPassListOwner.h"
#include "UI/SCompositeActorPickerTable.h"
#include "UI/SCompositePassTreePanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FCompositeLayerPlanarReflectionCustomization"

TSharedRef<IDetailCustomization> FCompositeLayerPlanarReflectionCustomization::MakeInstance()
{
	return MakeShared<FCompositeLayerPlanarReflectionCustomization>();
}

void FCompositeLayerPlanarReflectionCustomization::CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder)
{
	CachedDetailBuilder = DetailBuilder;
	IDetailCustomization::CustomizeDetails(DetailBuilder);
}

void FCompositeLayerPlanarReflectionCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	DetailLayout.RegisterInstancedCustomPropertyTypeLayout(NAME_IntPoint, FOnGetPropertyTypeCustomizationInstance::CreateLambda([]
		{
			return MakeShared<FResolutionTypeCustomization>();
		}),
		MakeShared<FResolutionPropertyIdentifier>());

	static TArray<FName> HiddenProperties =
	{
		GET_MEMBER_NAME_CHECKED(UCompositeLayerPlanarReflection, Actors),
		GET_MEMBER_NAME_CHECKED(UCompositeLayerPlanarReflection, LayerPasses)
	};

	for (const FName& PropertyName : HiddenProperties)
	{
		DetailLayout.HideProperty(PropertyName);
	}

	TArray<TWeakObjectPtr<UCompositeLayerPlanarReflection>> Objects = DetailLayout.GetObjectsOfTypeBeingCustomized<UCompositeLayerPlanarReflection>();

	IDetailCategoryBuilder& LayerCategory = DetailLayout.EditCategory("Composite", UCompositeLayerPlanarReflection::StaticClass()->GetDisplayNameText());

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
		UCompositeLayerPlanarReflection* PlanarReflection = Cast<UCompositeLayerPlanarReflection>(Objects[0].Get());

		IDetailGroup& PassesGroup = LayerCategory.AddGroup("Passes", LOCTEXT("PassesGroupName", "Passes"), false, true);

		PassesGroup.AddWidgetRow()
		.WholeRowContent()
		[
			SAssignNew(PassPanel, SCompositePassTreePanel, MakeShared<TCompositeLayerPassListOwner<UCompositeLayerPlanarReflection>>(PlanarReflection))
			.OnLayoutSizeChanged(this, &FCompositeLayerPlanarReflectionCustomization::OnLayoutSizeChanged)
		];

		IDetailGroup& ActorListGroup = LayerCategory.AddGroup("ActorContent", LOCTEXT("ActorListGroupName", "Planar Reflection Content"), false, true);
		FCompositeActorPickerListRef ActorListRef(PlanarReflection, GET_MEMBER_NAME_CHECKED(UCompositeLayerPlanarReflection, Actors), &PlanarReflection->Actors);

		ActorListGroup.AddWidgetRow()
		.WholeRowContent()
		[
			SNew(SCompositeActorPickerTable, ActorListRef)
			.OnLayoutSizeChanged(this, &FCompositeLayerPlanarReflectionCustomization::OnLayoutSizeChanged)
		];
	}
	else
	{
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

		// Can't display actor list if multiple layers are selected, so simply put a "Multiple Values" entry in the property list
		LayerCategory.AddCustomRow(LOCTEXT("ActorListGroupName", "Planar Reflection Content"))
		.NameContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ActorListGroupName", "Planar Reflection Content"))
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

bool FCompositeLayerPlanarReflectionCustomization::IsCustomizingObject(UObject* InObject) const
{
	if (TSharedPtr<IDetailLayoutBuilder> Builder = CachedDetailBuilder.Pin())
	{
		TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
		Builder->GetObjectsBeingCustomized(ObjectsBeingCustomized);

		return ObjectsBeingCustomized.Contains(InObject);
	}

	return false;
}

TSharedPtr<SCompositePassTreePanel> FCompositeLayerPlanarReflectionCustomization::GetPassPanelWidget() const
{
	return PassPanel.Pin();
}

void FCompositeLayerPlanarReflectionCustomization::OnLayoutSizeChanged()
{
	TSharedPtr<IDetailLayoutBuilder> PinnedDetailBuilder = CachedDetailBuilder.Pin();
	if (PinnedDetailBuilder.IsValid())
	{
		PinnedDetailBuilder->GetPropertyUtilities()->RequestRefresh();
	}
}

#undef LOCTEXT_NAMESPACE
