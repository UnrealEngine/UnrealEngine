// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/Commands.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "OutlinerCommands"

namespace UE::UAF::Editor
{
class FOutlinerCommands : public TCommands<FOutlinerCommands>
{
public:

	FOutlinerCommands() : TCommands<FOutlinerCommands>( TEXT("Outliner"), LOCTEXT("OutlinerCommandsLabel", "Outliner Commands"), NAME_None, FAppStyle::GetAppStyleSetName() )
	{
	}

	virtual void RegisterCommands() override;

	TSharedPtr<FUICommandInfo> SaveAsset;
	TSharedPtr<FUICommandInfo> FindReferences;
	TSharedPtr<FUICommandInfo> ReplaceReferencesInProject;
	TSharedPtr<FUICommandInfo> ReplaceReferencesInWorkspace;
	TSharedPtr<FUICommandInfo> ReplaceReferencesInAsset;
	TSharedPtr<FUICommandInfo> MakeEntryPublic;
	TSharedPtr<FUICommandInfo> MakeEntryPrivate;
	TSharedPtr<FUICommandInfo> OpenInNewTab;
	TSharedPtr<FUICommandInfo> ExpandEntries;
	TSharedPtr<FUICommandInfo> CollapseEntries;
	TSharedPtr<FUICommandInfo> ExpandAllEntries;
	TSharedPtr<FUICommandInfo> CollapseAllEntries;
	TSharedPtr<FUICommandInfo> CollapseEntriesExceptSelected;
};
}

#undef LOCTEXT_NAMESPACE
