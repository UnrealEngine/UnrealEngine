// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGEditorTabFactories.h"

#include "PCGEditor.h"

#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "PCGGraphEditor"

FPCGGenericTabFactory::FPCGGenericTabFactory(const FPCGGenericTabFactoryParams& InParams)
	: FWorkflowTabFactory(InParams.Id, InParams.Editor)
{	
	EnableTabPadding();

	CreateTabBodyFunc = InParams.CreateTabBodyFunc;
	check(CreateTabBodyFunc.IsSet());

	OnTabClosedDelegate = InParams.OnTabClosed;

	bIsSingleton = InParams.bSingleton;

	if (InParams.Label.IsSet())
	{
		TabLabel = InParams.Label.GetValue();
	}

	if (InParams.Icon.IsSet())
	{
		TabIcon = InParams.Icon.GetValue();
	}

	if (InParams.Role.IsSet())
	{
		TabRole = InParams.Role.GetValue();
	}

	Group = InParams.Group;
}

TSharedRef<SDockTab> FPCGGenericTabFactory::SpawnTab(const FWorkflowTabSpawnInfo& Info) const
{
	TSharedRef<SDockTab> Tab = FWorkflowTabFactory::SpawnTab(Info);

	if (OnTabClosedDelegate.IsBound())
	{
		Tab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateSP(this, &FPCGGenericTabFactory::OnTabClosed));
	}

	return Tab;
}

TSharedRef<SWidget> FPCGGenericTabFactory::CreateTabBody(const FWorkflowTabSpawnInfo& Info) const
{
	return CreateTabBodyFunc();
}

void FPCGGenericTabFactory::OnTabClosed(TSharedRef<SDockTab> DockTab) const
{
	OnTabClosedDelegate.ExecuteIfBound(GetIdentifier());
}


#undef LOCTEXT_NAMESPACE