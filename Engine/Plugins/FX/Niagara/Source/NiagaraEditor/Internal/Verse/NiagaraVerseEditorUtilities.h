// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "NiagaraCommon.h"
#include "NiagaraParameterMapHistoryFwd.h"
#include "UObject/NameTypes.h"

class UClass;
class UEdGraph;
class UEdGraphNode;
class UEdGraphPin;
class UNiagaraGraph;
class UNiagaraNode;
class UNiagaraNodeFunctionCall;
class UNiagaraNodeOutput;
class UNiagaraNodeWithDynamicPins;
class UNiagaraScript;
class UNiagaraSystem;
enum EEdGraphPinDirection : int;
struct FNiagaraTypeDefinition;
struct FNiagaraVariable;

/**
 * The node kinds a Verse translation handles specially. Naming them here rather than casting at the call site covers
 * the classes declared in NiagaraEditor's private headers, and spares the rest a StaticClass export apiece.
 */
enum class ENiagaraVerseNodeKind : uint8
{
	Other,
	Convert,
	Select,
	StaticSwitch,
	ParameterMapGet,
	ParameterMapSet,
	/** Reported ahead of ParameterMapSet, which it derives from, so a loop is never translated as a plain map write. */
	ParameterMapFor,
	If,
	/** Reported ahead of FunctionCall, which it derives from, so a caller can treat the two separately in any order. */
	CustomHlsl,
	FunctionCall,
};

/** One connection of a convert node, flattened out of the node's own connection type. */
struct FNiagaraVerseConvertConnection
{
	FGuid SourcePinId;
	TArray<FName> SourcePath;
	FGuid DestinationPinId;
	TArray<FName> DestinationPath;
};

/** The option layout a select or static switch node presents for one of its output pins. */
struct FNiagaraVerseSelectorOptions
{
	TArray<UEdGraphPin*> OptionPins;

	/** Null on a static switch that branches on InputParameterName rather than on a wired pin. */
	UEdGraphPin* SelectorPin = nullptr;

	/** The selector value each option answers to, in the same order as OptionPins. */
	TArray<int32> OptionValues;

	FNiagaraTypeDefinition SelectorType;

	/** The module input a static switch branches on when it has no selector pin. */
	FName InputParameterName;

	/** Set when a static switch is driven by a compile time constant, so there is no module input to branch on at all. */
	FName SwitchConstant;
};

/**
 * The graph and stack authoring surface used by the Niagara Verse plugin, which generates stacks from Verse source
 * and so drives editor operations no other module outside Niagara needs. Keeping it here means that dependency is one
 * reviewable list rather than exports spread through the public headers, and that it is not API licensees build
 * against. Everything below forwards to FNiagaraEditorUtilities, FNiagaraEditorModule or FNiagaraStackGraphUtilities.
 */
namespace FNiagaraVerseEditorUtilities
{
	/** Loads the plugin assets of a class that the add menus offer, so generation sees modules that were never opened. */
	NIAGARAEDITOR_API void PreloadSelectablePluginAssetsByClass(UClass* InClass);

	/** Drops the cached script asset data, which still describes the signature a regenerated module had before it changed. */
	NIAGARAEDITOR_API void InvalidateCachedScriptAssetData();

	/** Re-resolves every script that calls into the given script, so callers pick up its regenerated signature. */
	NIAGARAEDITOR_API void RefreshAllScriptsFromExternalChanges(UNiagaraScript& OriginatingScript, UNiagaraGraph& OriginatingGraph);

	/**
	 * Collects the parameter map histories for one usage of a module graph. BuildParameterMaps is not used because it
	 * hardcodes the compilation filter, which folds every static switch to its unset default and so hides the branches
	 * a Verse translation keeps as config fields; driving the output node directly sees the whole graph.
	 */
	NIAGARAEDITOR_API void BuildParameterMapHistories(UNiagaraNodeOutput& OutputNode, ENiagaraScriptUsage Usage, TArray<FNiagaraParameterMapHistory>& OutHistories);

