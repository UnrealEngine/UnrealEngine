// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "GameplayTagContainer.h"
#include "HAL/Platform.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "Scripting/ConversationInstanceState.h"
#include "Scripting/ConversationScriptingTypes.h"
#include "Templates/SubclassOf.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "UObject/ObjectMacros.h"

#include "ConversationEditingSubsystem.generated.h"

#define UE_API COMMONCONVERSATIONGRAPH_API

class UConversationDatabase;
class UConversationEntryPointNode;
class UConversationGraph;
class UConversationGraphNode;
class UConversationGraphNode_Knot;
class UConversationInstance;
class UConversationNode;
class UConversationSubNode;
class UConversationTaskNode;
class UEdGraphNode;
class UWorld;

/**
 * Reads and edits Conversation Database assets through their editor graphs, with the rules the Conversation editor
 * applies. Every edit is undoable, recompiles the database and refreshes an open editor; the exceptions are breakpoints
 * and debug-data recording, which are transient debugger state (not undoable, no compile, allowed during PIE and on a
 * database the access policy below would refuse to edit). Failures raise a script error.
 *
 * Nodes are addressed by their graph node (UConversationGraphNode: entry points, tasks, and the requirement, choice and
 * side effect subnodes attached to a task); the compiled node instance (UConversationNode) that holds a node's settings
 * is reached with GetNodeInstance, and its properties with get_editor_property / set_editor_property. A raw property
 * write does not recompile: call RecompileDatabase afterwards. Reroute nodes (UConversationGraphNode_Knot) carry no
 * instance and are followed through by the traversal functions.
 *
 * Reachability, entry tags and output connections are compiled state: they describe the graph as of the last compile,
 * which the editor runs after most of its edits, every save runs, and PIE begin runs for out-of-date ConversationDatabase
 * primary assets. Call RecompileDatabase after raw edits, and on a database duplicated in the same script run before reading
 * it: a duplicate is recompiled on the tick after its duplication, and until then carries the source's compiled data,
 * keyed by the source's node GUIDs.
 * Edits are refused while PIE is running and on a database the user could not edit in the content browser, as
 * AssetScriptingUtils::GetAssetAccess judges it (hidden, read-only or disallowed path); a database in the transient
 * package, such as one a script builds in memory, is under no such policy.
 *
 * Comparing two revisions at node level uses the generic graph diff, so no function here: load the other revision with
 * SourceControl.load_asset_revision (awaited) or SourceControl.load_asset_from_file and load_object on the path either returns,
 * take GetGraphs of both databases, pair the graphs by name (by index when a name is missing) and run
 * BlueprintToolset.diff_graphs on each pair, which needs the EditorToolset plugin. Subnode additions, removals and
 * property changes come back in its differences, not in its node matches, which cover top-level nodes only.
 */
