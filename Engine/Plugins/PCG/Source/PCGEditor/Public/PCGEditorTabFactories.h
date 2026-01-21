// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WorkflowOrientedApp/WorkflowTabFactory.h"

enum ETabRole : uint8;
class FPCGEditor;
struct FSlateIcon;
class FText;
class FWorkspaceItem;
class SWidget;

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

	PCGEDITOR_API virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override;

private:
	TFunction<TSharedRef<SWidget>()> CreateTabBodyFunc;
};