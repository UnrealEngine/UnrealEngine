// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabViewportLayout.h"

#include "EditorViewportTabContent.h"
#include "EntityPrefabViewportLayoutEntity.h"
#include "SAssetEditorViewport.h"
#include "SEntityPrefabViewport.h"

FEntityPrefabViewportLayout::FEntityPrefabViewportLayout()
	: FAssetEditorViewportLayout()
{}

TSharedRef<SWidget> FEntityPrefabViewportLayout::FactoryViewport(FName InTypeName, const FAssetEditorViewportConstructionArgs& ConstructionArgs)
{
	TSharedPtr<SAssetEditorViewport> EditorViewport;
	TSharedPtr<FEditorViewportTabContent> PinnedTabContent = ParentTabContent.Pin();
	if (PinnedTabContent.IsValid())
	{
		EditorViewport = PinnedTabContent->CreateSlateViewport(InTypeName, ConstructionArgs);
	}
	else
	{
		EditorViewport = SNew(SAssetEditorViewport, ConstructionArgs);
	}

	TSharedRef<IEditorViewportLayoutEntity> LayoutEntity = MakeShareable(new FEntityPrefabViewportLayoutEntity(EditorViewport));
	Viewports.Add(ConstructionArgs.ConfigKey, LayoutEntity);

	return LayoutEntity->AsWidget();
}

void FEntityPrefabViewportLayout::LoadConfig(const FString& LayoutString)
{
	FAssetEditorViewportLayout::LoadConfig(LayoutString);
	if (!LayoutConfiguration.IsValid())
	{
		return;
	}

	LayoutConfiguration->LoadConfig(LayoutString,
		[this](const FString& SpecificLayoutString, const FName PerspectiveViewportName)
		{
			InitCommonLayoutFromString(SpecificLayoutString, PerspectiveViewportName);
		});
}

void FEntityPrefabViewportLayout::SaveConfig(const FString& LayoutString) const
{
	FAssetEditorViewportLayout::SaveConfig(LayoutString);
	if (IsTransitioning() || !LayoutConfiguration.IsValid())
	{
		return;
	}

	LayoutConfiguration->SaveConfig(LayoutString,
		[this](const FString& SpecificLayoutString)
		{
			SaveCommonLayoutString(SpecificLayoutString);
		});
}

void FEntityPrefabViewportLayout::InvalidateViewports()
{
	const TMap<FName, TSharedPtr<IEditorViewportLayoutEntity>>& ViewportLayoutEntityMap = GetViewports();
	for (TPair<FName, TSharedPtr<IEditorViewportLayoutEntity>> ViewportPair : ViewportLayoutEntityMap)
	{
		TSharedPtr<IEditorViewportLayoutEntity> LayoutEntityInterface = ViewportPair.Value;
		if (LayoutEntityInterface.IsValid())
		{
			TSharedPtr<FEntityPrefabViewportLayoutEntity> EntityPrefabLayoutEntity = StaticCastSharedPtr<FEntityPrefabViewportLayoutEntity>(LayoutEntityInterface);
			if (EntityPrefabLayoutEntity.IsValid())
			{
				TSharedRef<SEntityPrefabViewport> EntityPrefabViewport = EntityPrefabLayoutEntity->AsEntityPrefabViewport();
				EntityPrefabViewport->Invalidate();
			}
		}
	}
}
