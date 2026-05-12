// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeLayerSceneCaptureCustomization.h"

#include "CompositeLayerEditorUtils.h"
#include "CompositeRenderTargetResolutionCustomization.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailGroup.h"
#include "IPropertyUtilities.h"
#include "Layers/CompositeLayerSceneCapture.h"
#include "UI/SCompositeActorPickerTable.h"
#include "UI/SCompositePassTreePanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FCompositeLayerSceneCaptureCustomization"

TSharedRef<IDetailCustomization> FCompositeLayerSceneCaptureCustomization::MakeInstance()
{
	return MakeShared<FCompositeLayerSceneCaptureCustomization>();
}

void FCompositeLayerSceneCaptureCustomization::CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder)
{
	CachedDetailBuilder = DetailBuilder;
	IDetailCustomization::CustomizeDetails(DetailBuilder);
}

void FCompositeLayerSceneCaptureCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	DetailLayout.RegisterInstancedCustomPropertyTypeLayout(NAME_IntPoint, FOnGetPropertyTypeCustomizationInstance::CreateLambda([]
		{
			return MakeShared<FResolutionTypeCustomization>();
		}),
		MakeShared<FResolutionPropertyIdentifier>());

	static TArray<FName> HiddenProperties =
	{
		GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, Actors)
	};

	for (const FName& PropertyName : HiddenProperties)
	{
		DetailLayout.HideProperty(PropertyName);
	}
	
	TArray<TWeakObjectPtr<UCompositeLayerSceneCapture>> Objects = DetailLayout.GetObjectsOfTypeBeingCustomized<UCompositeLayerSceneCapture>();

	IDetailCategoryBuilder& LayerCategory = DetailLayout.EditCategory("Composite", UCompositeLayerSceneCapture::StaticClass()->GetDisplayNameText());
	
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
		UCompositeLayerSceneCapture* SceneCapture = Cast<UCompositeLayerSceneCapture>(Objects[0].Get());
		
		UE::Composite::Editor::AddPassesGroup(
			DetailLayout,
			LayerCategory,
			SceneCapture,
			PassPanel,
			FSimpleDelegate::CreateSP(this, &FCompositeLayerSceneCaptureCustomization::OnLayoutSizeChanged));

		IDetailGroup& ActorListGroup = LayerCategory.AddGroup("ActorContent", LOCTEXT("ActorListGroupName", "Scene Capture Content"), false, true);
		FCompositeActorPickerListRef ActorListRef(SceneCapture, GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, Actors), &SceneCapture->Actors);
		
		ActorListGroup.AddWidgetRow()
		.WholeRowContent()
		[
			SNew(SCompositeActorPickerTable, ActorListRef)
			.SceneOutlinerFilters_Lambda([]()
			{
				constexpr bool bExcludeCompositeMeshActors = false;
				return SCompositeActorPickerTable::MakeDefaultSceneOutlinerFilters(bExcludeCompositeMeshActors);
			})
			.OnLayoutSizeChanged(this, &FCompositeLayerSceneCaptureCustomization::OnLayoutSizeChanged)
		];
	}
	else
	{
		UE::Composite::Editor::AddPassesGroup(DetailLayout, LayerCategory, /* InLayer */ nullptr, PassPanel, FSimpleDelegate());

		// Can't display actor list if multiple layers are selected, so simply put a "Multiple Values" entry in the property list
		LayerCategory.AddCustomRow(LOCTEXT("ActorListGroupName", "Scene Capture Content"))
		.NameContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ActorListGroupName", "Scene Capture Content"))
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

bool FCompositeLayerSceneCaptureCustomization::IsCustomizingObject(UObject* InObject) const
{
	if (TSharedPtr<IDetailLayoutBuilder> Builder = CachedDetailBuilder.Pin())
	{
		TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
		Builder->GetObjectsBeingCustomized(ObjectsBeingCustomized);

		return ObjectsBeingCustomized.Contains(InObject);
	}

	return false;
}

TSharedPtr<SCompositePassTreePanel> FCompositeLayerSceneCaptureCustomization::GetPassPanelWidget() const
{
	return PassPanel.Pin();
}

void FCompositeLayerSceneCaptureCustomization::OnLayoutSizeChanged()
{
	TSharedPtr<IDetailLayoutBuilder> PinnedDetailBuilder = CachedDetailBuilder.Pin();
	if (PinnedDetailBuilder.IsValid())
	{
		PinnedDetailBuilder->GetPropertyUtilities()->RequestRefresh();
	}
}

#undef LOCTEXT_NAMESPACE
