// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"

class AActor;
class USceneComponent;

namespace UE::Sequencer::NavigationTool
{

class INavigationToolItem;

using FNavigationToolItemRef = TSharedRef<INavigationToolItem>;
using FNavigationToolItemPtr = TSharedPtr<INavigationToolItem>;
using FNavigationToolItemWeakPtr = TWeakPtr<INavigationToolItem>;

SEQUENCER_API FName GetToolBarMenuName();
SEQUENCER_API FName GetItemContextMenuName();

}

/** Flags specifying how an Item should be Selected */
enum class ENavigationToolItemSelectionFlags : uint8
{
	None = 0,
	/** Append to the Current Selection*/
	AppendToCurrentSelection = 1 << 0,
	/** Signal Selection Change (e.g. to trigger on Selection Change Delegate) */
	SignalSelectionChange = 1 << 1,
	/** Auto-include the Items' Children in the Selection */
	IncludeChildren = 1 << 2,
	/** Whether to Scroll first Item into View */
	ScrollIntoView = 1 << 3,
};
ENUM_CLASS_FLAGS(ENavigationToolItemSelectionFlags);

enum class ENavigationToolIgnoreNotifyFlags : uint8
{
	None = 0,
	/** Ignores automatically handling actor spawns, usually so that it is manually handled */
	Spawn = 1 << 0,
	/** Ignores automatically handling actor duplications, usually so that it is manually handled */
	Duplication = 1 << 1,
	All = 0xFF,
};
ENUM_CLASS_FLAGS(ENavigationToolIgnoreNotifyFlags);

enum class ENavigationToolRenameAction : uint8
{
	None,
	Requested,
	Completed,
	Cancelled,
};

enum class ENavigationToolExtensionPosition
{
	Before,
	After,
};

enum class ENavigationToolDragDropActionType : uint8
{
	Move,
	Copy,
};
