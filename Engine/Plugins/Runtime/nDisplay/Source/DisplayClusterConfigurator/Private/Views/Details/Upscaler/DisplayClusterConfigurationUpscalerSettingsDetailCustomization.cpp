// Copyright Epic Games, Inc. All Rights Reserved.

#include "Views/Details/Upscaler/DisplayClusterConfigurationUpscalerSettingsDetailCustomization.h"

#include "DisplayClusterConfigurationTypes.h"
#include "DisplayClusterConfigurationTypes_Enums.h"

#include "IUpscalerModularFeature.h"

#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"
#include "UObject/Object.h"

#include "Widgets/Input/SComboBox.h"

#include "DetailWidgetRow.h"

#include "Features/IModularFeatures.h"

#include "PropertyEditorModule.h"
#include "PropertyEditorDelegates.h"
#include "PropertyBagDetails.h"
#include "IDetailChildrenBuilder.h"

#include "IPropertyUtilities.h"
#include "PropertyHandle.h"

using namespace UE::VirtualProduction;

namespace UE::DisplayClusterConfigurator::UpscalerSettingsDetailCustomization
{
	/** Returns true if only the enabled upscaling methods can be seen by the user. */
	static bool ShouldShowOnlyEnabledUpscalingMethods()
	{
		static IConsoleVariable* const ICVar = IConsoleManager::Get().FindConsoleVariable(TEXT("nDisplay.render.upscaling.HideDisabledMethods"));
		if (ICVar && ICVar->GetInt() == 0)
		{
			return false;
		}

		return true;
	}

	/** Returns true if the method is enabled for the current project settings/hardware. */
	static bool IsUpscalingMethodEnabled(const EDisplayClusterConfigurationUpscalingMethod InMethod)
	{
		return true;
	}

	/** Iterate over all default upscaler methods. */
	static void ForeachDefaultUpscalerMethod(TFunction<void(const UEnum&, const int32, const EDisplayClusterConfigurationUpscalingMethod)> IteratorFunc)
	{
		// Collect embedded values from the EDisplayClusterConfigurationUpscalingMethod
		if (const UEnum* EnumSource = StaticEnum<EDisplayClusterConfigurationUpscalingMethod>())
		{
			for (int32 EnumIndex = 0; EnumIndex < EnumSource->NumEnums() - 1; ++EnumIndex)
			{
				const bool bIsHidden = EnumSource->HasMetaData(TEXT("Hidden"), EnumIndex);
				if (!bIsHidden)
				{
					const EDisplayClusterConfigurationUpscalingMethod UpscalingMethod = static_cast<EDisplayClusterConfigurationUpscalingMethod>(EnumIndex);
					if (!ShouldShowOnlyEnabledUpscalingMethods() || IsUpscalingMethodEnabled(UpscalingMethod))
					{
						IteratorFunc(*EnumSource, EnumIndex, UpscalingMethod);
					}
				}
			}
		}
	}

	/** Iterate over all upscaler interfaces. */
	static void ForeachUpscaler(TFunction<void(IUpscalerModularFeature&)> IteratorFunc)
	{
		static IModularFeatures& ModularFeatures = IModularFeatures::Get();

		ModularFeatures.LockModularFeatureList();
		ON_SCOPE_EXIT
		{
			ModularFeatures.UnlockModularFeatureList();
		};

		const TArray<IUpscalerModularFeature*> Extenders = ModularFeatures.GetModularFeatureImplementations<IUpscalerModularFeature>(IUpscalerModularFeature::ModularFeatureName);
		for (IUpscalerModularFeature* Extender : Extenders)
		{
			// Iterate over active upscalers
			if (Extender
				&& (!ShouldShowOnlyEnabledUpscalingMethods() || Extender->IsFeatureEnabled()))
			{
				IteratorFunc(*Extender);
			}
		}
	}

