// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/DelegateCombinations.h"
#include "WorkflowOrientedApp/WorkflowTabFactory.h"

enum ETabRole : uint8;
class FPCGEditor;
struct FSlateIcon;
class FText;
class FWorkspaceItem;
class SWidget;

DECLARE_DELEGATE_OneParam(FPCGGenericTabClosed, FName);

struct FPCGGenericTabFactoryParams
{
	FPCGGenericTabFactoryParams(FName InId, TSharedPtr<FPCGEditor> InEditor, TFunction<TSharedRef<SWidget>()> InCreateTabBodyFunc)
		: Id(InId)
		, Editor(InEditor)
		, CreateTabBodyFunc(InCreateTabBodyFunc)
	{ }

	FName Id;
	TSharedPtr<FPCGEditor> Editor;
	TFunction<TSharedRef<SWidget>()> CreateTabBodyFunc;
	FPCGGenericTabClosed OnTabClosed;
	
	bool bSingleton = true;

	TOptional<ETabRole> Role;
	TOptional<FSlateIcon> Icon;
	TOptional<FText> Label;

	TSharedPtr<FWorkspaceItem> Group;
};

struct FPCGGenericTabFactory : public FWorkflowTabFactory
{
public:
	PCGEDITOR_API FPCGGenericTabFactory(const FPCGGenericTabFactoryParams& InParams);

	PCGEDITOR_API virtual TSharedRef<SDockTab> SpawnTab(const FWorkflowTabSpawnInfo& Info) const;
	PCGEDITOR_API virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override;

private:
	void OnTabClosed(TSharedRef<SDockTab> DockTab) const;

	TFunction<TSharedRef<SWidget>()> CreateTabBodyFunc;
	FPCGGenericTabClosed OnTabClosedDelegate;
};
