// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "NasSHKScanner.h"
#include "Widgets/ShaderAuditBuildBackend.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Views/SListView.h"

/**
 * Delegate fired after the panel loads sessions (per-row Load or Browse).
 * The caller should refresh its session UI (e.g. spawn new session tabs).
 */
DECLARE_DELEGATE(FOnSessionsLoaded);


/**
 * A row item in the browser list. Can be either a group header (CL level)
 * or a format entry (child of a group).
 */
struct FNasBrowserItem
{
	enum class EType : uint8 { GroupHeader, FormatEntry };

	EType Type = EType::GroupHeader;

	/** The build group data. */
	TSharedPtr<FNasBuildGroup> Group;

	/** For FormatEntry: the unique format identity (TargetType|FormatName). */
	FString FormatKey;

	/** Get the inventory for this format entry. Returns nullptr for headers or if not found. */
	const FSessionFileInventory* GetInventory() const
	{
		if (Type == EType::FormatEntry && Group.IsValid())
		{
			return Group->Formats.Find(FormatKey);
		}
		return nullptr;
	}

	/** Is this format cached (local paths)? Derived from format key suffix. */
	bool IsCached() const
	{
		return Type == EType::FormatEntry && FNasBuildGroup::IsFormatCached(FormatKey);
	}

	static TSharedPtr<FNasBrowserItem> MakeGroupHeader(TSharedPtr<FNasBuildGroup> InGroup)
	{
		TSharedPtr<FNasBrowserItem> Item = MakeShared<FNasBrowserItem>();
		Item->Type = EType::GroupHeader;
		Item->Group = InGroup;
		return Item;
	}

	static TSharedPtr<FNasBrowserItem> MakeFormatEntry(TSharedPtr<FNasBuildGroup> InGroup, const FString& InFormatKey)
	{
		TSharedPtr<FNasBrowserItem> Item = MakeShared<FNasBrowserItem>();
		Item->Type = EType::FormatEntry;
		Item->Group = InGroup;
		Item->FormatKey = InFormatKey;
		return Item;
	}
};

/**
 * Browser panel for SHK builds from one source at a time (NAS or Zen).
 * The panel owns only the active backend, created when the user selects a source, and shows the rows the backend reports.
 */
class SNasSHKBrowserPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNasSHKBrowserPanel) {}
		SLATE_EVENT(FOnSessionsLoaded, OnSessionsLoaded)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SNasSHKBrowserPanel() override;
	bool HasWorkInFlight() const
	{
		return ActiveBackend.IsValid() && ActiveBackend->HasWorkInFlight();
	}

private:
	/** True while a cache operation or progress window pumps Slate. Source switches and local loads wait for it. */
	bool IsModalOperationActive() const;
	void SetActiveSource(UE::ShaderAudit::EShaderAuditBuildSource Source);
	void QuerySourceAvailability();
	void RefreshActiveSource();
	/** Acting on NAS rows is an explicit choice; a late Zen availability result must not switch away mid-operation. */
	void KeepNasSelected();
	/** The active backend reported new rows or status. */
	void OnBackendChanged();
	void OnBackendSessionsLoaded();
	void RebuildFilteredItems();
	void UpdateBranchList();

	bool IsActiveSource(UE::ShaderAudit::EShaderAuditBuildSource Source) const
	{
		return ActiveBackend.IsValid() && ActiveBackend->GetSource() == Source;
	}

	// --- Expand/collapse ---
	void ToggleGroupExpanded(const FString& GroupKey);

	// --- UI callbacks ---
	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FNasBrowserItem> Item, const TSharedRef<STableViewBase>& OwnerTable);
	void OnBranchSelected(TSharedPtr<FString> Item, ESelectInfo::Type SelectInfo);
	void OnBrowseLocal();

	// --- Data ---
	FOnSessionsLoaded OnSessionsLoaded;

	TSharedPtr<UE::ShaderAudit::FShaderAuditBuildBackend> ActiveBackend;
	/** Sources other than NAS that passed their availability check. */
	TSet<UE::ShaderAudit::EShaderAuditBuildSource> AvailableSources;
	/** The user picked NAS, so a late availability result must not switch away from it. */
	bool bUserSelectedNas = false;
	bool bHasProject = false;

	/** Branch filter, or the branch the backend lists when it cannot show all branches. */
	TArray<TSharedPtr<FString>> BranchOptions;
	TSharedPtr<FString> SelectedBranch;
	bool bUpdatingBranchList = false;

	/** Expanded items for the list view. */
	TArray<TSharedPtr<FNasBrowserItem>> DisplayItems;

	// --- Widgets ---
	TSharedPtr<SListView<TSharedPtr<FNasBrowserItem>>> ListView;
	TSharedPtr<SComboBox<TSharedPtr<FString>>> BranchCombo;
	TSharedPtr<class SBox> SettingsBox;
};
