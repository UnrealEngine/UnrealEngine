// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SInterchangeImportDialogTranslatorSection.h"

#include "InterchangeImportDialogUtils.h"
#include "InterchangeImportDialogStyle.h"
#include "SInterchangeImportDialogWithPreset.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "IDetailCustomization.h"
#include "IDetailsView.h"
#include "PropertyHandle.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::Interchange::ImportDialog
{
	class FSettingsDetailsCustomization : public IDetailCustomization
	{
	public:
		/** Makes a new instance of this detail layout class for a specific detail view requesting it */
		static TSharedRef<IDetailCustomization> MakeInstance()
		{
			return MakeShared<FSettingsDetailsCustomization>();
		}

		/** IDetailCustomization interface */
		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
		{
			CustomLayout = FPipelineDetailsCustomizationExtension::ApplyCustomLayout(DetailBuilder);

			TArray<FName> CategoryNames;
			DetailBuilder.GetCategoryNames(CategoryNames);
			for (const FName& CategoryName : CategoryNames)
			{
				IDetailCategoryBuilder& SourceCategory = DetailBuilder.EditCategory(CategoryName);

				int32 Index = INDEX_NONE;
				if (!CategoryName.ToString().FindChar(TCHAR('|'), Index))
				{
					bool bHasVisibleProperties = false;
					TArray<TSharedRef<IPropertyHandle>> PropertyHandles;
					SourceCategory.GetDefaultProperties(PropertyHandles);
					for (TSharedRef<IPropertyHandle>& PropertyHandle : PropertyHandles)
					{
						if (PropertyHandle->IsValidHandle() && DetailBuilder.IsPropertyVisible(PropertyHandle))
						{
							bHasVisibleProperties = true;
							break;
						}
					}

					if (!bHasVisibleProperties)
					{
						continue;
					}

					SourceCategory
						.InitiallyCollapsed(true)
						.HeaderContent(
							SNew(STextBlock)
							.Text(FText::Format(NSLOCTEXT("TranslatorSection", "TranslatorSection_CategoryName", "{0} Settings"), SourceCategory.GetDisplayName()))
							.Font(FInterchangeImportDialogStyle::Get().GetFontStyle("FontStyle.NormalBoldFont")),
							/*bWholeRowContent*/ true);
				}
			}
		}
		/** End IDetailCustomization interface */

	private:
		/** Customization registered for the edited class, kept alive with this one. */
		TSharedPtr<IDetailCustomization> CustomLayout;
	};

	void SInterchangeImportDialogTranslatorSection::Construct(const FArguments& InArgs, FImportDialogWithPresetWeak& InOwnerWidgetWeakPtr, UInterchangeImportPresetAsset* InPresetAsset)
	{
		SImportDialogSectionBase::Construct(SImportDialogSectionBase::FArguments(), InOwnerWidgetWeakPtr, InPresetAsset);
		if (!OwnerWidgetWeakPtr.IsValid() || !ensure(PresetAsset.IsValid()))
		{
			return;
		}
		
		TranslatorSettingsDetailsView = FSectionHelper::CreateDetailView(/*bShowScrollBar = */false, TEXT("InterchangeImportDialog.TranslatorSection"));
		TranslatorSettingsDetailsView->SetVisibility(TAttribute<EVisibility>::CreateSP(this, &SInterchangeImportDialogTranslatorSection::GetDetailsViewVisibility));

		TranslatorSettingsDetailsView->OnFinishedChangingProperties().AddLambda([this](const FPropertyChangedEvent& PropertyChangedEvent)
			{
				if (FImportDialogWithPresetPtr OwnerWidget = this->OwnerWidgetWeakPtr.Pin())
				{
					OwnerWidget->OnTranslationSettingsChanged();
				}
			});

		Settings = PresetAsset->GetTranslatorSettings();
		if (Settings.IsValid())
		{
			TranslatorSettingsDetailsView->RegisterInstancedCustomPropertyLayout(Settings->GetClass(),
				FOnGetDetailCustomizationInstance::CreateStatic(&FSettingsDetailsCustomization::MakeInstance));

			TranslatorSettingsDetailsView->SetObject(Settings.Get(), /* bForceRefresh=*/true);
		}

		// Put the Translator and Common sections as a single list using one scroll bar
		ChildSlot
		[
			TranslatorSettingsDetailsView.ToSharedRef()
		];
	}

	EVisibility SInterchangeImportDialogTranslatorSection::GetDetailsViewVisibility() const
	{
		return Settings.IsValid() ? EVisibility::Visible : EVisibility::Collapsed;
	}

	void SInterchangeImportDialogTranslatorSection::SetSearchText(const FText& InSearchText)
	{
		SearchText = InSearchText;

		if (TranslatorSettingsDetailsView.IsValid())
		{
			TranslatorSettingsDetailsView->SetSearchText(SearchText);
		}
	}

	void SInterchangeImportDialogTranslatorSection::SetPresetAsset(UInterchangeImportPresetAsset* NewPresetAsset)
	{
		if (IsSectionEmpty())
		{
			return;
		}

		SImportDialogSectionBase::SetPresetAsset(NewPresetAsset);

		TranslatorSettingsDetailsView->SetObject(nullptr, /* bForceRefresh=*/true);

		if (ensure(PresetAsset.IsValid()))
		{
			Settings = PresetAsset->GetTranslatorSettings();
			if (Settings.IsValid())
			{
				TranslatorSettingsDetailsView->RegisterInstancedCustomPropertyLayout(Settings->GetClass(),
					FOnGetDetailCustomizationInstance::CreateStatic(&FSettingsDetailsCustomization::MakeInstance));

				TranslatorSettingsDetailsView->SetObject(Settings.Get(), /* bForceRefresh=*/true);

				if (!SearchText.IsEmpty())
				{
					TranslatorSettingsDetailsView->SetSearchText(SearchText);
				}
			}
		}
	}
}
