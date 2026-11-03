// Copyright Epic Games, Inc. All Rights Reserved.

#include "Share/DoodleEditorShareTarget.h"
#include "Framework/Commands/UICommandInfo.h"

namespace UE::Doodle
{

FShareTargetMetadata FShareTargetMetadata::Create(TSharedPtr<FUICommandInfo> InCommandInfo, EShareTargetCategory InCategory)
{
	FShareTargetMetadata Metadata;
	if (InCommandInfo)
	{
		Metadata.Name = InCommandInfo->GetCommandName();
		Metadata.DisplayName = InCommandInfo->GetLabel();
		Metadata.ToolTip = InCommandInfo->GetDescription();
		Metadata.Icon = InCommandInfo->GetIcon();
		Metadata.CommandInfo = InCommandInfo;
	}
	Metadata.Category = InCategory;
	return Metadata;
}

} // UE::Doodle
