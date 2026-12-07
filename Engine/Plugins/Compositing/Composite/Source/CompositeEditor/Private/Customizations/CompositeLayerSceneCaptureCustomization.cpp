// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeLayerSceneCaptureCustomization.h"

#include "Components/CompositeSceneCapture2DComponent.h"
#include "Components/SceneComponent.h"
#include "CompositeCustomizationHelpers.h"
#include "CompositeRenderTargetResolutionCustomization.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Engine/World.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "Layers/CompositeLayerSceneCapture.h"
#include "PropertyHandle.h"
#include "UI/SCompositeActorPickerTable.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FCompositeLayerSceneCaptureCustomization"

namespace UE::Composite::Editor::Private
{
	/**
	 * Customize an enum property row as a combo button whose individual menu entries can be selectively disabled
	 * with a custom tooltip explaining why.
	 */
	void CustomizeEnumRowWithDisabledEntries(
		IDetailPropertyRow& InRow,
		const TSharedRef<IPropertyHandle>& InPropertyHandle,
		const UEnum* InEnum,
		TFunction<bool(int64)> InIsValueEnabled,
		TFunction<FText(int64)> InDisabledToolTip)
	{
		check(InEnum);

		InRow.CustomWidget()
			.NameContent()
			[
				InPropertyHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(160.0f)
			[
				SNew(SComboButton)
				.ContentPadding(FMargin(4.0f, 2.0f))
				.OnGetMenuContent_Lambda([InPropertyHandle, InEnum, IsValueEnabled = MoveTemp(InIsValueEnabled), DisabledToolTip = MoveTemp(InDisabledToolTip)]() -> TSharedRef<SWidget>
				{
					FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/ true, /*InCommandList=*/ nullptr);

					uint8 CurrentValue = 0;
					const bool bHasSingleValue = (InPropertyHandle->GetValue(CurrentValue) == FPropertyAccess::Success);

					const int32 NumEnums = InEnum->NumEnums() - 1; // Skip generated _MAX entry
					for (int32 Index = 0; Index < NumEnums; ++Index)
					{
						if (InEnum->HasMetaData(TEXT("Hidden"), Index))
						{
							continue;
						}

						const int64 EnumValue = InEnum->GetValueByIndex(Index);
						const bool bEnabled = !IsValueEnabled || IsValueEnabled(EnumValue);
						const FText DisplayName = InEnum->GetDisplayNameTextByIndex(Index);
						const FText ToolTip = (!bEnabled && DisabledToolTip)
							? DisabledToolTip(EnumValue)
							: InEnum->GetToolTipTextByIndex(Index);

						FUIAction Action(
							FExecuteAction::CreateLambda([InPropertyHandle, EnumValue]()
							{
								InPropertyHandle->SetValue(static_cast<uint8>(EnumValue));
							}),
							FCanExecuteAction::CreateLambda([bEnabled]()
							{
								return bEnabled;
							}),
							FIsActionChecked::CreateLambda([bHasSingleValue, CurrentValue, EnumValue]()
							{
								return bHasSingleValue && static_cast<int64>(CurrentValue) == EnumValue;
							}));

						MenuBuilder.AddMenuEntry(DisplayName, ToolTip, FSlateIcon(), Action, NAME_None, EUserInterfaceActionType::RadioButton);
					}

					return MenuBuilder.MakeWidget();
				})
				.ButtonContent()
				[
					SNew(STextBlock)
					.Text_Lambda([InPropertyHandle, InEnum]() -> FText
					{
						uint8 CurrentValue = 0;
						const FPropertyAccess::Result AccessResult = InPropertyHandle->GetValue(CurrentValue);
						if (AccessResult == FPropertyAccess::MultipleValues)
						{
							return LOCTEXT("MultipleValues", "Multiple Values");
						}
						if (AccessResult == FPropertyAccess::Success)
						{
							return InEnum->GetDisplayNameTextByValue(static_cast<int64>(CurrentValue));
						}
						return FText::GetEmpty();
					})
					.Font(IDetailLayoutBuilder::GetDetailFont())
				]
			];
	}
}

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

	auto HasAnyNonMainViewCamera = [Objects]() -> bool
	{
		for (const TWeakObjectPtr<UCompositeLayerSceneCapture>& WeakLayer : Objects)
		{
			if (const UCompositeLayerSceneCapture* Layer = WeakLayer.Get())
			{
				if (Layer->GetCameraMode() != ECompositeSceneCaptureCameraMode::MainView)
				{
					return true;
				}
			}
		}
		return false;
	};

	auto HasAnyCustomRenderPass = [Objects]() -> bool
	{
		for (const TWeakObjectPtr<UCompositeLayerSceneCapture>& WeakLayer : Objects)
		{
			if (const UCompositeLayerSceneCapture* Layer = WeakLayer.Get())
			{
				if (Layer->IsUsingCustomRenderPass())
				{
					return true;
				}
			}
		}
		return false;
	};

	AddDefaultLayerProperties(LayerCategory, HiddenProperties,
		[this, HasAnyNonMainViewCamera](const TSharedRef<IPropertyHandle>& InProperty, IDetailPropertyRow& InRow)
		{
			const FProperty* RawProperty = InProperty->GetProperty();
			if (RawProperty != nullptr && RawProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, Preset))
			{
				InProperty->SetOnPropertyValueChanged(FSimpleDelegate::CreateSP(this, &FCompositeLayerSceneCaptureCustomization::OnLayoutPropertyChanged));

				UE::Composite::Editor::Private::CustomizeEnumRowWithDisabledEntries(
					InRow,
					InProperty,
					StaticEnum<ECompositeSceneCapturePreset>(),
					[HasAnyNonMainViewCamera](int64 EnumValue) -> bool
					{
						return EnumValue != static_cast<int64>(ECompositeSceneCapturePreset::CustomRenderPass) || !HasAnyNonMainViewCamera();
					},
					[](int64 /*EnumValue*/) -> FText
					{
						return LOCTEXT("CustomRenderPassDisabledToolTip", "Custom Render Pass requires Camera Mode to be set to Main View.");
					});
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

	bool bAnyCustomPreset = false;
	bool bAnyManualCameraMode = false;
	for (const TWeakObjectPtr<UCompositeLayerSceneCapture>& WeakLayer : Objects)
	{
		if (const UCompositeLayerSceneCapture* Layer = WeakLayer.Get())
		{
			if (!Layer->HasAnyFlags(RF_ClassDefaultObject) && IsValid(Layer->GetWorld()))
			{
				bAnyCustomPreset |= (Layer->GetPreset() == ECompositeSceneCapturePreset::Custom);
				bAnyManualCameraMode |= (Layer->GetCameraMode() == ECompositeSceneCaptureCameraMode::Manual);
			}
		}
	}

	TArray<UObject*> CustomPresetCaptureComponents;
	TArray<UObject*> ManualCameraCaptureComponents;
	if (bAnyCustomPreset || bAnyManualCameraMode)
	{
		CustomPresetCaptureComponents.Reserve(Objects.Num());
		ManualCameraCaptureComponents.Reserve(Objects.Num());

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
					if (bAnyCustomPreset)
					{
						CustomPresetCaptureComponents.Add(CaptureComponent);
					}
					if (Layer->GetCameraMode() == ECompositeSceneCaptureCameraMode::Manual)
					{
						ManualCameraCaptureComponents.Add(CaptureComponent);
					}
				}
			}
		}
	}

	// Surface curated rendering settings directly from the managed scene capture component(s) when using the Custom preset.
	if (bAnyCustomPreset && !CustomPresetCaptureComponents.IsEmpty())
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

		auto AddCaptureSettingProperty = [&CaptureSettingsGroup, &CustomPresetCaptureComponents, &OnCaptureSettingChanged](FName PropertyName) -> IDetailPropertyRow&
		{
			IDetailPropertyRow& Row = CaptureSettingsGroup.AddExternalObjectProperty(
				CustomPresetCaptureComponents,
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

		IDetailPropertyRow& RenderInMainRendererRow = AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent2D, bRenderInMainRenderer));
		RenderInMainRendererRow.IsEnabled(TAttribute<bool>::CreateLambda([HasAnyNonMainViewCamera]()
		{
			return !HasAnyNonMainViewCamera();
		}));

		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent, bUseRayTracingIfEnabled));
		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent2D, bInheritMainViewCameraPostProcessSettings));
		AddCaptureSettingProperty(FName(TEXT("ShowFlagSettings")));
		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent2D, PostProcessBlendWeight));
		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent2D, PostProcessSettings));
		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent, LODDistanceFactor));
		AddCaptureSettingProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent, MaxViewDistanceOverride));
	}

	// Advanced camera controls: CameraMode, CameraActor picker, and (in Manual mode) the capture component's transform & projection.
	TSharedRef<IPropertyHandle> CameraModeHandle = InDetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, CameraMode));
	if (CameraModeHandle->IsValidHandle())
	{
		IDetailPropertyRow& CameraModeRow = LayerCategory.AddProperty(CameraModeHandle, EPropertyLocation::Advanced);
		CameraModeHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateSP(this, &FCompositeLayerSceneCaptureCustomization::OnLayoutPropertyChanged));

		UE::Composite::Editor::Private::CustomizeEnumRowWithDisabledEntries(
			CameraModeRow,
			CameraModeHandle,
			StaticEnum<ECompositeSceneCaptureCameraMode>(),
			[HasAnyCustomRenderPass](int64 EnumValue) -> bool
			{
				return EnumValue == static_cast<int64>(ECompositeSceneCaptureCameraMode::MainView) || !HasAnyCustomRenderPass();
			},
			[](int64 /*EnumValue*/) -> FText
			{
				return LOCTEXT("CameraModeDisabledToolTip", "Unavailable while using Custom Render Pass (Render in Main Renderer). Switch Preset or disable Render in Main Renderer first.");
			});
	}

	TSharedRef<IPropertyHandle> CameraActorHandle = InDetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, CameraActor));
	if (CameraActorHandle->IsValidHandle())
	{
		IDetailPropertyRow& CameraActorRow = LayerCategory.AddProperty(CameraActorHandle, EPropertyLocation::Advanced);

		CompositeCustomizationHelpers::FCameraActorSpawnableCallbacks LayerCameraCallbacks;
		LayerCameraCallbacks.HasSpawnableBinding = [](const UObject* Outer) -> bool
		{
			const UCompositeLayerSceneCapture* Layer = Cast<UCompositeLayerSceneCapture>(Outer);
			return Layer && Layer->HasCameraSpawnableBinding();
		};
		LayerCameraCallbacks.ClearSpawnableBinding = [](UObject* Outer)
		{
			if (UCompositeLayerSceneCapture* Layer = Cast<UCompositeLayerSceneCapture>(Outer))
			{
				Layer->DetectAndStoreCameraSpawnableBinding(nullptr);
			}
		};

		CompositeCustomizationHelpers::CustomizeCameraActorPropertyRow(CameraActorRow, CameraActorHandle, LayerCameraCallbacks);
	}

	if (!ManualCameraCaptureComponents.IsEmpty())
	{
		IDetailGroup& ManualCameraGroup = LayerCategory.AddGroup(
			"SceneCaptureCamera",
			LOCTEXT("SceneCaptureCameraGroupName", "Scene Capture Camera"),
			/*bForAdvanced*/ true,
			/*bStartExpanded*/ true);

		auto AddManualCameraProperty = [&ManualCameraGroup, &ManualCameraCaptureComponents](FName PropertyName)
		{
			ManualCameraGroup.AddExternalObjectProperty(
				ManualCameraCaptureComponents,
				PropertyName,
				EPropertyLocation::Default,
				FAddPropertyParams());
		};

		AddManualCameraProperty(USceneComponent::GetRelativeLocationPropertyName());
		AddManualCameraProperty(USceneComponent::GetRelativeRotationPropertyName());
		AddManualCameraProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent2D, ProjectionType));
		AddManualCameraProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent2D, FOVAngle));
		AddManualCameraProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent2D, OrthoWidth));
		AddManualCameraProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent2D, Overscan));
		AddManualCameraProperty(GET_MEMBER_NAME_CHECKED(USceneCaptureComponent2D, CustomNearClippingPlane));
	}
}

void FCompositeLayerSceneCaptureCustomization::OnLayoutPropertyChanged()
{
	if (TSharedPtr<IDetailLayoutBuilder> Builder = CachedDetailBuilder.Pin())
	{
		Builder->ForceRefreshDetails();
	}
}

#undef LOCTEXT_NAMESPACE
