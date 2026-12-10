// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BehaviorTree/BehaviorTreeTypes.h"
#include "Containers/Array.h"
#include "Containers/EnumAsByte.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "HAL/Platform.h"
#include "Math/Box2D.h"
#include "Scripting/BehaviorTreeScriptingTypes.h"
#include "Templates/SubclassOf.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "UObject/ObjectMacros.h"

#include "BehaviorTreeEditingSubsystem.generated.h"

#define UE_API BEHAVIORTREEEDITOR_API

class UBehaviorTree;
class UBehaviorTreeDecoratorGraphNode;
class UBehaviorTreeGraph;
class UBehaviorTreeGraphNode;
class UBTCompositeNode;
class UBTDecorator;
class UBTNode;
class UBTService;
class UBTTaskNode;
class UEdGraphNode;
class UEdGraphNode_Comment;

/**
 * Edits Behavior Tree assets through their editor graph, with the same structural rules the
 * Behavior Tree editor applies: which node may hang under which pin, how many links a pin takes,
 * and which classes can be placed. Every edit of the asset is undoable and refreshes an open editor;
 * every one but SetFlowAbortMode recompiles the asset (editor selection changes the editor only, not the asset).
 * Failures raise a script error.
 *
 * Nodes are addressed by their graph node (UBehaviorTreeGraphNode); the compiled node instance
 * (UBTNode) that holds a node's settings is reached with GetNodeInstance. Edits are refused on a
 * tree the user could not edit in the content browser (hidden or read-only folder).
 *
 * Properties of an injected decorator (IsInjectedNode) are read-only here, as in the details panel:
 * its instance is a copy of the subtree's decorator, so edit the decorator in that subtree.
 * Writing such a property directly (set_editor_property or raw property access) is possible but not supported: it changes only that copy,
 * which never reaches the running tree and is replaced by a fresh copy once the subtree changes.
 * A decorator's FlowAbortMode is set with SetFlowAbortMode; writing it directly is possible but not supported either,
 * as it bypasses the checks and refresh SetFlowAbortMode performs.
 *
 * The graph GetGraph returns is an ordinary editor graph, so BlueprintToolset's generic graph tools apply to it:
 * GetNodeInfos, GetNodeNote, SetNodeNote, SetNodeNotePinned and DiffGraphs. SetNodePosition changes the position
 * only; the compiled child order follows X at the next rebuild of the asset, so MoveGraphNode is the way to move,
 * reorder and recompile in one step. ArrangeGraphLayered has no effect here (AutoArrange does). Take the graph from
 * GetGraph rather than a path: it is named "BehaviorTree" in a toolset-created tree and "Behavior Tree" in an
 * editor-created one. BlueprintToolset's comment-box functions need a Blueprint behind the graph; here comment boxes
 * are AddCommentBox, AddCommentBoxAt, GetCommentBoxes, GetCommentBoxNodes and RemoveCommentBox, and a box's text and
 * color are its NodeComment and CommentColor properties (BlueprintToolset's GetCommentBoxText and SetCommentBoxText
 * read and write them on any graph).
 */