UCLASS(MinimalAPI)
class UConversationEditingSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	// ---------------------------------------------------------------- //
	// Read and traverse
	// ---------------------------------------------------------------- //

	/** The database's source graphs. Empty for a database never opened in the editor; EnsureDefaultGraph creates the first. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<UConversationGraph*> GetGraphs(UConversationDatabase* Database);

	/**
	 * The database's first graph, created as opening the database in the editor would when it has none yet.
	 * Creating it is an edit: undoable, compiled, refused on a database the user cannot edit and during PIE.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API UConversationGraph* EnsureDefaultGraph(UConversationDatabase* Database);

	/**
	 * Every entry point and task of every graph, in graph order, reachable or not.
	 * @param bIncludeSubNodes Also list each task's subnodes, in list order (attach order unless reordered), right after their task.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<UConversationGraphNode*> GetGraphNodes(UConversationDatabase* Database, bool bIncludeSubNodes = false);

	/** Every reroute node of every graph, in graph order. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<UConversationGraphNode_Knot*> GetRerouteNodes(UConversationDatabase* Database);

	/**
	 * The entry points and tasks no entry point reached as of the last compile, in graph order. An entry point without a
	 * tag and a node with a class error count as unreachable, as the compiler treats them.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<UConversationGraphNode*> GetUnreachableGraphNodes(UConversationDatabase* Database);

	/** Whether an entry point reached the node as of the last compile. A subnode answers for the task it is attached to. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API bool IsNodeReachable(UConversationGraphNode* GraphNode);

	/** The node instance a graph node wraps, the object holding the node's settings. Raises when the node's class is missing. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API UConversationNode* GetNodeInstance(UConversationGraphNode* GraphNode);

	/** The graph node (node or subnode) wrapping a node instance, searched in the instance's database. Raises when none wraps it. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API UConversationGraphNode* GetGraphNode(UConversationNode* NodeInstance);

	/**
	 * The graph node (node or subnode) with that NodeGuid. An entry point's or task's GUID is also its key in the database's
	 * full node map once compiled with an instance and in the reachable map when reached; a task's is what a linking
	 * UConversationNodeWithLinks names in OutputConnections, a tagged entry point's what EntryTags lists. A subnode's GUID
	 * appears in none of them. Raises when no node has it.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API UConversationGraphNode* FindGraphNodeByGuid(UConversationDatabase* Database, FGuid NodeGuid);

	/**
	 * The nodes a node's output links lead to, reroute nodes followed through, in the order the compiler writes
	 * OutputConnections: direct links sorted by their node's X position, the nodes behind a reroute node in link order.
	 * A node reached by two routes is listed twice, as the compiler lists it. Node is an entry point, a task or a reroute
	 * node; from a reroute node the whole result is in link order, as the compiler walks it.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<UConversationGraphNode*> GetOutgoingGraphNodes(UEdGraphNode* Node);

	/**
	 * The nodes whose output links lead to a node, reroute nodes followed through, in link order; a node reaching it by
	 * two routes is listed twice, as GetOutgoingGraphNodes lists the other end. Node is a task or a reroute node; an
	 * entry point has no input and yields nothing.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<UConversationGraphNode*> GetIncomingGraphNodes(UEdGraphNode* Node);

	/**
	 * A task's requirement, choice and side effect subnodes in one list, in its list order (attach order unless reordered).
	 * Empty for an entry point; a subnode raises.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<UConversationGraphNode*> GetSubNodes(UConversationGraphNode* TaskNode);

	/**
	 * The nodes and subnodes of every graph matching SearchText by the editor's Find tab's rule: every space-separated
	 * token must occur, case-insensitively, in the node's title, graph node class name (ConversationGraphNode_Task, not
	 * the instance's class) and comment joined into one string with spaces removed. Unlike the tab, this searches every
	 * graph and lists Conversation nodes only, no reroute nodes. Property values are not searched; read them from
	 * GetNodeInstance. Empty text matches nothing.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<UConversationGraphNode*> FindGraphNodes(UConversationDatabase* Database, const FString& SearchText);

	/**
	 * Recompiles the database from its graphs, as opening it in the editor does: refreshes each node's class error
	 * state, then rebuilds the node maps, entry tags, output connections and reachability. Undoable.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API void RecompileDatabase(UConversationDatabase* Database);

	// ---------------------------------------------------------------- //
	// Compile
	// ---------------------------------------------------------------- //

	/** The version the compiler writes into a database today; a database compiled with a lower one is out of date. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API int32 GetCompilerVersion();

	/**
	 * Whether the database was compiled by an older compiler or never compiled, the test the editor runs at PIE begin.
	 * A version test only: a fresh duplicate carries its source's version and reads as current until its recompile tick.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API bool IsCompiledDataOutOfDate(UConversationDatabase* Database);

	/**
	 * Object paths, virtual as the content browser shows them, of every Conversation Database asset the user can see whose
	 * compiled data is out of date or missing, read from the asset registry; nothing is loaded. For a loaded database the
	 * registry reports the in-memory object, so a recompile not yet saved counts as current. Raises while the registry is
	 * still gathering assets.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<FString> FindOutOfDateDatabases();

	/**
	 * Loads and recompiles every database FindOutOfDateDatabases lists, each as RecompileDatabase does, in one undoable
	 * step and without the editor's save prompt; nothing is saved. Raises while the registry is gathering and during PIE,
	 * and, after recompiling the rest, for assets that failed to load or are read-only, naming each.
	 * When it raises, the returned list does not reach a script caller; find the recompiled databases by their dirty packages.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API TArray<UConversationDatabase*> RecompileOutOfDateDatabases();

	/**
	 * The messages the editor shows on the database's nodes and subnodes: the compiler's, as of the last compile, on nodes
	 * ("No EntryTag set", "Unknown Node", "Duplicate GUID"), and the class errors it computes on load, on nodes and subnodes
	 * (deprecated or missing class; RecompileDatabase refreshes them). A node carrying both yields two entries, the compiler's first.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<FConversationCompileMessage> GetCompileMessages(UConversationDatabase* Database);

	// ---------------------------------------------------------------- //
	// Authoring
	// ---------------------------------------------------------------- //

	/**
	 * The node classes the editor's add menus offer under BaseClass (a subclass of ConversationNode: task, entry point,
	 * requirement, choice or side effect), Blueprint classes included and left unloaded; a Blueprint the user cannot see
	 * is omitted.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<FConversationNodeClassInfo> GetPlaceableNodeClasses(TSubclassOf<UConversationNode> BaseClass);

	/**
	 * The class behind a GetPlaceableNodeClasses entry, loading a Blueprint's package when it is not loaded yet.
	 * Raises for a native name that is not a loaded native class, for a Blueprint whose asset is hidden from the user or
	 * not registered in the asset registry (or while the registry still gathers), whose package fails to load or holds
	 * no such class, and for a class that is not a Conversation node class.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read", ScriptMethod), Category = "Conversation")
	static UE_API UClass* LoadNodeClass(const FConversationNodeClassInfo& Info);

	/** Whether the editor's add menus offer the class: concrete, not deprecated, not hidden, allowed by the project's node class permissions. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API bool IsPlaceableNodeClass(TSubclassOf<UConversationNode> NodeClass);

	/**
	 * Adds an entry point to the graph, as the add menu does, and tags it. Compiles the database.
	 * @param EntryTag The tag conversations start from; an invalid tag is accepted and reported by GetCompileMessages ("No EntryTag set").
	 * @param Position Top-left corner in graph units, snapped to the editor grid as the add menu snaps it; (0, 0) is fine
	 * for a script that arranges nothing.
	 * @param EntryPointClass A placeable ConversationEntryPointNode subclass; null for ConversationEntryPointNode itself.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API UConversationGraphNode* AddEntryPoint(UConversationGraph* Graph, FGameplayTag EntryTag, FVector2D Position
		, TSubclassOf<UConversationEntryPointNode> EntryPointClass = nullptr);

	/**
	 * Adds a task of a placeable class to the graph, as the add menu does. Compiles the database.
	 * @param Position Top-left corner in graph units, snapped to the editor grid as the add menu snaps it.
	 * @param LinkFrom An entry point, task or reroute node of the same graph whose output links to the new task, under
	 * ConnectNodes' rules (nothing is added when the link is refused); null for an unlinked task.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API UConversationGraphNode* AddTask(UConversationGraph* Graph, TSubclassOf<UConversationTaskNode> TaskClass, FVector2D Position
		, UEdGraphNode* LinkFrom = nullptr);

	/**
	 * Attaches a requirement, choice or side effect of a placeable class to a task, as the task's context menu does;
	 * the kind follows the class. Compiles the database.
	 * @param Index Position in the task's single subnode list (the order GetSubNodes returns); a negative index, or any index past the end, appends.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API UConversationGraphNode* AddSubNode(UConversationGraphNode* TaskNode, TSubclassOf<UConversationSubNode> SubNodeClass
		, int32 Index = -1);

	/**
	 * Moves a subnode to a task of the same database (the same task reorders it), keeping its settings. Compiles the database.
	 * @param Index Position in the new task's subnode list; a negative index, or any index past the end, appends.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API void MoveSubNode(UConversationGraphNode* SubNode, UConversationGraphNode* NewTaskNode, int32 Index = -1);

	/** Detaches and deletes a subnode, as the editor's delete does. Compiles the database. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API void RemoveSubNode(UConversationGraphNode* SubNode);

	/**
	 * The nodes a node's output pin links to directly, reroute nodes included and not followed through, in link order:
	 * the set SetOutgoingOrder takes. Node is an entry point, task or reroute node.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<UEdGraphNode*> GetOutputLinkedNodes(UEdGraphNode* Node);

	/**
	 * The nodes whose output pins link to a node's input directly, reroute nodes included and not followed through, in
	 * link order. Node is a task or reroute node; an entry point has no input and yields nothing.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<UEdGraphNode*> GetInputLinkedNodes(UEdGraphNode* Node);

	/**
	 * Whether ConnectNodes(From, To) would link From's output to To's input: the editor's wire rules (same node, task
	 * rules, and with ConversationEditor.DisallowMultipleRerouteNodeOutputLinks set, a reroute node limited to one output
	 * link) plus a cycle check over every link. From is an entry point, task
	 * or reroute node of To's graph; To a task or reroute node. A pair already linked is reported as not allowed.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API FConversationConnectionCheck CanConnectNodes(UEdGraphNode* From, UEdGraphNode* To);

	/** Links From's output to To's input under CanConnectNodes' rules, raising with the reason when refused. Compiles the database. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API void ConnectNodes(UEdGraphNode* From, UEdGraphNode* To);

	/** Breaks the link from From's output to To's input, raising when there is none. Compiles the database. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API void DisconnectNodes(UEdGraphNode* From, UEdGraphNode* To);

	/**
	 * Replaces the link from From's output to To's input with a reroute node on it, as double-clicking the wire does;
	 * raises when the nodes are not linked. The compiled connections keep their set; behind an entry point or task the
	 * reroute node's X takes To's place in their order, behind a reroute node the new one goes last in its link order.
	 * Compiles the database.
	 * @param Position Top-left corner of the reroute node in graph units.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API UConversationGraphNode_Knot* InsertRerouteNode(UEdGraphNode* From, UEdGraphNode* To, FVector2D Position);

	/**
	 * Deletes an entry point, task or reroute node with its links and, for a task, its subnodes, as the editor's delete
	 * does. A subnode goes through RemoveSubNode. Compiles the database.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API void RemoveGraphNode(UEdGraphNode* Node);

	/**
	 * Sets the order the compiler gives the nodes linked from an entry point's or task's output (the order of its
	 * OutputConnections and of the choices a player sees) by re-spacing their X positions left to right; Y is kept.
	 * OrderedTargets is exactly GetOutputLinkedNodes(From) in the wanted order, reroute nodes included. Raises for a
	 * reroute node, or any reroute node on the chain behind it, with more than one output link (the order behind it is
	 * link order; link the nodes directly) and for a target that another entry point or task links as well, since its X
	 * orders that parent's children too (a reroute parent lists its children in link order, so it does not count).
	 * Compiles the database.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API void SetOutgoingOrder(UConversationGraphNode* From, const TArray<UEdGraphNode*>& OrderedTargets);

	/**
	 * Copies entry points, tasks and reroute nodes of one graph into TargetGraph (the same or another database's), as the
	 * editor's copy and paste do: each task's subnodes come along, links among the copied nodes survive, links to other
	 * nodes are dropped, every copy gets a new GUID. A subnode in Nodes raises: copy its task, or use AddSubNode.
	 * Compiles the target database.
	 * @param Position Where the copies are centered, in graph units, keeping their layout.
	 * @return The copy of each node in Nodes, in that order.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API TArray<UEdGraphNode*> CopyGraphNodes(const TArray<UEdGraphNode*>& Nodes, UConversationGraph* TargetGraph, FVector2D Position);

	// ---------------------------------------------------------------- //
	// Debugger
	// ---------------------------------------------------------------- //

	/** Whether the node can hold a breakpoint: entry points and tasks can, subnodes cannot. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API bool CanPlaceBreakpoint(UConversationGraphNode* GraphNode);

	/**
	 * Adds a breakpoint to the node, or enables or disables the one it has. Breakpoints are transient: not saved with the
	 * asset, not undoable. A breakpoint halts a conversation only while a Conversation editor for the database is open;
	 * open one with AssetEditorSubsystem.open_editor_for_assets before PIE to halt on it.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API void SetBreakpoint(UConversationGraphNode* GraphNode, bool bEnabled = true);

	/** Removes the node's breakpoint; nothing happens when it has none. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API void RemoveBreakpoint(UConversationGraphNode* GraphNode);

	/** Every breakpoint of the database's graphs, in graph order, enabled or not. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<FConversationBreakpoint> GetBreakpoints(UConversationDatabase* Database);

	/**
	 * The started conversations of World, found by walking every conversation instance (the editor's debugger also lists
	 * instances that have not started or have ended). World is the server's world: PIE clients run no conversations.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<UConversationInstance*> GetActiveConversations(UWorld* World);

	/** The runtime view of a running conversation: database, current node, participants and offered choices. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API FConversationInstanceState GetConversationState(UConversationInstance* Instance);

	/**
	 * The conversations running in World that stand on a node of the database (or, when their current node cannot be
	 * resolved, were started from its graph), or visited one of its nodes while recording. World is the server's world:
	 * PIE clients run no conversations.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<UConversationInstance*> GetActiveConversationsForDatabase(UWorld* World, UConversationDatabase* Database);

	/**
	 * What the editor's debugger shows for a running conversation: its current graph node, whether a breakpoint holds it,
	 * and the nodes and requirement results recorded while a Conversation editor was open or SetDebugDataRecording was on.
	 * The runtime view (database, current node, participants, choices) is GetConversationState.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API FConversationInstanceDebugState GetConversationDebugState(UConversationInstance* Instance);

	/**
	 * Makes conversations record their visited nodes and requirement results without a Conversation editor open, until
	 * turned off or the editor shuts down. Only conversations started while recording is on record from their first node.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Conversation")
	static UE_API void SetDebugDataRecording(bool bEnabled);

	/** Whether conversations record debug data right now: a Conversation editor is open or SetDebugDataRecording is on. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API bool IsDebugDataRecording();

	// ---------------------------------------------------------------- //
	// Registry queries (asset side)
	// ---------------------------------------------------------------- //

	/**
	 * Which visible databases compile an entry tag and whether a conversation started at it would find a first node, the
	 * way the runtime registry decides (only a ConversationDatabase primary asset inside an active game feature plugin
	 * counts as active). Read from the asset registry as of its last update; nothing is loaded unless asked.
	 * Raises for an invalid tag, while the asset registry still gathers, when the project declares no
	 * ConversationDatabase primary asset type, and when a requested load fails.
	 * @param bLoadProviders Load the active providers that are not in memory, so their destinations are known.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API FConversationEntryTagResolutionResult ResolveEntryTag(FGameplayTag EntryTag, bool bLoadProviders = false);

	/**
	 * The visible databases the database links into: one row per (partner, exit tag of the database the partner compiles
	 * as an entry tag). The database's exit tags are read live, the partners' entry tags from the asset registry.
	 * Raises for a null or hidden database, while the asset registry still gathers, and without the primary asset type.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<FConversationDatabaseLink> GetLinkedDatabases(UConversationDatabase* Database);

	/**
	 * The visible databases linking into the database: one row per (partner, entry tag of the database the partner names
	 * as an exit tag). The database's entry tags are read live, the partners' exit tags from the asset registry.
	 * Raises for a null or hidden database, while the asset registry still gathers, and without the primary asset type.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<FConversationDatabaseLink> GetLinkingDatabases(UConversationDatabase* Database);

	/**
	 * Every entry tag some visible database compiles, active or not: the tags ResolveEntryTag finds providers for.
	 * Raises while the asset registry still gathers and without the primary asset type.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Conversation")
	static UE_API TArray<FGameplayTag> GetCompiledEntryTags();

	//~ Begin USubsystem
	virtual void Deinitialize() override;
	//~ End USubsystem

	//~ Begin IToolsetProvider
	virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End IToolsetProvider

private:
	/** Whether this subsystem holds one count on UConversationInstance::ActiveDebuggerCounter (SetDebugDataRecording). */
	bool bHoldsDebugDataRecording = false;
};

#undef UE_API
