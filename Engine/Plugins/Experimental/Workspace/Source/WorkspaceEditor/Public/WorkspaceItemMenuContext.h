// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WorkspaceAssetRegistryInfo.h"
#include "WorkspaceItemMenuContext.generated.h"

class FUICommandList;

UCLASS(MinimalAPI)
class UWorkspaceItemMenuContext : public UObject
{
	GENERATED_BODY()
public:
	TArray<FWorkspaceOutlinerItemExport> SelectedExports;
	TWeakPtr<FUICommandList> WeakCommandList;
};
