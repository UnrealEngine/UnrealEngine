// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SInterchangeImportDialogSectionBase.h"

class IDetailsView;
class UInterchangeTranslatorSettings;

namespace UE::Interchange::ImportDialog
{
	class SInterchangeImportDialogTranslatorSection : public SImportDialogSectionBase
	{
	public:
		SLATE_BEGIN_ARGS(SInterchangeImportDialogTranslatorSection)
			{}
		SLATE_END_ARGS()

		virtual ~SInterchangeImportDialogTranslatorSection() override {}

		void Construct(const FArguments& InArgs, FImportDialogWithPresetWeak& InOwnerWidgetWeakPtr, UInterchangeImportPresetAsset* InPresetAsset);

		virtual const TCHAR* GetTitle() const override { return TEXT("Translation Settings Section"); }
		virtual void SetPresetAsset(UInterchangeImportPresetAsset* NewPresetAsset) override;
		virtual bool IsSectionEmpty() const override { return !PresetAsset.IsValid() || !TranslatorSettingsDetailsView; }
		virtual void SetSearchText(const FText& InSearchText) override;

	private:
		/**
		 * The details view is collapsed while the current preset's translator has no settings. The section itself stays
		 * in the dialog's layout so that switching to a preset whose translator has settings can show them.
		 */
		EVisibility GetDetailsViewVisibility() const;

		TWeakObjectPtr<UInterchangeTranslatorSettings> Settings;
		TSharedPtr<IDetailsView> TranslatorSettingsDetailsView;

		/**
		 * The dialog's search text. Kept so that it can be put back on the details view, which loses it whenever
		 * a new preset rebuilds its categories from a different settings object.
		 */
		FText SearchText;
	};
}
