// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "InterchangeManager.h"
#include "SInterchangeImportDialogSectionBase.h"
#include "Widgets/SCompoundWidget.h"

class FMenuBuilder;
class UInterchangeTranslatorBase;

namespace UE::Interchange::ImportDialog
{
	class SInterchangeImportDialogPresetSection : public SImportDialogSectionBase
	{
	public:
		SLATE_BEGIN_ARGS(SInterchangeImportDialogPresetSection)
			: _Translator(nullptr)
			, _ImportType(UE::Interchange::EImportType::ImportType_None)
			{
			}
			SLATE_ARGUMENT(UInterchangeTranslatorBase*, Translator)
			SLATE_ARGUMENT(UE::Interchange::EImportType, ImportType)
		SLATE_END_ARGS()

		SInterchangeImportDialogPresetSection() {}
		virtual ~SInterchangeImportDialogPresetSection() {}

		void Construct(const FArguments& InArgs, FImportDialogWithPresetWeak& InOwnerWidgetWeakPtr, UInterchangeImportPresetAsset* InPresetAsset);

		virtual void SetPresetAsset(UInterchangeImportPresetAsset* /*NewPresetAsset*/) override {}
		virtual void OnPresetAssetDirty() override { CurrentSelection.bIsDirty = true; }
		virtual const TCHAR* GetTitle() const override { return TEXT("Preset Section"); }

	private:
		bool InitializeFromTranslator(UInterchangeTranslatorBase* Translator, bool bIsSceneImport);
		bool InitializeForReimport(const UE::Interchange::FImportAsyncHelper& AsyncHelper, bool bIsSceneImport);
		bool InitializeForOverride(UE::Interchange::FImportAsyncHelper& AsyncHelper, bool bIsSceneImport);

		FReply OnSavePreset();
		FReply OnSavePresetAs();
		FReply OnResetPreset();

		struct FSelectionData
		{
			int32 Index = INDEX_NONE;
			bool bIsDefault = true;
			bool bIsDirty = false;
			/** The reimport or override preset is selected, see TransientPresetType. */
			bool bIsTransient = false;
		};

		enum class ETransientPresetType : uint8
		{
			None,
			Reimport,
			Override
		};

		TSharedRef<SWidget> GetComboButtonWidget();
		TSharedRef<SWidget> GetSaveButtonWidget();
		TSharedRef<SWidget> GetSaveAsButtonWidget();
		TSharedRef<SWidget> GetResetButtonWidget();
		TSharedRef<SWidget> GetMenuContent();
		FText GetSelectedPresetDisplayLabelText() const;
		const FText& GetTransientPresetLabelText() const;
		void OnSelectedPresetChanged(int32 NewIndex, bool bIsDefault);
		void OnTransientPresetSelected();

		bool IsSelectionValid() const;

		const FAssetData* GetAssetDataFromSelection() const;

		const FAssetData* GetAssetDataFromIndex(int32 Index, bool bIsDefault) const
		{
			const TArray<FAssetData>& AssetDataArray = bIsDefault ? DefaultPresets : EditablePresets;
			return AssetDataArray.IsValidIndex(Index) ? &AssetDataArray[Index] : nullptr;
		}

	private:
		TArray<FAssetData> DefaultPresets;
		TArray<FAssetData> EditablePresets;
		/** Source of the Reimport or Override Preset.*/
		TStrongObjectPtr<UInterchangeImportPresetAsset> TransientPreset;
		FText TransientPresetLabelText;
		FSelectionData CurrentSelection;
		/** What TransientPreset was built from. Fixed once the section is constructed. */
		ETransientPresetType TransientPresetType = ETransientPresetType::None;
	};
}