	/**
	 * Removes emitters the way the editor does: the overview nodes, and the handle view models and sequencer tracks that
	 * a raw handle removal would leave pointing at deleted data.
	 */
	NIAGARAEDITOR_API void RemoveEmittersFromSystem(UNiagaraSystem& System, const TSet<FGuid>& EmitterHandleIds);

	NIAGARAEDITOR_API void RelayoutGraph(UEdGraph& Graph);

	NIAGARAEDITOR_API void NotifyGraphNeedsRecompile(UNiagaraGraph& Graph);

	/** Returns the module nodes feeding the output node in the order they execute. */
	NIAGARAEDITOR_API void GetOrderedModuleNodes(UNiagaraNodeOutput& OutputNode, TArray<UNiagaraNodeFunctionCall*>& OutModuleNodes);

	NIAGARAEDITOR_API bool RemoveModuleFromStack(UNiagaraScript& OwningScript, UNiagaraNodeFunctionCall& ModuleNode);

	/** Removes the nodes that supplied an overridden module input, leaving the override pin itself for the caller. */
	NIAGARAEDITOR_API void RemoveNodesForStackFunctionInputOverridePin(UEdGraphPin& StackFunctionInputOverridePin);

	NIAGARAEDITOR_API FNiagaraVariable CreateRapidIterationParameter(const FString& UniqueEmitterName, ENiagaraScriptUsage ScriptUsage, const FName& AliasedInputName, const FNiagaraTypeDefinition& InputType);

	NIAGARAEDITOR_API ENiagaraVerseNodeKind GetNodeKind(const UEdGraphNode& Node);

	NIAGARAEDITOR_API void GetConvertConnections(const UNiagaraNode& ConvertNode, TArray<FNiagaraVerseConvertConnection>& OutConnections);

	/**
	 * Recovers the option layout a select or static switch presents for one of its output pins, which is knowledge of
	 * how AllocateDefaultPins arranges the node rather than anything a translation should be rederiving. A layout that
	 * does not line up returns false rather than guessing, so the caller can report the node instead of miswiring it.
	 */
	NIAGARAEDITOR_API bool GetSelectorOptions(const UNiagaraNode& SelectorNode, const UEdGraphPin& OutputPin, FNiagaraVerseSelectorOptions& OutOptions);

	NIAGARAEDITOR_API UNiagaraNodeWithDynamicPins* CreateParameterMapGetNode(UNiagaraGraph& Graph);

	NIAGARAEDITOR_API UNiagaraNodeWithDynamicPins* CreateParameterMapSetNode(UNiagaraGraph& Graph);

	/** Returns the input pin holding the default value a parameter map get falls back to for one of its output pins. */
	NIAGARAEDITOR_API UEdGraphPin* GetParameterMapGetDefaultPin(const UNiagaraNode& GetNode, const UEdGraphPin& OutputPin);

	/** Adds a typed pin to a node that takes them, which is how a generated node gets the pins its signature calls for. */
	NIAGARAEDITOR_API UEdGraphPin* AddTypedPin(UNiagaraNodeWithDynamicPins& Node, EEdGraphPinDirection Direction, const FNiagaraTypeDefinition& Type, FName PinName);

	/** True for the trailing pin a dynamic pin node offers to add through, which carries no value of its own. */
	NIAGARAEDITOR_API bool IsAddPin(const UEdGraphPin* Pin);

	/**
	 * Offers a UNiagaraNodeCustomHlsl subclass in the graph add menu. Registered by whoever can author the node's body
	 * rather than found by walking subclasses, so a node is only offered while the plugin that compiles it is loaded.
	 */
	NIAGARAEDITOR_API void RegisterCustomCodeNodeClass(UClass& NodeClass);
	NIAGARAEDITOR_API void UnregisterCustomCodeNodeClass(UClass& NodeClass);

	/** The registered classes that are still live, so a caller never sees one whose module unloaded without unregistering. */
	TArray<UClass*> GetCustomCodeNodeClasses();
}