	/** Get upscaling settings for method name. */
	static void GetMethodSettings(const FName& InMethodName, FInstancedPropertyBag& InOutEditableData)
	{
		if (InMethodName.IsNone())
		{
			return;
		}

		// Get settings from the custom upscaler
		ForeachUpscaler([&](IUpscalerModularFeature& Upscaler)
			{
				if (Upscaler.GetName() == InMethodName)
				{
					Upscaler.GetSettings(InOutEditableData);
				}
			});
	}
};

FDisplayClusterConfigurationUpscalerSettingsDetailCustomization::FDisplayClusterConfigurationUpscalerSettingsDetailCustomization()
{ }

void FDisplayClusterConfigurationUpscalerSettingsDetailCustomization::CustomizeHeader(
	TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{ }

void FDisplayClusterConfigurationUpscalerSettingsDetailCustomization::CustomizeChildren(
	TSharedRef<IPropertyHandle> InPropertyHandle,
	IDetailChildrenBuilder& InChildBuilder,
	IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	using namespace UE::DisplayClusterConfigurator::UpscalerSettingsDetailCustomization;

	// CUSTOMIZE PROPERTY: UpscalingSettings (with UpscalingSettingsStorage)
	MethodNameHandle = InPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FDisplayClusterConfigurationUpscalerSettings, MethodName));
	EditingDataHandle = InPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FDisplayClusterConfigurationUpscalerSettings, EditingData));

	if (!MethodNameHandle.IsValid() || !EditingDataHandle.IsValid())
	{
		MethodNameHandle.Reset();
		EditingDataHandle.Reset();

		return;
	}

	/** Find upscaling method from string. */
	auto FindUpscalingMethod = [&](const FName& InMethodName)
		{
			for (const TSharedPtr<FUpscalerMethodEntry>& UpscalerMethod : UpscalerMethods)
			{
				if (UpscalerMethod.IsValid() && UpscalerMethod->Name == InMethodName)
				{
					return UpscalerMethod;
				}
			}

			// Method is not available.
			// When the DCRA configuration is from another project, but the current project/hardware does not have this method.
			
			// return first possible
			return !UpscalerMethods.IsEmpty() ? UpscalerMethods[0] : nullptr;
		};

	auto RebuildUpscalerMethods = [&]()
		{
			// Collect embedded values from the EDisplayClusterConfigurationUpscalingMethod
			ForeachDefaultUpscalerMethod([&](
				const UEnum& StaticEnum,
				const int32 ElementIndex,
				const EDisplayClusterConfigurationUpscalingMethod InUpscalingMethod)
				{
					TSharedPtr<FUpscalerMethodEntry> NewElement = MakeShared<FUpscalerMethodEntry>(
						FName(StaticEnum.GetNameStringByIndex(ElementIndex)),
						StaticEnum.GetDisplayNameTextByIndex(ElementIndex),
						StaticEnum.GetToolTipTextByIndex(ElementIndex));

					UpscalerMethods.Add(NewElement);
				});

			// Collect custom  upscalers
			ForeachUpscaler([&](IUpscalerModularFeature& Upscaler)
				{
					TSharedPtr<FUpscalerMethodEntry> NewElement = MakeShared<FUpscalerMethodEntry>(
						Upscaler.GetName(),
						Upscaler.GetDisplayName(),
						Upscaler.GetTooltipText());

					UpscalerMethods.Add(NewElement);
				});
		};

	FName CurrentMethodName;

	// CUSTOMIZE PROPERTY: UpscalingMethod
	{
		RebuildUpscalerMethods();

		// Update current value
		MethodNameHandle->GetValue(CurrentMethodName);
		CurrentUpscalerMethod = FindUpscalingMethod(CurrentMethodName);

		// Build dropdown list
		InChildBuilder.AddCustomRow(FText::FromString("Selected Option"))
			.NameContent()
			[
				MethodNameHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			[
				SNew(SComboBox<TSharedPtr<FUpscalerMethodEntry>>)
					.OptionsSource(&UpscalerMethods)
					.OnGenerateWidget_Lambda([](TSharedPtr<FUpscalerMethodEntry> InMethod)
						{							
							if (InMethod.IsValid())
							{
								return SNew(STextBlock)
									.Text(InMethod->DisplayName.IsEmpty()
										? FText::FromName(InMethod->Name)
										: InMethod->DisplayName)
									.ToolTipText(InMethod->Tooltip);
							}

							//@todo
							return SNew(STextBlock).Text(FText::GetEmpty());
						})
					.OnSelectionChanged_Lambda([&](TSharedPtr<FUpscalerMethodEntry> NewUpscalerMethod, ESelectInfo::Type)
						{
							CurrentUpscalerMethod = NewUpscalerMethod;
							FName MethodName = CurrentUpscalerMethod.IsValid() ? CurrentUpscalerMethod->Name : NAME_None;

							// When MethodName changes, copy from PerMethodData[MethodName] to EditingData
							const bool bResetEditingData = true;
							UpdateEditingData(bResetEditingData);

							MethodNameHandle->SetValue(MethodName);
						})
					[
						SNew(STextBlock)
							.Text_Lambda([&]() -> FText
								{
									return CurrentUpscalerMethod.IsValid() ? CurrentUpscalerMethod->DisplayName : FText::FromString(TEXT("Default"));
								})
							.ToolTipText_Lambda([&]() -> FText
								{
									return CurrentUpscalerMethod.IsValid() ? CurrentUpscalerMethod->Tooltip : FText::GetEmpty();
								})
					]
			];
	}

	const bool bResetEditingData = !CurrentUpscalerMethod.IsValid() || CurrentMethodName != CurrentUpscalerMethod->Name;

	// Initialize EditingData
	UpdateEditingData(bResetEditingData);

	// Update method name
	if (CurrentUpscalerMethod.IsValid() && CurrentMethodName != CurrentUpscalerMethod->Name)
	{
		MethodNameHandle->SetValue(CurrentUpscalerMethod->Name);
	}

	uint32 NumFields = 0;
	EditingDataHandle->GetNumChildren(NumFields);

	// Show customization if we have at least 1 property in the bag
	if (NumFields > 0)
	{
		TSharedRef<FPropertyBagInstanceDataDetails> EditingDataDetails =
			MakeShared<FPropertyBagInstanceDataDetails>(
				EditingDataHandle
				, InCustomizationUtils.GetPropertyUtilities()
				, /** bInFixedLayout */true);

		InChildBuilder
			.AddCustomBuilder(EditingDataDetails);
	}
}

