// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Styling/CoreStyle.h"
#include "Framework/Commands/Commands.h"

class HIERARCHYEDITOR_API FHierarchyEditorCommands : public TCommands<FHierarchyEditorCommands>
{
public:
	
	FHierarchyEditorCommands()
		: TCommands<FHierarchyEditorCommands>( TEXT("HierarchyEditorCommands"), NSLOCTEXT("HierarchyEditorCommands", "Hierarchy Editor Commands", "Hierarchy Editor Commands"), NAME_None, "HierarchyEditorStyle" )
	{
	}

	virtual ~FHierarchyEditorCommands() override
	{
	}

	virtual void RegisterCommands() override;	

	TSharedPtr<FUICommandInfo> FindInHierarchy;
};