UCLASS(MinimalAPI)
class UBehaviorTreeEditingSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	// ---------------------------------------------------------------- //
	// Read and traverse
	// ---------------------------------------------------------------- //

	/**
	 * Returns the tree's editor graph. Raises when the asset has none yet.
	 * Opening the tree in the editor creates the graph, as do AddRootComposite, AutoArrange and AddCommentBoxAt on a tree
	 * with no compiled root; every other write and every read refuses.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeGraph* GetGraph(UBehaviorTree* BehaviorTree);

	/** Returns the graph's root node, the one the root composite hangs under. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeGraphNode* GetRootGraphNode(UBehaviorTree* BehaviorTree);

	/**
	 * Returns the nodes linked under one of the parent's output pins in execution order: X then Y, the order the compile gives them.
	 * Two children at one position keep the last compile's order, which the next compile may swap; the editor's numbering pass
	 * sorts such ties on its own, so GetExecutionIndex may number them the other way round.
	 * @param OutputPin Ordinal among the parent's output pins: root and composites have one (0),
	 *                  Simple Parallel has two (0 main task, 1 background). A task has none, so any
	 *                  pin raises for it, as does a pin out of range.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API TArray<UBehaviorTreeGraphNode*> GetChildGraphNodes(UBehaviorTreeGraphNode* Parent, int32 OutputPin = 0);

	/** Returns the decorators attached to a node, in evaluation order. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API TArray<UBehaviorTreeGraphNode*> GetDecoratorGraphNodes(UBehaviorTreeGraphNode* Owner);

	/** Returns the services attached to a node. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API TArray<UBehaviorTreeGraphNode*> GetServiceGraphNodes(UBehaviorTreeGraphNode* Owner);

	/**
	 * Returns the node instance a graph node wraps, the object holding the node's settings.
	 * Raises for the root node and for a composite decorator, which have none: a composite decorator's conditions are the
	 * instances of its logic graph, see GetCompositeDecoratorGraphNodes and GetCompositeDecoratorLogic.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API UBTNode* GetNodeInstance(UBehaviorTreeGraphNode* GraphNode);

	/**
	 * Returns the graph node wrapping a node instance. A decorator inside a composite decorator
	 * resolves to the composite decorator's graph node.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeGraphNode* GetGraphNode(UBTNode* NodeInstance);

	/** Returns the tree a Run Behavior task runs. Raises when the instance is not a Run Behavior task. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API UBehaviorTree* GetSubtree(UBTNode* RunBehaviorNode);

	/**
	 * The error the last compile recorded on a graph node; empty when it compiled clean.
	 * Raises for null, for a node of no tree graph, and for a node removed from its graph (a stale handle).
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API FString GetNodeErrorMessage(UBehaviorTreeGraphNode* GraphNode);

	/**
	 * Whether a graph node was injected from a Run Behavior task's subtree, so it is read-only here.
	 * Raises for null, for a node of no tree graph, and for a node removed from its graph (a stale handle).
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API bool IsInjectedNode(UBehaviorTreeGraphNode* GraphNode);

	/**
	 * Whether a graph node is the root composite or one of its decorators (the root decorators).
	 * Raises for null, for a node of no tree graph, and for a node removed from its graph (a stale handle).
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API bool IsRootLevelNode(UBehaviorTreeGraphNode* GraphNode);

	/**
	 * Whether the Behavior Tree editor offers a class in its add menus: a concrete, non-deprecated,
	 * non-hidden node class. Null is not placeable.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API bool IsPlaceableNodeClass(TSubclassOf<UBTNode> NodeClass);

	/**
	 * The classes the editor's add menus offer under BaseClass, native and Blueprint, from the editor's class cache.
	 * Blueprints in folders the user cannot see are left out. Nothing is loaded.
	 * @param BaseClass UBTNode or a subclass; the listed classes derive from it.
	 * @return One entry per placeable class; IsPlaceableNodeClass is true for each loaded one.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API TArray<FBehaviorTreeNodeClassInfo> GetPlaceableNodeClasses(TSubclassOf<UBTNode> BaseClass);

	/**
	 * The class behind a GetPlaceableNodeClasses entry, loading a Blueprint's package when it is not loaded yet.
	 * Raises when the package is hidden from the user or fails to load.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read", ScriptMethod), Category = "BehaviorTree")
	static UE_API UClass* LoadNodeClass(const FBehaviorTreeNodeClassInfo& Info);

	// ---------------------------------------------------------------- //
	// Editor selection
	// ---------------------------------------------------------------- //

	/**
	 * The graph nodes selected in the tree's open editor, from its focused graph tab (the main graph or a composite
	 * decorator's logic graph). Empty when no graph tab has had focus. Raises when the tree has no open editor.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API TArray<UEdGraphNode*> GetSelectedGraphNodes(UBehaviorTree* BehaviorTree);

	/**
	 * Selects nodes in the tree's open editor: opens or focuses the tab of their graph, replaces the selection, and
	 * jumps to the first node. All nodes must belong to one graph of the tree. Raises when the tree has no open editor.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void SelectGraphNodes(UBehaviorTree* BehaviorTree, const TArray<UEdGraphNode*>& Nodes);

	// ---------------------------------------------------------------- //
	// Node implementation (the graph node context menu's Open Source Code and Open Blueprint)
	// ---------------------------------------------------------------- //

	/**
	 * Returns where a graph node's class is implemented: its Blueprint asset, or its native header and source files.
	 * Raises for a graph node with no node instance (see GetNodeInstance), for a Blueprint hidden from the user, for a cooked class
	 * with neither, for a native class where this editor does not allow C++ or cannot tell without the full editor (as in a commandlet),
	 * and when the native header is not found.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API FBehaviorTreeNodeImplementation GetNodeImplementation(UBehaviorTreeGraphNode* GraphNode);

	/**
	 * Opens a graph node's class implementation: the Blueprint editor for a Blueprint class, the class header in the IDE for a
	 * native one. Raises where GetNodeImplementation does, where there is no editor user interface (as in a commandlet), where this editor
	 * has no IDE, when the Blueprint editor does not open, and when the header is not found.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void OpenNodeImplementation(UBehaviorTreeGraphNode* GraphNode);

	// ---------------------------------------------------------------- //
	// Search
	// ---------------------------------------------------------------- //

	/**
	 * Finds nodes as the editor's Find in Behavior Tree panel does, over the tree's graph and also the conditions of its
	 * composite decorators, which the panel searches only while their logic graph is focused, and then by text alone: here a
	 * condition is also matched by its instance class and, for BlackboardKey and GameplayTag, its properties, as a decorator is.
	 * No editor needs to be open.
	 * SearchText is split at spaces; a node matches when every word occurs, ignoring case, in its title, graph node class name
	 * and comment with spaces removed (for a decorator, service or composite decorator condition also its instance class name,
	 * or None for a node without an instance, such as a composite decorator),
	 * or, for BlackboardKey and GameplayTag, in one blackboard key selector or name property, or one gameplay tag property,
	 * of its node instance, searched through nested structs and arrays.
	 * A condition's title is its description, as its logic graph shows it, so it can name the key or tag it tests.
	 * A condition's match returns its composite decorator, so a non-empty result holds nodes of one graph and can be passed
	 * to SelectGraphNodes as it is.
	 * Raises for a null tree, a tree with no editor graph or one of another class, and a SearchText with no words.
	 * @return The matching nodes in the graph's node order; a matching decorator or service follows its owner's place, decorators
	 *         before services, and does not bring its owner in. A comment box matches by its text. Empty when nothing matches.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API TArray<UEdGraphNode*> FindGraphNodes(UBehaviorTree* BehaviorTree, EBehaviorTreeSearchType SearchType, const FString& SearchText);

	// ---------------------------------------------------------------- //
	// Layout
	// ---------------------------------------------------------------- //

	/**
	 * Lays the graph out as the editor's Auto Arrange command does: the root at the top, children left to right in
	 * execution order, each level below its parent. Node sizes come from the open editor's widgets when the tree is
	 * open, and from fixed estimates otherwise, so a closed tree's layout can differ slightly from the editor's.
	 * Only a node's first output pin is followed, as in the editor, so a Simple Parallel's background branch stays where it is.
	 * Raises for a tree with a compiled root and no editor graph; opening it in the editor creates the graph.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void AutoArrange(UBehaviorTree* BehaviorTree);

	// ---------------------------------------------------------------- //
	// Execution index
	// ---------------------------------------------------------------- //

	/**
	 * The execution index of a node instance in the current graph, computed from the graph on each call without writing anything.
	 * The graph node displays the last compile's number until a rebuild.
	 * Two siblings at one position are numbered as the editor's numbering pass sorts them, which may be the reverse of the
	 * compiled order GetChildGraphNodes reads.
	 * Raises, and returns INDEX_NONE, for a node whose graph node is not connected to the root, for a subnode whose owner is not,
	 * for a condition its composite decorator's output does not reach, and for a root-level decorator (compiled without one).
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API int32 GetExecutionIndex(UBTNode* NodeInstance);

	/**
	 * The graph node (composite, task, decorator or service) whose instance carries ExecutionIndex in the current graph,
	 * numbered as GetExecutionIndex numbers it (fully tied siblings included: the one the numbering pass put there, which may
	 * not be the one the compiled order places there).
	 * A composite decorator's inner conditions carry indices of their own; those resolve to the composite decorator's graph node.
	 * @param BehaviorTree The tree; null raises.
	 * @param ExecutionIndex 0 up to but not including 65535 (the disconnected marker); anything else raises.
	 * @return The graph node, or null when no connected node has that index.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeGraphNode* FindGraphNodeByExecutionIndex(UBehaviorTree* BehaviorTree, int32 ExecutionIndex);

	// ---------------------------------------------------------------- //
	// Problems and Blackboard key rebinding
	// ---------------------------------------------------------------- //

	/**
	 * The problems of the tree's graph as it is now, read without compiling or changing anything: the next compile clamps an
	 * invalid abort mode of the tree's own decorators, so its problem is reported only until then.
	 * Every composite, task, decorator, service and composite decorator condition is checked for an unknown or deprecated class
	 * or no instance at all, the error its instance reports (the editor's error badge), and its top-level blackboard key properties
	 * against the tree's blackboard (arrays and nested structs are not checked, as the save does not rebind them).
	 * A decorator under a connected owner is also checked for its observer abort mode, except a root-level decorator; a composite
	 * decorator's condition only when its output node reaches it.
	 * An injected decorator is checked for its abort mode and for keys its blackboard (the tree's) lacks or of a type the property
	 * refuses, which the save rebinds on the copy; its other problems are its subtree's, reported there.
	 * A Run Behavior task is checked for a subtree blackboard the runtime refuses to run: one that is neither the tree's blackboard
	 * nor one of its parents, and has the same keys as none of them. The editor's "(Blackboard not compatible)" label uses a narrower
	 * rule, and also shows it for a subtree without a blackboard, which the runtime runs.
	 * A composite or task the root does not reach (the compile also stops below a node without an instance), and a condition its
	 * composite decorator's output node does not reach, are reported as disconnected; a disconnected node's decorators are not
	 * checked for abort modes.
	 * Raises for a null tree, a tree with no editor graph and one of another class.
	 * @return One entry per problem, in the graph's node order, each node's decorators then services after it, a composite
	 *         decorator's conditions after it. Empty when nothing is wrong.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API TArray<FBehaviorTreeNodeProblem> GetNodeProblems(UBehaviorTree* BehaviorTree);

	/**
	 * What saving the tree would do to its nodes' blackboard key properties, without changing anything. On save, every node
	 * instance in the tree's package checks its top-level FBlackboardKeySelector and FValueOrBlackboardKey properties against its
	 * blackboard and rebinds one naming a key that is missing or of a type it does not accept: a key selector whose
	 * bNoneIsAllowedValue is set moves to a key of an allowed type (the first such key of the last blackboard up the parent chain
	 * that has one) or keeps its key when there is none; any other key selector and every FValueOrBlackboardKey is reset to None.
	 * Each such property is listed, with what it becomes and why. The save logs each change as a LogBehaviorTree warning whose
	 * text swaps the two key selector cases. A node without a blackboard is left alone, as the save leaves it.
	 * Exact for a save that does not compile the tree first, such as EditorAssetLibrary.save_asset or Save All; the Behavior Tree
	 * editor's own Save compiles first, which also gives an unset key selector that does not accept None a key.
	 * A tree in the transient package is never saved, so it has none. Raises for a null tree.
	 * @return One entry per property the save would change or keep invalid; graph nodes first in the graph's node order, then
	 *         any other node instance in the package. Empty when the save changes nothing.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API TArray<FBehaviorTreeKeyRebinding> PreviewBlackboardKeyRebindings(UBehaviorTree* BehaviorTree);

	// ---------------------------------------------------------------- //
	// Structure
	// ---------------------------------------------------------------- //

	/**
	 * Asks whether Child may be linked under Parent's output pin, without changing anything. Both
	 * nodes must be in the same graph. See FBehaviorTreeConnectionCheck for what the answer carries.
	 * Refused with a reason while a Play In Editor session is running, as every edit is.
	 * @param OutputPin Ordinal among the parent's output pins, see GetChildGraphNodes.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API FBehaviorTreeConnectionCheck CanConnectNodes(UBehaviorTreeGraphNode* Parent, UBehaviorTreeGraphNode* Child, int32 OutputPin = 0);

	/**
	 * Adds a composite under a parent's output pin.
	 * @param Index Position among the pin's children; -1 appends.
	 * @param OutputPin Ordinal among the parent's output pins, see GetChildGraphNodes.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeGraphNode* AddComposite(
		UBehaviorTreeGraphNode* Parent, TSubclassOf<UBTCompositeNode> CompositeClass, int32 Index = -1, int32 OutputPin = 0);

	/**
	 * Adds a task under a parent's output pin.
	 * @param Index Position among the pin's children; -1 appends.
	 * @param OutputPin Ordinal among the parent's output pins, see GetChildGraphNodes.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeGraphNode* AddTask(
		UBehaviorTreeGraphNode* Parent, TSubclassOf<UBTTaskNode> TaskClass, int32 Index = -1, int32 OutputPin = 0);

	/** Adds the tree's single root composite. Raises when the tree already has one. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeGraphNode* AddRootComposite(UBehaviorTree* BehaviorTree, TSubclassOf<UBTCompositeNode> CompositeClass);

	/**
	 * Reorders a child among the siblings on the same output pin.
	 * @param NewIndex Target position; -1 or past the end moves it last.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void MoveGraphNode(UBehaviorTreeGraphNode* Parent, UBehaviorTreeGraphNode* Child, int32 NewIndex);

	/**
	 * Moves a composite or task, with its branch and subnodes, under another parent's output pin. Refused as
	 * CanConnectNodes would refuse it, leaving the graph unchanged. The root composite cannot be moved while it
	 * carries root decorators.
	 * @param Index Position among the pin's children; -1 or past the end appends.
	 * @param OutputPin Ordinal among the new parent's output pins, see GetChildGraphNodes.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void ReparentNode(UBehaviorTreeGraphNode* Node, UBehaviorTreeGraphNode* NewParent, int32 Index = -1, int32 OutputPin = 0);

	/**
	 * Removes a composite or task with its whole branch and subnodes. The root cannot be removed, and the root
	 * composite cannot be removed while it carries root decorators.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void RemoveGraphNode(UBehaviorTreeGraphNode* Node);

	/**
	 * Removes a composite or task, linking its children under its parent's pin in its place and order; the node's
	 * own subnodes go with it. Refused, leaving the graph unchanged, when the children could not hang there: a
	 * single-link pin takes one child, and the root pin takes only a composite. Removing the root composite makes its
	 * single composite child the root composite, and that child's decorators become the tree's root decorators. The
	 * root composite cannot be removed while it carries root decorators.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void RemoveNodeKeepChildren(UBehaviorTreeGraphNode* Node);

	// ---------------------------------------------------------------- //
	// Subnodes (decorators and services)
	// ---------------------------------------------------------------- //

	/**
	 * Asks whether a decorator or service of SubnodeClass may be attached to Owner, without changing anything.
	 * Composites and tasks take both; the root node, decorators and services take none; the class must be placeable;
	 * nothing attaches while a Play In Editor session is running. An attach index never refuses: it is clamped to the editable range.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API FBehaviorTreeAttachCheck CanAttachSubnode(UBehaviorTreeGraphNode* Owner, TSubclassOf<UBTNode> SubnodeClass);

	/**
	 * Attaches a decorator to a composite or task.
	 * @param Index Position among the owner's decorators; -1 appends after the last editable one. Injected decorators
	 *              stay last and are never displaced.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeGraphNode* AddDecorator(UBehaviorTreeGraphNode* Owner, TSubclassOf<UBTDecorator> DecoratorClass, int32 Index = -1);

	/**
	 * Attaches a service to a composite or task.
	 * @param Index Position among the owner's services; -1 appends.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeGraphNode* AddService(UBehaviorTreeGraphNode* Owner, TSubclassOf<UBTService> ServiceClass, int32 Index = -1);

	/**
	 * Moves a decorator or service to a position under the same or another owner, keeping its settings. Injected
	 * decorators cannot be moved.
	 * @param Index Position among the new owner's decorators or services; -1 appends after the last editable one.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void MoveSubnode(UBehaviorTreeGraphNode* Subnode, UBehaviorTreeGraphNode* NewOwner, int32 Index = -1);

	/** Detaches and deletes a decorator or service. Injected decorators cannot be removed. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void RemoveSubnode(UBehaviorTreeGraphNode* Subnode);

	// ---------------------------------------------------------------- //
	// Copy
	// ---------------------------------------------------------------- //

	/**
	 * Copies nodes with their branches and subnodes under TargetParent's output pin, in the same or another tree.
	 * Refused as CanConnectNodes would refuse the link, before anything changes.
	 * @param Nodes Composites or tasks sharing one parent, each listed once; each comes with everything below it, root decorators included.
	 * @param TargetParent Node whose pin receives the copies; the source parent is allowed.
	 * @param Index Position among the pin's children for the first copy; -1 appends.
	 * @param OutputPin Ordinal among the target parent's output pins, see GetChildGraphNodes.
	 * @return The copies of Nodes, in the order of Nodes.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API TArray<UBehaviorTreeGraphNode*> CopyNodes(
		const TArray<UBehaviorTreeGraphNode*>& Nodes, UBehaviorTreeGraphNode* TargetParent, int32 Index = -1, int32 OutputPin = 0);

	/**
	 * Copies a decorator or service, with its settings, onto TargetOwner in the same or another tree.
	 * @param Subnode Decorator or service to copy; an injected copy is refused, copy from the subtree instead.
	 * @param TargetOwner Composite or task that receives the copy, checked as CanAttachSubnode checks it.
	 * @param Index Position among the owner's decorators or services; -1 appends after the last editable one.
	 * @return The new subnode graph node on TargetOwner.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeGraphNode* CopySubnode(UBehaviorTreeGraphNode* Subnode, UBehaviorTreeGraphNode* TargetOwner, int32 Index = -1);

	// ---------------------------------------------------------------- //
	// Composite decorators (AND/OR/NOT logic graph)
	// ---------------------------------------------------------------- //

	/**
	 * Attaches an empty composite decorator to a composite or task. Its output node exists at once; conditions and
	 * operations are added and wired with the functions below, and only what reaches the output node compiles.
	 * @param Index Position among the owner's decorators; -1 appends after the last editable one.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeGraphNode* AddCompositeDecorator(UBehaviorTreeGraphNode* Owner, int32 Index = -1);

	/** Adds a condition (a decorator instance) to a composite decorator's logic graph, unconnected. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeDecoratorGraphNode* AddCompositeDecoratorCondition(
		UBehaviorTreeGraphNode* CompositeDecorator, TSubclassOf<UBTDecorator> DecoratorClass);

	/** Adds an And, Or or Not operation to a composite decorator's logic graph, unconnected. Test and Invalid raise. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeDecoratorGraphNode* AddCompositeDecoratorOperation(
		UBehaviorTreeGraphNode* CompositeDecorator, EBehaviorTreeDecoratorLogicOperation Operation);

	/**
	 * Wires From's output into To's input. To is an operation or the output node; From is a condition or an operation.
	 * @param InputIndex Input of To to use; -1 takes the first free one, adding one to an And or Or that is full.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void ConnectCompositeDecoratorNodes(
		UBehaviorTreeDecoratorGraphNode* From, UBehaviorTreeDecoratorGraphNode* To, int32 InputIndex = -1);

	/** Breaks the link From's output makes into To; the input pin stays, so an And or Or keeps its input count. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void DisconnectCompositeDecoratorNodes(UBehaviorTreeDecoratorGraphNode* From, UBehaviorTreeDecoratorGraphNode* To);

	/** Removes a condition or operation from its logic graph with its links. The output node cannot be removed. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void RemoveCompositeDecoratorNode(UBehaviorTreeDecoratorGraphNode* Node);

	/**
	 * The decorator instance a condition node of a composite decorator's logic graph tests.
	 * Raises when the node is null, is not inside a composite decorator's logic graph, was removed from that graph (a stale
	 * handle), belongs to a composite decorator that was itself removed from the tree, or is an operation or the output node,
	 * which test nothing.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API UBTDecorator* GetCompositeDecoratorCondition(UBehaviorTreeDecoratorGraphNode* ConditionNode);

	/** The composite decorator's logic graph nodes: the output node first, then conditions and operations in creation order. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API TArray<UBehaviorTreeDecoratorGraphNode*> GetCompositeDecoratorGraphNodes(UBehaviorTreeGraphNode* CompositeDecorator);

	/** The compiled logic of a composite decorator: what reaches its output node. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API FBehaviorTreeCompositeDecoratorLogic GetCompositeDecoratorLogic(UBehaviorTreeGraphNode* CompositeDecorator);

	// ---------------------------------------------------------------- //
	// Abort modes
	// ---------------------------------------------------------------- //

	/**
	 * The observer abort modes a decorator may be set to, as the details panel offers them: its own allowances
	 * narrowed by the parent composite's. A root-level decorator (no parent composite) is limited by its own only.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API TArray<TEnumAsByte<EBTFlowAbortMode::Type>> GetValidFlowAbortModes(UBTDecorator* Decorator);

	/**
	 * Sets a decorator's observer abort mode. Raises, listing the valid modes, when the mode is not one of them.
	 * The compiled tree holds the same decorator instance, so this edit does not recompile the asset.
	 * This is the supported way to change FlowAbortMode.
	 * Writing it directly (set_editor_property or raw property access) is possible but not supported:
	 * it skips the checks, undo transaction, refresh and dirty-marking SetFlowAbortMode performs,
	 * including the graph's ModCounter bump that makes parent trees re-copy their injected decorators.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void SetFlowAbortMode(UBTDecorator* Decorator, TEnumAsByte<EBTFlowAbortMode::Type> Mode);

	// ---------------------------------------------------------------- //
	// Root decorators
	// ---------------------------------------------------------------- //

	/**
	 * Adds a decorator to the tree's root composite, where the compiler collects the root decorators a tree
	 * contributes when it runs as a subtree. Raises without a root composite.
	 * @param Index Position among the root decorators; -1 appends.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API UBehaviorTreeGraphNode* AddRootDecorator(UBehaviorTree* BehaviorTree, TSubclassOf<UBTDecorator> DecoratorClass, int32 Index = -1);

	/** The root composite's decorators, in evaluation order. Raises without a root composite. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API TArray<UBehaviorTreeGraphNode*> GetRootDecoratorGraphNodes(UBehaviorTree* BehaviorTree);

	// ---------------------------------------------------------------- //
	// Subtrees
	// ---------------------------------------------------------------- //

	/**
	 * Points a Run Behavior task at a subtree (null clears it) and refreshes the read-only copies of the subtree's
	 * root decorators shown under the task, as the editor does when the property is edited in the details panel.
	 * Pointing it at the subtree it already references changes nothing: no transaction, no refresh, no ModCounter bump.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void SetSubtree(UBehaviorTreeGraphNode* RunBehaviorNode, UBehaviorTree* Subtree);

	/**
	 * Refreshes the injected root decorators of every Run Behavior task whose subtree changed since the last refresh,
	 * as saving the asset in the editor does. Needed after a subtree edit or after writing BehaviorAsset directly;
	 * a no-op, with no transaction, when nothing changed.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void RefreshInjectedNodes(UBehaviorTree* BehaviorTree);

	/**
	 * The subtree the Run Behavior task above an injected decorator runs, which the copy came from unless BehaviorAsset
	 * was written directly since. Raises for a node that is not injected.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API UBehaviorTree* GetInjectingSubtree(UBehaviorTreeGraphNode* InjectedNode);

	// ---------------------------------------------------------------- //
	// Comment boxes
	// ---------------------------------------------------------------- //

	/**
	 * Adds a comment box around nodes of a tree's graph, as the editor's Add Comment does for a selection. Nodes are
	 * measured as AutoArrange measures them: by their widget while the tree is open in an editor, by estimate otherwise.
	 * @param BehaviorTree the tree whose graph gets the box; raises when null or not editable
	 * @param Text the box's comment text
	 * @param Nodes the graph nodes to enclose; raises when empty, when one is null or when one is not in the tree's graph
	 * @param Padding space between the nodes and the box on every side; raises when negative or above
	 *        UE::AIGraph::MaxCommentBoxPadding, or when the box would leave the graph's coordinate range
	 * @return the new box; its text and color are editor properties (NodeComment, CommentColor)
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API UEdGraphNode_Comment* AddCommentBox(UBehaviorTree* BehaviorTree, const FString& Text, const TArray<UEdGraphNode*>& Nodes
		, int32 Padding = 50);

	/**
	 * Adds a comment box covering a rectangle of a tree's graph, without registered nodes.
	 * @param BehaviorTree the tree whose graph gets the box; raises when null, not editable,
	 *                     or carrying a compiled root without an editor graph (opening it in the editor creates the graph)
	 * @param Text the box's comment text
	 * @param Rect the box's bounds in graph space; raises when it is not finite, has no area or exceeds
	 *        UE::AIGraph::MaxCommentBoxCoordinate
	 * @return the new box
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API UEdGraphNode_Comment* AddCommentBoxAt(UBehaviorTree* BehaviorTree, const FString& Text, const FBox2D& Rect);

	/**
	 * The comment boxes of a tree's graph.
	 * @param BehaviorTree the tree to read; raises when null
	 * @return every comment box, in node-list order
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API TArray<UEdGraphNode_Comment*> GetCommentBoxes(UBehaviorTree* BehaviorTree);

	/**
	 * The nodes a comment box holds: those registered with it that are still in the graph, else those lying inside it
	 * (measured as AutoArrange measures them).
	 * @param CommentBox a box of a Behavior Tree graph; raises when null or elsewhere
	 * @return the member nodes, comment boxes excluded
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "BehaviorTree")
	static UE_API TArray<UEdGraphNode*> GetCommentBoxNodes(UEdGraphNode_Comment* CommentBox);

	/**
	 * Removes a comment box from its Behavior Tree graph; the nodes it held stay.
	 * @param CommentBox a box of a Behavior Tree graph; raises when null, elsewhere, or when the tree is not editable
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "BehaviorTree")
	static UE_API void RemoveCommentBox(UEdGraphNode_Comment* CommentBox);

	//~ Begin IToolsetProvider
	UE_API virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End IToolsetProvider
};

#undef UE_API
