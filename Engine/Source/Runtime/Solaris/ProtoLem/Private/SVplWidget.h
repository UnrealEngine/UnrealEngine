// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <IVplWidget.h>

struct FVplHostInfo
{
	TWeakPtr<IVplHost> VplHost;
	TSharedPtr<SScrollBar> HostVerticalScrollBar;
	TSharedPtr<SScrollBar> HostHorizontalScrollBar;
};

DECLARE_DELEGATE_RetVal_TwoParams(FReply, FOnTilePicked, const TSharedPtr<Verse::FTile>&, const bool/*bIsInterline*/)

struct FVplWidgetSchemaConfig
{
	TOptional<TSharedPtr<IVplCursorControlPolicy>> CursorControlPolicy;
	FOnTilePicked TilePickedHandler;
	bool bEnableMutations = true;
	bool bIsTileMenu = false;
};

TSharedRef<IVplWidget> CreateNewVplWidget(TSharedRef<Verse::CVplModel> VplModel, const FVplHostInfo& HostInfo, const FVplWidgetSchemaConfig& SchemaConfig);
