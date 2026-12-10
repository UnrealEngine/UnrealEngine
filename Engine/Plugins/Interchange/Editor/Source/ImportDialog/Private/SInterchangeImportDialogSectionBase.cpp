// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SInterchangeImportDialogSectionBase.h"

namespace UE::Interchange::ImportDialog
{
	void SImportDialogSectionBase::Construct(const FArguments& InArgs, FImportDialogWithPresetWeak& InOwnerWidgetWeakPtr, UInterchangeImportPresetAsset* InPresetAsset)
	{
		OwnerWidgetWeakPtr = InOwnerWidgetWeakPtr;
		PresetAsset = InPresetAsset;
	}

	bool SImportDialogSectionBase::IsSectionEmpty() const
	{
		return !PresetAsset.IsValid();
	}

	void SImportDialogSectionBase::SetPresetAsset(UInterchangeImportPresetAsset* NewPresetAsset)
	{
		PresetAsset = NewPresetAsset;
	}

	void SImportDialogSectionBase::OnImportStatusChanged(EImportStatus NewImportStatus)
	{
		switch (NewImportStatus)
		{
		case EImportStatus::Transforming:
		case EImportStatus::Translating:
		{
			SetEnabled(false);
			break;
		}

		default:
		{
			SetEnabled(true);
			break;
		}
		}
	}
}
