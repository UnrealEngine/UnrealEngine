// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeLayerSceneCaptureCustomization.h"

#include "Components/CompositeSceneCapture2DComponent.h"
#include "CompositeRenderTargetResolutionCustomization.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Engine/World.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "Layers/CompositeLayerSceneCapture.h"
#include "PropertyHandle.h"
#include "UI/SCompositeActorPickerTable.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FCompositeLayerSceneCaptureCustomization"

TSharedRef<IDetailCustomization> FCompositeLayerSceneCaptureCustomization::MakeInstance()
{
	return MakeShared<FCompositeLayerSceneCaptureCustomization>();
}

void FCompositeLayerSceneCaptureCustomization::CustomizeLayerDetails(IDetailLayoutBuilder& InDetailLayout)
{
	InDetailLayout.RegisterInstancedCustomPropertyTypeLayout(NAME_IntPoint, FOnGetPropertyTypeCustomizationInstance::CreateLambda([]
		{
			return MakeShared<FResolutionTypeCustomization>();
		}),
		MakeShared<FResolutionPropertyIdentifier>());

	static const FName HiddenProperties[] =
	{
		GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, Actors)
	};

	for (const FName& PropertyName : HiddenProperties)
	{
		InDetailLayout.HideProperty(PropertyName);
	}

	TArray<TWeakObjectPtr<UCompositeLayerSceneCapture>> Objects = InDetailLayout.GetObjectsOfTypeBeingCustomized<UCompositeLayerSceneCapture>();

	IDetailCategoryBuilder& LayerCategory = InDetailLayout.EditCategory("Composite", UCompositeLayerSceneCapture::StaticClass()->GetDisplayNameText());

	AddDefaultLayerProperties(LayerCategory, HiddenProperties,
		[this](const TSharedRef<IPropertyHandle>& InProperty, IDetailPropertyRow& /*InRow*/)
		{
			const FProperty* RawProperty = InProperty->GetProperty();
			if (RawProperty != nullptr && RawProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, Preset))
			{
				InProperty->SetOnPropertyValueChanged(FSimpleDelegate::CreateSP(this, &FCompositeLayerSceneCaptureCustomization::OnPresetChanged));
			}
		});

	// Layer passes are managed by the main panel layer tree
	HideLayerPasses(InDetailLayout);

	if (Objects.Num() == 1 && Objects[0].IsValid())
	{
		UCompositeLayerSceneCapture* SceneCapture = Cast<UCompositeLayerSceneCapture>(Objects[0].Get());

		IDetailGroup& ActorListGroup = LayerCategory.AddGroup("ActorContent", LOCTEXT("ActorListGroupName", "Scene Capture Content"), false, true);
		FCompositeActorPickerListRef ActorListRef(SceneCapture, GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, Actors), &SceneCapture->Actors, &SceneCapture->SpawnableBindings);

		ActorListGroup.AddWidgetRow()
		.WholeRowContent()
		[
			SNew(SCompositeActorPickerTable, ActorListRef)
			.SceneOutlinerFilters_Lambda([]()
			{
				constexpr bool bExcludeCompositeMeshActors = false;
				return SCompositeActorPickerTable::MakeDefaultSceneOutlinerFilters(bExcludeCompositeMeshActors);
			})
			.OnLayoutSizeChanged(FSimpleDelegate::CreateSP(this, &FCompositeLayerCustomization::RequestLayoutRefresh))
		];
	}
	else
	{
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

	// Surface curated rendering settings directly from the managed scene capture component(s) only when using the Custom preset.
	bool bAnyCustomPreset = false;
	for (const TWeakObjectPtr<UCompositeLayerSceneCapture>& WeakLayer : Objects)
	{
		if (const UCompositeLayerSceneCapture* Layer = WeakLayer.Get())
		{
			if (!Layer->HasAnyFlags(RF_ClassDefaultObject) && IsValid(Layer->GetWorld()) && Layer->GetPreset() == ECompositeSceneCapturePreset::Custom)
			{
				bAnyCustomPreset = true;
				break;
			}
		}
	}

	if (!bAnyCustomPreset)
	{
		return;
	}

	TArray<UObject*> CaptureComponents;
	CaptureComponents.Reserve(Objects.Num());

	for (const TWeakObjectPtr<UCompositeLayerSceneCapture>& WeakLayer : Objects)
	{
		if (UCompositeLayerSceneCapture* Layer = WeakLayer.Get())
		{
			if (Layer->HasAnyFlags(RF_ClassDefaultObject) || !IsValid(Layer->GetWorld()))
			{
				continue;
			}

			if (UCompositeSceneCapture2DComponent* CaptureComponent = Layer->GetSceneCaptureComponent())
			{
				CaptureComponents.Add(CaptureComponent);
			}
		}
	}

	if (!CaptureComponents.IsEmpty())
	{
		IDetailGroup& CaptureSettingsGroup = LayerCategory.AddGroup(
			"SceneCaptureSettings",
			LOCTEXT("SceneCaptureSettingsGroupName", "Scene Capture Settings"),
			/*bForAdvanced*/ false,
			/*bStartExpanded*/ true);

		const FSimpleDelegate OnCaptureSettingChanged = FSimpleDelegate::CreateLambda([Objects]()
		{
			for (const TWeakObjectPtr<UCompositeLayerSceneCapture>& WeakLayer : Objects)
			{
				if (UCompositeLayerSceneCapture* Layer = WeakLayer.Get())
				{
					if (Layer->GetPreset() != ECompositeSceneCapturePreset::Custom)
					{
						Layer->Modify();
						Layer->SetPreset(ECompositeSceneCapturePreset::Custom);
					}
				}
			}
		});

		auto AddCaptureSettingProperty = [&CaptureSettingsGroup, &CaptureComponents, &OnCaptureSettingChanged](FName PropertyName) -> IDetailPropertyRow&
		{
			IDetailPropertyRow& Row = CaptureSettingsGroup.AddExternalObjectProperty(
				CaptureComponents,
				PropertyName,
				EPropertyLocation::Default,
				FAddPropertyParams());

			if (TSharedPtr<IPropertyHandle> Handle = Row.GetPropertyHandle())
			{
				Handle->SetOnPropertyValueChanged(OnCaptureSettingChanged);
				Handle->SetOnChildPropertyValueChanged(OnCaptureSettingChanged);
			}

			return Row;
		};

		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent, CaptureSource));
		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent2D, bRenderInMainRenderer));
		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent, bUseRayTracingIfEnabled));
		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent2D, bInheritMainViewCameraPostProcessSettings));
		AddCaptureSettingProperty(FName(TEXT("ShowFlagSettings")));
		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent2D, PostProcessBlendWeight));
		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent2D, PostProcessSettings));
		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent, LODDistanceFactor));
		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent, MaxViewDistanceOverride));
	}
}

void FCompositeLayerSceneCaptureCustomization::OnPresetChanged()
{
	if (TSharedPtr<IDetailLayoutBuilder> Builder = CachedDetailBuilder.Pin())
	{
		Builder->ForceRefreshDetails();
	}
}

#undef LOCTEXT_NAMESPACE
