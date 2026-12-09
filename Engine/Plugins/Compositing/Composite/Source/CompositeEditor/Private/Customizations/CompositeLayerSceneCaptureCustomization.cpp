// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CompositeLayerSceneCaptureCustomization.h"

#include "Components/CompositeSceneCapture2DComponent.h"
#include "Components/SceneComponent.h"
#include "CompositeCustomizationHelpers.h"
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
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FCompositeLayerSceneCaptureCustomization"

namespace UE::Composite::Editor::Private
{
	/**
	 * Standard SComboBox-backed enum picker that supports selectively disabling individual options
	 * with a custom tooltip, matching the visual styling and spacing of standard Details enum dropdowns.
	 */
	class SCompositeEnumComboBox : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SCompositeEnumComboBox) {}
			SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, PropertyHandle)
			SLATE_ARGUMENT(const UEnum*, Enum)
			SLATE_ARGUMENT(TFunction<bool(int64)>, IsValueEnabled)
			SLATE_ARGUMENT(TFunction<FText(int64)>, DisabledToolTip)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			PropertyHandle = InArgs._PropertyHandle;
			Enum = InArgs._Enum;
			IsValueEnabled = InArgs._IsValueEnabled;
			DisabledToolTip = InArgs._DisabledToolTip;

			check(PropertyHandle.IsValid() && Enum != nullptr);

			const int32 NumEnums = Enum->NumEnums() - 1; // Skip generated _MAX entry
			Options.Reserve(NumEnums);
			for (int32 Index = 0; Index < NumEnums; ++Index)
			{
				if (Enum->HasMetaData(TEXT("Hidden"), Index))
				{
					continue;
				}
				Options.Add(MakeShared<int64>(Enum->GetValueByIndex(Index)));
			}

			ChildSlot
			[
				SAssignNew(ComboBox, SComboBox<TSharedPtr<int64>>)
				.OptionsSource(&Options)
				.InitiallySelectedItem(FindCurrentOption())
				.OnComboBoxOpening(this, &SCompositeEnumComboBox::SyncSelectionFromProperty)
				.OnGenerateWidget(this, &SCompositeEnumComboBox::OnGenerateOptionWidget)
				.OnSelectionChanged(this, &SCompositeEnumComboBox::OnSelectionChanged)
				[
					SNew(STextBlock)
					.Text(this, &SCompositeEnumComboBox::GetCurrentDisplayText)
					.Font(IDetailLayoutBuilder::GetDetailFont())
				]
			];
		}

	private:
		TSharedPtr<int64> FindCurrentOption() const
		{
			uint8 CurrentValue = 0;
			if (PropertyHandle->GetValue(CurrentValue) == FPropertyAccess::Success)
			{
				const int64 TargetValue = static_cast<int64>(CurrentValue);
				for (const TSharedPtr<int64>& Option : Options)
				{
					if (Option.IsValid() && *Option == TargetValue)
					{
						return Option;
					}
				}
			}
			return nullptr;
		}

		void SyncSelectionFromProperty()
		{
			if (ComboBox.IsValid())
			{
				TGuardValue<bool> Guard(bSyncingSelection, true);
				ComboBox->SetSelectedItem(FindCurrentOption());
			}
		}

		TSharedRef<SWidget> OnGenerateOptionWidget(TSharedPtr<int64> InOption) const
		{
			const int64 EnumValue = InOption.IsValid() ? *InOption : 0;
			const int32 EnumIndex = Enum->GetIndexByValue(EnumValue);
			const FText DisplayName = Enum->GetDisplayNameTextByIndex(EnumIndex);
			const FText DefaultToolTip = Enum->GetToolTipTextByIndex(EnumIndex);
			const TWeakPtr<const SCompositeEnumComboBox> WeakSelf = SharedThis(this);

			return SNew(SBox)
				.ToolTipText_Lambda([WeakSelf, EnumValue, DefaultToolTip]() -> FText
				{
					if (TSharedPtr<const SCompositeEnumComboBox> Self = WeakSelf.Pin())
					{
						const bool bEnabled = !Self->IsValueEnabled || Self->IsValueEnabled(EnumValue);
						return (!bEnabled && Self->DisabledToolTip) ? Self->DisabledToolTip(EnumValue) : DefaultToolTip;
					}
					return DefaultToolTip;
				})
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(DisplayName)
					.IsEnabled_Lambda([WeakSelf, EnumValue]() -> bool
					{
						if (TSharedPtr<const SCompositeEnumComboBox> Self = WeakSelf.Pin())
						{
							return !Self->IsValueEnabled || Self->IsValueEnabled(EnumValue);
						}
						return true;
					})
				];
		}

		void OnSelectionChanged(TSharedPtr<int64> InSelectedOption, ESelectInfo::Type SelectInfo)
		{
			if (bSyncingSelection || SelectInfo == ESelectInfo::Direct || !InSelectedOption.IsValid())
			{
				return;
			}

			const int64 SelectedValue = *InSelectedOption;
			if (IsValueEnabled && !IsValueEnabled(SelectedValue))
			{
				SyncSelectionFromProperty();
				return;
			}

			PropertyHandle->SetValue(static_cast<uint8>(SelectedValue));
		}

		FText GetCurrentDisplayText() const
		{
			uint8 CurrentValue = 0;
			const FPropertyAccess::Result AccessResult = PropertyHandle->GetValue(CurrentValue);
			if (AccessResult == FPropertyAccess::MultipleValues)
			{
				return LOCTEXT("MultipleValues", "Multiple Values");
			}
			if (AccessResult == FPropertyAccess::Success)
			{
				return Enum->GetDisplayNameTextByValue(static_cast<int64>(CurrentValue));
			}
			return FText::GetEmpty();
		}

		TSharedPtr<IPropertyHandle> PropertyHandle;
		const UEnum* Enum = nullptr;
		TFunction<bool(int64)> IsValueEnabled;
		TFunction<FText(int64)> DisabledToolTip;
		TArray<TSharedPtr<int64>> Options;
		TSharedPtr<SComboBox<TSharedPtr<int64>>> ComboBox;
		bool bSyncingSelection = false;
	};

	/**
	 * Customize an enum property row as a standard combo box whose individual options can be selectively disabled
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
			[
				SNew(SCompositeEnumComboBox)
				.PropertyHandle(InPropertyHandle)
				.Enum(InEnum)
				.IsValueEnabled(MoveTemp(InIsValueEnabled))
				.DisabledToolTip(MoveTemp(InDisabledToolTip))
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

	// Skip Settings in the default loop so we can place it below Scene Capture Content, directly above Scene Capture Settings.
	static const FName DeferredDefaultProperties[] =
	{
		GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, Actors),
		GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, Settings),
	};

	AddDefaultLayerProperties(LayerCategory, DeferredDefaultProperties);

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

	TSharedRef<IPropertyHandle> SettingsHandle = InDetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, Settings));
	if (SettingsHandle->IsValidHandle())
	{
		IDetailPropertyRow& SettingsRow = LayerCategory.AddProperty(SettingsHandle);
		SettingsHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateSP(this, &FCompositeLayerSceneCaptureCustomization::OnLayoutPropertyChanged));

		UE::Composite::Editor::Private::CustomizeEnumRowWithDisabledEntries(
			SettingsRow,
			SettingsHandle,
			StaticEnum<ECompositeSceneCaptureSettings>(),
			[HasAnyNonMainViewCamera](int64 EnumValue) -> bool
			{
				return EnumValue != static_cast<int64>(ECompositeSceneCaptureSettings::CustomRenderPass) || !HasAnyNonMainViewCamera();
			},
			[](int64 /*EnumValue*/) -> FText
			{
				return LOCTEXT("CustomRenderPassDisabledToolTip", "Unlit (Custom Render Pass) requires Camera Mode to be set to Main View.");
			});
	}

	bool bAnyCustomSettings = false;
	bool bAnyManualCameraMode = false;
	for (const TWeakObjectPtr<UCompositeLayerSceneCapture>& WeakLayer : Objects)
	{
		if (const UCompositeLayerSceneCapture* Layer = WeakLayer.Get())
		{
			if (!Layer->HasAnyFlags(RF_ClassDefaultObject) && IsValid(Layer->GetWorld()))
			{
				bAnyCustomSettings |= (Layer->GetSettings() == ECompositeSceneCaptureSettings::Custom);
				bAnyManualCameraMode |= (Layer->GetCameraMode() == ECompositeSceneCaptureCameraMode::Manual);
			}
		}
	}

	TArray<UObject*> CustomSettingsCaptureComponents;
	TArray<UObject*> ManualCameraCaptureComponents;
	if (bAnyCustomSettings || bAnyManualCameraMode)
	{
		CustomSettingsCaptureComponents.Reserve(Objects.Num());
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
					if (bAnyCustomSettings)
					{
						CustomSettingsCaptureComponents.Add(CaptureComponent);
					}
					if (Layer->GetCameraMode() == ECompositeSceneCaptureCameraMode::Manual)
					{
						ManualCameraCaptureComponents.Add(CaptureComponent);
					}
				}
			}
		}
	}

	// Surface curated rendering settings directly from the managed scene capture component(s) when using Custom settings.
	if (bAnyCustomSettings && !CustomSettingsCaptureComponents.IsEmpty())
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
					if (Layer->GetSettings() != ECompositeSceneCaptureSettings::Custom)
					{
						Layer->Modify();
						Layer->SetSettings(ECompositeSceneCaptureSettings::Custom);
					}
				}
			}
		});

		auto AddCaptureSettingProperty = [&CaptureSettingsGroup, &CustomSettingsCaptureComponents, &OnCaptureSettingChanged](FName PropertyName) -> IDetailPropertyRow&
		{
			IDetailPropertyRow& Row = CaptureSettingsGroup.AddExternalObjectProperty(
				CustomSettingsCaptureComponents,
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
				return LOCTEXT("CameraModeDisabledToolTip", "Unavailable while using Custom Render Pass (Render in Main Renderer). Switch Settings or disable Render in Main Renderer first.");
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
