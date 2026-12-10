// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
