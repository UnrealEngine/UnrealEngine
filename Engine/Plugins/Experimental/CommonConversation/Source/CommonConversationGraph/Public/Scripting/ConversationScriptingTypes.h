// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "ConversationRequirementNode.h"
#include "GameplayTagContainer.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "ConversationScriptingTypes.generated.h"

class UClass;
class UConversationGraphNode;
class UConversationNode;
class UEdGraphNode;

/** One message the compiler or the editor's load left on a graph node; see UConversationEditingSubsystem::GetCompileMessages. */
USTRUCT()
struct FConversationCompileMessage
{
	GENERATED_BODY()

	/** The node or subnode the message is about. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UEdGraphNode> GraphNode;

	UPROPERTY(meta = (PythonReadOnly))
	FString Message;
};

/** A node class the Conversation editor's add menus offer, as its class cache lists it; Blueprint classes may be unloaded. */
USTRUCT()
struct FConversationNodeClassInfo
{
	GENERATED_BODY()

	/** The class name, which for a Blueprint is the generated class name. */
	UPROPERTY(meta = (PythonReadOnly))
	FString ClassName;

	/** The name the add menu shows, before FName::NameToDisplayString spacing. */
	UPROPERTY(meta = (PythonReadOnly))
	FString DisplayName;

	/** The add menu's category; empty for a Blueprint, whose class cache entry carries no resolved class. */
	UPROPERTY(meta = (PythonReadOnly))
	FText Category;

	UPROPERTY(meta = (PythonReadOnly))
	bool bIsBlueprint = false;

	/** The Blueprint's package as a content browser virtual path; empty for a native class. */
	UPROPERTY(meta = (PythonReadOnly))
	FString GeneratedClassPackage;

	/** The class when it is loaded; null for an unloaded Blueprint, see UConversationEditingSubsystem::LoadNodeClass. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UClass> LoadedClass = nullptr;
};

/** Result of asking whether one node's output may be linked to another's input, as the Conversation editor decides it when a wire is dragged. */
USTRUCT()
struct FConversationConnectionCheck
{
	GENERATED_BODY()

	/** True when ConnectNodes on the pair succeeds as is. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bAllowed = false;

	/**
	 * The link is possible only by breaking a link one of the pins holds (a reroute node limited to one output link,
	 * with ConversationEditor.DisallowMultipleRerouteNodeOutputLinks set); disconnect it first.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bReplacesExisting = false;

	/** Why the link is refused, in the editor's words. Empty when bAllowed. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Reason;
};

/** A breakpoint on an entry point or task; see UConversationEditingSubsystem::GetBreakpoints. */
USTRUCT()
struct FConversationBreakpoint
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UConversationGraphNode> GraphNode;

	/** The node's GUID, which is also its compiled node's GUID and what a running conversation reports as its current node. */
	UPROPERTY(meta = (PythonReadOnly))
	FGuid NodeGuid;

	UPROPERTY(meta = (PythonReadOnly))
	bool bEnabled = false;
};

/** The last result a running conversation recorded for one requirement; see UConversationEditingSubsystem::GetConversationDebugState. */
USTRUCT()
struct FConversationRequirementResultEntry
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<const UConversationNode> RequirementNode;

	UPROPERTY(meta = (PythonReadOnly))
	EConversationRequirementResult Result = EConversationRequirementResult::Passed;
};

/** What the editor's debugger shows for a running conversation; see UConversationEditingSubsystem::GetConversationDebugState. */
USTRUCT()
struct FConversationInstanceDebugState
{
	GENERATED_BODY()

	/** The graph node of the conversation's current node; null when the node or its database cannot be resolved. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UConversationGraphNode> CurrentGraphNode;

	/** A breakpoint in an open Conversation editor is holding the conversation on its current node. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bSuspendedByBreakpoint = false;

	/** Whether visited nodes and requirement results are being recorded: a Conversation editor is open or SetDebugDataRecording is on. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bDebugDataRecorded = false;

	/** Every node the conversation visited while recording was on, in no particular order. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FGuid> VisitedNodeGuids;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FConversationRequirementResultEntry> RequirementResults;
};

/** Why an entry tag does or does not start a conversation; see UConversationEditingSubsystem::ResolveEntryTag. */
UENUM()
enum class EConversationEntryTagResolution : uint8
{
	/** Not computed: the query raised before it could answer. */
	None,
	/** An active, loaded provider compiles an outgoing link for the tag: StartConversation finds a first node. */
	Resolves,
	/** No visible database compiles the tag. */
	NoProvider,
	/** Providers exist, but none is indexed by the runtime registry: not a primary asset inside an active game feature plugin. */
	NoActiveProvider,
	/** An active provider is not loaded, so its destinations are unknown; pass bLoadProviders to load it. */
	ProvidersNotLoaded,
	/** At least one active, loaded provider was compiled by an older compiler; recompile and save them. */
	ProvidersCompiledOutOfDate,
	/** The active providers are loaded and current, but their entry points link to nothing. */
	NoOutgoingLink
};

/** One (database, entry identifier) row that compiles an entry tag; see UConversationEditingSubsystem::ResolveEntryTag. */
USTRUCT()
struct FConversationEntryTagProvider
{
	GENERATED_BODY()

	/** Virtual object path of the database. */
	UPROPERTY(meta = (PythonReadOnly))
	FString DatabasePath;

	UPROPERTY(meta = (PythonReadOnly))
	FString EntryIdentifier;

	/** The entry point nodes compiled for the tag. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FGuid> EntryNodeGuids;

	/** The nodes those entry points link to, the ones a started conversation picks from; filled only when bLoaded. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FGuid> DestinationGuids;

	/** Indexed by the runtime registry: a ConversationDatabase primary asset inside an active game feature plugin. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bActive = false;

	/** The database was in memory, or loaded on request, when DestinationGuids were read. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bLoaded = false;

	/** The compiled data, as the asset registry reports it (the in-memory object for a loaded database), is older than the current compiler. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bCompiledDataOutOfDate = false;
};

/** The answer to UConversationEditingSubsystem::ResolveEntryTag. */
USTRUCT()
struct FConversationEntryTagResolutionResult
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FGameplayTag EntryTag;

	/** Every visible database row compiling the tag, active or not. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FConversationEntryTagProvider> Providers;

	UPROPERTY(meta = (PythonReadOnly))
	EConversationEntryTagResolution Resolution = EConversationEntryTagResolution::None;

	/** Resolution spelled out with the counts, for a human reader. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Description;
};

/** A database linked to or from another through an entry tag; see UConversationEditingSubsystem::GetLinkedDatabases. */
USTRUCT()
struct FConversationDatabaseLink
{
	GENERATED_BODY()

	/** Virtual object path of the partner database. */
	UPROPERTY(meta = (PythonReadOnly))
	FString DatabasePath;

	/** The entry tag the link goes through: the partner's for an outbound link, the queried database's for an inbound one. */
	UPROPERTY(meta = (PythonReadOnly))
	FGameplayTag EntryTag;

	/** Whether the partner is indexed by the runtime registry (see FConversationEntryTagProvider::bActive). */
	UPROPERTY(meta = (PythonReadOnly))
	bool bActive = false;
};
