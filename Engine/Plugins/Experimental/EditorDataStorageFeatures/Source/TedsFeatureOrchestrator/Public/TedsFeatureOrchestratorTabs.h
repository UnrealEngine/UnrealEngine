// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Textures/SlateIcon.h"
#include "UObject/NameTypes.h"

#define UE_API TEDSFEATUREORCHESTRATOR_API

class SWidget;

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

/** Anchors every orchestrator layout has, which tabs can be placed within before any other tab exists. */
struct FTabRegions
{
	/** The main area, where the subject of the orchestrator is edited. */
	UE_API static const FName Center;
	UE_API static const FName Left;
	UE_API static const FName Right;
	/** Below the center area. */
	UE_API static const FName Bottom;
};

/** Where a tab goes in relation to the anchor it is placed against. */
enum class ETabPosition : uint8
{
	/** In the same stack as the anchor, ahead of it. */
	Before,
	/** In the same stack as the anchor, behind it. */
	After,
	/** In a new stack, split to the left of the anchor. */
	Left,
	/** In a new stack, split to the right of the anchor. */
	Right,
	/** In a new stack, split above the anchor. */
	Above,
	/** In a new stack, split below the anchor. */
	Below,
};

/** The location a tab gets the first time it is opened. After that, it is wherever the user left it. */
struct FTabPlacement
{
	/**
	 * A region from `FTabRegions`, or the ID of another registered tab.
	 * A tab placed against a tab that is never registered is placed in `FTabRegions::Center` instead.
	 */
	FName RelativeTo = FTabRegions::Center;

	ETabPosition Position = ETabPosition::After;
};

/** Describes a tab a feature contributes to the orchestrator's layout. */
struct FTabRegistration
{
	/** Unique within the orchestrator. Registering an ID again replaces the previous registration. */
	FName TabId;

	FText DisplayName;

	FText ToolTip;

	FSlateIcon Icon;

	FTabPlacement Placement;

	/**
	 * Creates the content of the tab when it is opened.
	 * The content is kept while the tab is open, including when the layout is rebuilt, and dropped when the tab is closed.
	 */
	TFunction<TSharedRef<SWidget>()> CreateContent;
};

}

#undef UE_API