bool FDisplayClusterConfigurationUpscalerSettingsDetailCustomization::UpdateEditingData(bool bResetEditingData)
{
	if (!EditingDataHandle.IsValid() || !CurrentUpscalerMethod.IsValid())
	{
		return false;
	}

	/** Update EditingData property. */
	using namespace UE::DisplayClusterConfigurator::UpscalerSettingsDetailCustomization;

	// NewSettingsBag->EditingData
	{
		void* StructPointer = nullptr;
		if (EditingDataHandle->GetValueData(StructPointer) == FPropertyAccess::Success && StructPointer)
		{
			FInstancedPropertyBag* EditingDataBag = static_cast<FInstancedPropertyBag*>(StructPointer);
			if (bResetEditingData)
			{
				EditingDataBag->Reset();
			}

			if(!EditingDataBag->IsValid() || EditingDataBag->GetNumPropertiesInBag()==0)
			{
				// Get new settings
				FInstancedPropertyBag NewSettingsBag;
				GetMethodSettings(CurrentUpscalerMethod->Name, NewSettingsBag);

				const bool bTheSame = NewSettingsBag.Identical(EditingDataBag, PPF_None);
				if (!bTheSame)
				{
					EditingDataBag->MigrateToNewBagInstance(NewSettingsBag);

					return true;
				}
			}
		}
	}

	return false;
}