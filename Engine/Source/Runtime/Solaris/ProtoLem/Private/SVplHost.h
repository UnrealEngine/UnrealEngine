// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "CoreMinimal.h"

// Forward declarations
namespace Verse // @TODO: start to purge the Verse namespace
{
	class CVplModel;
}
class IVplTileMenuPolicy;
class IVplHost;
class IVplWidget;
class SScrollBar;
class IVplIde;

struct FVplHostSchemaConfig
{
	TOptional<TSharedPtr<IVplTileMenuPolicy>> TileMenuPolicy;
};

TSharedRef<IVplHost> CreateNewVplHost(TSharedRef<Verse::CVplModel> VplModel, const TSharedRef<IVplIde>& DevEnvironment, const FVplHostSchemaConfig& SchemaConfig);

class SNewTileMenuEditableTextBox final : public SMultiLineEditableTextBox
{
	TArray<FText> Searches; 
	int32 SearchIdxFromLast = 0; 
	//@sree there are still some focus issues with this 
	virtual FNavigationReply OnNavigation(const FGeometry& MyGeometry, const FNavigationEvent& InNavigationEvent) override;
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

public:
	TSharedPtr<IVplWidget> InnerVplWidget;
};
