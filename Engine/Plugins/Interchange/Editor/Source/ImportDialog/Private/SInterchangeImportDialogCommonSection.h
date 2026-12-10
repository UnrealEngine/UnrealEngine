// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SInterchangeImportDialogSectionBase.h"

class IDetailCustomization;
class UInterchangeImportDialogPipelines;

namespace UE::Interchange::ImportDialog
{
	class SInterchangeImportDialogCommonSection : public SImportDialogSectionBase
	{
	public:
		SLATE_BEGIN_ARGS(SInterchangeImportDialogCommonSection)
			{}
		SLATE_END_ARGS()

		SInterchangeImportDialogCommonSection();
		virtual ~SInterchangeImportDialogCommonSection() override;

		void Construct(const FArguments& InArgs, FImportDialogWithPresetWeak& InOwnerWidgetWeakPtr, UInterchangeImportPresetAsset* InPresetAsset);

		virtual const TCHAR* GetTitle() const override { return TEXT("Common Section"); }
		virtual void SetPresetAsset(UInterchangeImportPresetAsset* NewPresetAsset) override;
		virtual bool IsSectionEmpty() const override;
		virtual void SetSearchText(const FText& InSearchText) override;

		TSharedRef<IDetailCustomization> MakeInstance();

	private:
		void UpdateDetailView();

		/** The dialog's pipeline container, or null when it has none or the dialog is gone. */
		UInterchangeImportDialogPipelines* GetPipelineContainer() const;

		TSharedPtr<IDetailsView> PipelineObjectsDetailsView;

		/**
		 * The dialog's search text. Kept so that it can be put back on the details view, which loses it whenever
		 * a new preset has it rebuild its categories.
		 */
		FText SearchText;
	};
}
