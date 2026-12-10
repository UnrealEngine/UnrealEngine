// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Templates/SharedPointerFwd.h"

class FMenuBuilder;
class FUICommandInfo;

/** The FGraphEditorCommands entries UEdGraphSchema_K2::GetContextMenuActions builds menus from. */
enum class EK2GraphContextCommand : uint8
{
	AddBreakpoint,
	AddExecutionPin,
	AddOptionPin,
	AddParentNode,
	AlignNodesBottom,
	AlignNodesCenter,
	AlignNodesLeft,
	AlignNodesMiddle,
	AlignNodesRight,
	AlignNodesTop,
	AssignReferencedActor,
	BreakNodeLinks,
	ChangePinType,
	CollapseNodes,
	CollapseSelectionToFunction,
	CollapseSelectionToMacro,
	ConvertEventToFunction,
	ConvertFunctionToEvent,
	CreateMatchingFunction,
	DisableBreakpoint,
	DisableNodes,
	DistributeNodesHorizontally,
	DistributeNodesVertically,
	EnableBreakpoint,
	EnableNodes,
	EnableNodes_Always,
	EnableNodes_DevelopmentOnly,
	ExpandNodes,
	FindReferences,
	GoToDefinition,
	GoToDocumentation,
	InsertExecutionPinAfter,
	InsertExecutionPinBefore,
	OpenInNewTab,
	PromoteSelectionToFunction,
	PromoteSelectionToMacro,
	PromoteToLocalVariable,
	PromoteToVariable,
	RecombineStructPin,
	ReconstructNodes,
	RemoveBreakpoint,
	RemoveExecutionPin,
	RemoveOptionPin,
	RemoveOtherStructVarPins,
	RemoveThisStructVarPin,
	ResetPinToDefaultValue,
	RestoreAllStructVarPins,
	SelectReferenceInLevel,
	SplitStructPin,
	StackNodesHorizontally,
	StackNodesVertically,
	StartWatchingPin,
	StopWatchingPin,
	StraightenConnections,
	ToggleBreakpoint,
};

/**
 * GraphEditor-implemented provider giving the K2 schema access to the FGraphEditorCommands
 * command list without a BlueprintGraph->GraphEditor link dependency. The implementation
 * forwards to FGraphEditorCommands::Get() on every call (dodging static-init ordering against
 * FGraphEditorCommands::Register). GraphEditor binds it at static-init; the accessors only run
 * from context-menu paths driven by GraphEditor UI, so the provider is always bound by the time
 * they are called.
 */
class IK2GraphContextCommands
{
public:
	virtual TSharedPtr<FUICommandInfo> GetCommand(EK2GraphContextCommand Command) const = 0;

	/** Forwards FGraphEditorCommands::BuildFindReferencesMenu. */
	virtual void BuildFindReferencesMenu(FMenuBuilder& MenuBuilder) const = 0;

protected:
	~IK2GraphContextCommands() = default;
};

BLUEPRINTGRAPH_API void SetK2GraphContextCommands(const IK2GraphContextCommands* Provider);
BLUEPRINTGRAPH_API const IK2GraphContextCommands& GetK2GraphContextCommands();
