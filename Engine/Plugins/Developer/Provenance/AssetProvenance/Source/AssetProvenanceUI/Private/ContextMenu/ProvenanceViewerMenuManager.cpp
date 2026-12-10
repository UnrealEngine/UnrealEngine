// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ContextMenu/ProvenanceViewerMenuManager.h"

#include "AssetRegistry/AssetData.h"
#include "ContentBrowserMenuContexts.h"
#include "ContextMenu/ErrorTextUtils.h"
#include "Framework/Commands/UIAction.h"
#include "IAssetProvenanceModule.h"
#include "Internationalization/Internationalization.h"
#include "Misc/Attribute.h"
#include "Misc/MessageDialog.h"
#include "Provenance/Errors/FindProvenanceDataError.h"
#include "Provenance/Interface/Asset/IUnrealAssetProvenance.h"
#include "Provenance/Interface/Asset/IUnrealAssetProvenanceManager.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"
#include "Textures/SlateIcon.h"
#include "ToolMenu.h"
#include "ToolMenuOwner.h"
#include "ToolMenuSection.h"
#include "ToolMenus.h"
#include "UObject/Object.h"
#include "Utils/ProvenanceViewerWidgetUtils.h"

#define LOCTEXT_NAMESPACE "ProvenanceViewerMenu"

namespace UE::AssetProvenanceUI::ProvenanceViewerMenuDetail
{
/** Identifies everything this manager adds to UToolMenus, so it can all be removed in one call. */
constexpr const TCHAR* MenuOwnerName = TEXT("ProvenanceViewerMenu");

static void OpenProvenanceWindow(const FAssetData& InAsset)
{
	UObject* const Asset = InAsset.GetAsset();
	if (!Asset)
	{
		FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("Error.AssetLoadFailed", "'{0}' could not be loaded."), FText::FromName(InAsset.PackageName)));
		return;
	}

	TValueOrError<TSharedRef<AssetProvenance::IUnrealAssetProvenance>, AssetProvenance::FFindProvenanceError> Result =
		AssetProvenance::IAssetProvenanceModule::Get().GetProvenanceAccess().FindProvenance(*Asset);
	if (Result.HasError())
	{
		const AssetProvenance::EFindProvenanceErrorCode ErrorCode = Result.GetError().ErrorCode;
		if (ErrorCode == AssetProvenance::EFindProvenanceErrorCode::NoProvenance)
		{
			FMessageDialog::Open(EAppMsgType::Ok,
				FText::Format(LOCTEXT("NoProvenance", "'{0}' carries no provenance data."), FText::FromString(Asset->GetPathName())),
				LOCTEXT("NoProvenanceTitle", "No provenance data"));
			return;
		}

		FMessageDialog::Open(EAppMsgType::Ok, ErrorTextUtils::GetFindErrorText(ErrorCode, Asset->GetPathName()));
		return;
	}

	// The window reads through the attribute for as long as it is open, so the lambda keeps the provenance alive.
	const TSharedRef<const AssetProvenance::IUnrealAssetProvenance> Provenance = Result.StealValue();
	const FText Title = FText::Format(LOCTEXT("WindowTitle", "Provenance - {0}"), FText::FromString(Asset->GetName()));
	OpenProvenanceLineageWindow(MakeAttributeLambda([Provenance]() { return &Provenance->GetReader(); }), Title);
}

static void PopulateProvenanceSection(UToolMenu* InMenu)
{
	const UContentBrowserAssetContextMenuContext* const Context = InMenu->FindContext<UContentBrowserAssetContextMenuContext>();
	// The viewer shows one asset's history, so a multi-selection has nothing to open.
	// Read-only assets (cooked, outside the writable folders, or classes) do not offer it either.
	if (!Context || Context->SelectedAssets.Num() != 1 || !Context->bCanBeModified)
	{
		return;
	}

	FToolMenuSection& Section = InMenu->FindOrAddSection(TEXT("Provenance"), LOCTEXT("Provenance", "Provenance"));
	FToolMenuEntry& ViewEntry = Section.AddMenuEntry(
		TEXT("ViewProvenance"),
		LOCTEXT("ViewProvenance", "View Provenance..."),
		LOCTEXT("ViewProvenance.Tooltip", "Opens a read-only history of where this asset came from and how it was made: each recorded version, and whether its content was created or edited by a person or with generative AI tools. Assets without a recorded history show a message instead."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateLambda([Asset = Context->SelectedAssets[0]]()
		{
			OpenProvenanceWindow(Asset);
		})));
	// First rather than relative to the test submenu: each dynamic section is assembled on its own and merged in
	// registration order, so an "after" anchor would only resolve if this one happened to be merged first.
	ViewEntry.InsertPosition = FToolMenuInsert(NAME_None, EToolMenuInsertType::First);
}
}

namespace UE::AssetProvenanceUI
{
FProvenanceViewerMenuManager::FProvenanceViewerMenuManager()
{
	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FProvenanceViewerMenuManager::RegisterMenus));
}

FProvenanceViewerMenuManager::~FProvenanceViewerMenuManager()
{
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(ProvenanceViewerMenuDetail::MenuOwnerName);
}

void FProvenanceViewerMenuManager::RegisterMenus()
{
	UToolMenus* const ToolMenus = UToolMenus::Get();
	UToolMenu* const AssetContextMenu = ToolMenus ? ToolMenus->ExtendMenu(TEXT("ContentBrowser.AssetContextMenu")) : nullptr;
	if (!AssetContextMenu)
	{
		return;
	}

	const FToolMenuOwnerScoped OwnerScoped(ProvenanceViewerMenuDetail::MenuOwnerName);
	AssetContextMenu->AddDynamicSection(
		TEXT("ProvenanceViewer"),
		FNewToolMenuDelegate::CreateStatic(&ProvenanceViewerMenuDetail::PopulateProvenanceSection));
}
}

#undef LOCTEXT_NAMESPACE
