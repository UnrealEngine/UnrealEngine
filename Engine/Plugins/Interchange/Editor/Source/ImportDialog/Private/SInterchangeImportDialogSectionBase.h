// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "InterchangeImportDialogUtils.h"
#include "InterchangeImportPresetAsset.h"
#include "Internationalization/Text.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Interchange::ImportDialog
{
	enum class EImportStatus : uint8
	{
		DialogOpen,
		RunningTest,
		ReadyToTranslate,
		Translating,
		ReadyToTransform,
		Transforming,
		ReadyToFinalize,
		ImportCanceled,
		ImportRequested,
	};

	class SImportDialogSectionBase : public SCompoundWidget
	{
	public:
		virtual ~SImportDialogSectionBase() = default;

		virtual void OnPresetAssetDirty() {};
		virtual const TCHAR* GetTitle() const = 0;
		virtual bool IsSectionEmpty() const;

		// Filters what the section displays.
		virtual void SetSearchText(const FText& InSearchText) {}
		virtual void SetPresetAsset(UInterchangeImportPresetAsset* NewPresetAsset);
		virtual void OnImportStatusChanged(EImportStatus NewImportStatus);
		virtual void OnConflictsChanged() {}

	protected:
		SLATE_BEGIN_ARGS(SImportDialogSectionBase) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, FImportDialogWithPresetWeak& InOwnerWidgetWeakPtr, UInterchangeImportPresetAsset* InPresetAsset);

	protected:
		FImportDialogWithPresetWeak OwnerWidgetWeakPtr;
		TWeakObjectPtr<UInterchangeImportPresetAsset> PresetAsset;
	};
}
