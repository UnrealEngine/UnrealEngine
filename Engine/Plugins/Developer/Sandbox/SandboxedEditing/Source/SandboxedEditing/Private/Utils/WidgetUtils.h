// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/SlateDelegates.h"
#include "Templates/SharedPointerFwd.h"
#include "Layout/Visibility.h"

class FText;
class FUICommandInfo;
class FUICommandList;
class SWidget;
struct FSlateBrush;
template<typename ObjectType> class TAttribute;

namespace UE::SandboxedEditing
{
/** Makes an action button that only contains an icon. */
TSharedRef<SWidget> MakeIconButton(
	const TAttribute<const FSlateBrush*>& Icon,
	const TAttribute<FText>& Tooltip, 
	const TAttribute<bool>& EnabledAttribute, 
	const FOnClicked& OnClicked, 
	const TAttribute<EVisibility>& Visibility = EVisibility::Visible
	);
/** Overload that determines the IsEnabled and OnClicked parameters from the command list. */
TSharedRef<SWidget> MakeIconButtonByCommand(
	const TAttribute<const FSlateBrush*>& Icon,
	const TSharedPtr<FUICommandList>& InCommandList,
	const TSharedPtr<FUICommandInfo>& InCommand,
	const TAttribute<FText>& OverrideTooltip = {},
	const TAttribute<EVisibility>& Visibility = EVisibility::Visible
);

/** Makes a positive action button that only contains an icon */
TSharedRef<SWidget> MakePositiveActionButton(
	const TAttribute<const FSlateBrush*>& Icon, 
	const TAttribute<FText>& Tooltip, 
	const TAttribute<bool>& EnabledAttribute, 
	const FOnClicked& OnClicked, 
	const TAttribute<EVisibility>& Visibility = EVisibility::Visible
	);

/** Makes a negative action button that only contains an icon */
TSharedRef<SWidget> MakeNegativeActionButton(
	const TAttribute<const FSlateBrush*>& Icon, 
	const TAttribute<FText>& Tooltip, 
	const TAttribute<bool>& EnabledAttribute, 
	const FOnClicked& OnClicked, 
	const TAttribute<EVisibility>& Visibility = EVisibility::Visible
	);
}
