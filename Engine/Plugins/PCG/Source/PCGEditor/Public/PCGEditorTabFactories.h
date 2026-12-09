// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/DelegateCombinations.h"
#include "WorkflowOrientedApp/WorkflowTabFactory.h"

enum ETabRole : uint8;
enum class ETabReadOnlyBehavior : int32;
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

	/** How the tab behaves when the asset is opened read-only (View mode). Tabs opting into Custom stay interactive and must handle read-only themselves. */
	TOptional<ETabReadOnlyBehavior> ReadOnlyBehavior;

	TSharedPtr<FWorkspaceItem> Group;
};

struct FPCGGenericTabFactory : public FWorkflowTabFactory
{
public:
	PCGEDITOR_API FPCGGenericTabFactory(const FPCGGenericTabFactoryParams& InParams);

	PCGEDITOR_API virtual TSharedRef<SDockTab> SpawnTab(const FWorkflowTabSpawnInfo& Info) const override;
	PCGEDITOR_API virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override;
	PCGEDITOR_API virtual FTabSpawnerEntry& RegisterTabSpawner(TSharedRef<FTabManager> InTabManager, const FApplicationMode* CurrentApplicationMode) const override;

private:
	void OnTabClosed(TSharedRef<SDockTab> DockTab) const;

	TFunction<TSharedRef<SWidget>()> CreateTabBodyFunc;
	FPCGGenericTabClosed OnTabClosedDelegate;
	TOptional<ETabReadOnlyBehavior> ReadOnlyBehavior;
};
