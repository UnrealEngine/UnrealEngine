// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SInterchangeImportDialogSectionBase.h"

struct FInterchangeConflictInfo;
class SVerticalBox;

namespace UE::Interchange::ImportDialog
{
	/** Lists the conflicts the pipelines found between translated data and the assets the import would update. */
	class SInterchangeImportDialogConflictSection : public SImportDialogSectionBase
	{
	public:
		SLATE_BEGIN_ARGS(SInterchangeImportDialogConflictSection){}
		SLATE_END_ARGS()

		virtual ~SInterchangeImportDialogConflictSection() override {}

		void Construct(const FArguments& InArgs, FImportDialogWithPresetWeak& InOwnerWidgetWeakPtr, UInterchangeImportPresetAsset* InPresetAsset);

		virtual const TCHAR* GetTitle() const override { return TEXT("Conflict Section"); }
		virtual bool IsSectionEmpty() const override;
		virtual void SetSearchText(const FText& InSearchText) override;
		virtual void OnConflictsChanged() override;

	private:
		TSharedRef<SWidget> MakeConflictRow(const FInterchangeConflictInfo& ConflictInfo) const;
		void RebuildConflictRows();
		EVisibility GetSectionVisibility() const;
		FText GetHeaderText() const;
		int32 GetConflictCount() const;

	private:
		TSharedPtr<SVerticalBox> ConflictRows;
		FText SearchText;
	};
}

