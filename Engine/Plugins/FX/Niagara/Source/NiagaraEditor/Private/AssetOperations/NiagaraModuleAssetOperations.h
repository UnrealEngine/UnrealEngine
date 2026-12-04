// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Delegates/Delegate.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "NiagaraTypes.h"
#include "NiagaraVariant.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class FText;
class UObject;
class UNiagaraNode;
class UNiagaraNodeAssignment;
class UNiagaraNodeFunctionCall;
class UNiagaraNodeOutput;
class UNiagaraScript;
class UNiagaraSystem;
enum class ENiagaraScriptUsage : uint8;
struct FNiagaraEmitterHandle;
struct FNiagaraVariable;
struct FVersionedNiagaraEmitter;

namespace UE::Niagara::AssetOperations
{
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnModuleEnabledChanged, UNiagaraNodeFunctionCall&);
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnModuleRemoved, UNiagaraSystem&, UNiagaraNodeFunctionCall&, const TArray<UObject*>&);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnModuleAdded, UNiagaraSystem&, UNiagaraNodeFunctionCall&);
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnParameterUsersRemoved, UNiagaraSystem&, const FNiagaraEmitterHandle&, const TArray<FNiagaraVariable>&);

	/** Broadcasts after applying the enabled state, including repeated values, within the operation's transaction scope. */
	FOnModuleEnabledChanged& OnModuleEnabledChanged();

	/** Broadcasts after removal and layout, within the transaction scope. The payload contains removed parameter DIs. */
	FOnModuleRemoved& OnModuleRemoved();

	/** Broadcasts after AddModule or AddSetParametersModule placed the module and laid out its graph, within the transaction scope. */
	FOnModuleAdded& OnModuleAdded();

	/** Broadcasts within the transaction scope with the emitter handle given to RemoveUnreferencedParameterUsers and the parameters it cleared. */
	FOnParameterUsersRemoved& OnParameterUsersRemoved();

	/** BaseEmitter is selected by the caller; an empty context treats modules as non-inherited. */
	bool CanMoveAndDeleteModule(const UNiagaraNodeFunctionCall& ModuleNode, const UNiagaraNodeOutput& OutputNode,
		FVersionedNiagaraEmitter BaseEmitter);

	void SetModuleEnabled(UNiagaraNodeFunctionCall& ModuleNode, bool bEnabled, bool bShouldTransact = true);

	/**
	 * Requires a valid stack in OwningSystem, of OwningEmitterHandle or, given an empty handle, the system's own. Removing a Set Parameters module also clears what read its targets downstream, as
	 * RemoveUnreferencedParameterUsers does, and running instances are reset. Successful removal publishes OnModuleRemoved.
	 */
	bool RemoveModule(UNiagaraSystem& OwningSystem, const FNiagaraEmitterHandle& OwningEmitterHandle, UNiagaraNodeFunctionCall& ModuleNode, bool bShouldTransact = true);

	/**
	 * For each parameter no graph references any more, clears what reads it outside the graphs: renderer and simulation stage bindings and, for a
	 * User parameter, data interface user parameter bindings and the exposed parameter. Emitter and Particles parameters are looked up in the
	 * EmitterHandle's graph and cleared from that emitter; User and System parameters in the system's and every emitter's graph and
	 * cleared from all of them; other namespaces are left alone. StackContext parameters, as a Set Parameters module in a simulation stage writes
	 * them, are read in StackContextNamespace, the namespace of the stage they run in. Publishes OnParameterUsersRemoved and returns true when
	 * it clears any.
	 */
	bool RemoveUnreferencedParameterUsers(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, TConstArrayView<FNiagaraVariable> Parameters, TOptional<FName> StackContextNamespace = TOptional<FName>(), bool bShouldTransact = true);

	/**
	 * The output node of one of the system's stacks: a system stack with an empty EmitterHandle, else that emitter's, with UsageId telling
	 * event handler and simulation stage stacks apart. The handle is matched to the system's by id, so a copy read earlier still names the
	 * emitter. Null when there is no such stack, as for a lightweight emitter or a handle of another system.
	 */
	UNiagaraNodeOutput* FindStackOutputNode(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId);

	/** The emitter whose stacks hold Node, an empty handle for the system's own stacks. False for a node in no stack of the system. */
	bool FindStackEmitterHandle(const UNiagaraSystem& System, const UNiagaraNode& Node, FNiagaraEmitterHandle& OutEmitterHandle);

	/** How AddModule places a module, beyond its stack and index. */
	struct FAddModuleOptions
	{
		/** The script version to call; invalid selects the exposed version, as the stack's add menu does. */
		FGuid Version;

		/**
		 * Moves the module to the nearest index that satisfies its dependencies, as the add menu does when appending. Needs the system open in an
		 * editor, whose view of the system lists the stack's modules for FNiagaraStackGraphUtilities::DependencyUtilities::FindBestIndexForModuleInStack.
		 */
		bool bFixupIndexForDependencies = false;

		/** Has the system recompile; an editor that compiles on its own setting, as the stack does, passes false. */
		bool bRequestCompile = true;

		/** The call's name; empty derives it from the script's, as the add menu does. Made unique among the graph's calls. */
		FString CallName;

		/** The call node's id, set before its inputs are; invalid gives it a new one. Must not be one the stack's graph already has. */
		FGuid NodeId;

		/**
		 * Sets up the placed module's inputs before the graph is laid out, the compile requested and OnModuleAdded broadcast, so listeners and
		 * the compile see the finished module. The stack resets each input to initialize its default, which needs a view model, so the caller
		 * supplies it.
		 */
		TFunction<void(UNiagaraNodeFunctionCall&)> InitializeInputs;
	};

	/**
	 * Whether AddModule would add ModuleScript to the stack at Index, and if not, why: the script must be a module asset, one of the system's
	 * scratch pads or one of the target emitter's, its Version must exist and support the stack's usage, and Index must be in [0, the stack's
	 * module count] or INDEX_NONE, and a valid NodeId must not be one the stack's graph already has.
	 */
	bool CanAddModule(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, const UNiagaraScript& ModuleScript, int32 Index, FText& OutReason, const FGuid& Version = FGuid(), const FGuid& NodeId = FGuid());

	/**
	 * Adds a call to ModuleScript to the stack at Index in module order, INDEX_NONE appending, and unless told not to, has the system recompile. Broadcasts
	 * OnModuleAdded. Null, with nothing changed, when CanAddModule refuses it. Without Options.InitializeInputs the module's inputs are left as
	 * its graph gives them, which for some scripts is not what the stack's add menu makes. The returned node belongs to the stack's graph and is
	 * gone once the module is removed, undo included.
	 */
	UNiagaraNodeFunctionCall* AddModule(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, UNiagaraScript& ModuleScript, int32 Index, const FAddModuleOptions& Options = FAddModuleOptions(), bool bShouldTransact = true);

	/** One parameter a Set Parameters module writes, and the value it writes to it. */
	struct FSetParametersEntry
	{
		/** The parameter by its full name, such as Particles.Color; whether the stack may write its namespace is left to the compile. */
		FNiagaraVariableBase Target;

		/**
		 * Bytes laid out as the target type's struct, or a data interface of the target's class, which is copied. Unset takes the default the
		 * stack's add menu gives the target. Object values are not supported.
		 */
		FNiagaraVariant Value;
	};

	/** How AddSetParametersModule places a module, beyond its stack, entries and index. */
	struct FAddSetParametersModuleOptions
	{
		/** Has the system recompile; an editor that compiles on its own setting, as the stack does, passes false. */
		bool bRequestCompile = true;

		/** As FAddModuleOptions::CallName; empty names it as the add menu does. */
		FString CallName;

		/** As FAddModuleOptions::NodeId. */
		FGuid NodeId;

		/** As FAddModuleOptions::InitializeInputs; data interface values are applied after it, so a reset does not replace them. */
		TFunction<void(UNiagaraNodeFunctionCall&)> InitializeInputs;
	};

	/**
	 * Whether AddSetParametersModule would add a module writing Entries to the stack at Index, and if not, why: each target needs a namespaced
	 * name no other entry has and a concrete type, a value must be of its target's type and one the module can hold, and Index must be in
	 * [0, the stack's module count] or INDEX_NONE. No entries is allowed, as the add menu makes an empty module to fill in. A valid NodeId must not be one the stack's graph already has.
	 */
	bool CanAddSetParametersModule(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, TConstArrayView<FSetParametersEntry> Entries, int32 Index, FText& OutReason, const FGuid& NodeId = FGuid());

	/**
	 * Adds a Set Parameters module writing Entries to the stack at Index in module order, INDEX_NONE appending, and unless told not to, has the
	 * system recompile. Broadcasts OnModuleAdded. Null, with nothing changed, when CanAddSetParametersModule refuses it. The returned node
	 * belongs to the stack's graph and is gone once the module is removed, undo included.
	 */
	UNiagaraNodeAssignment* AddSetParametersModule(UNiagaraSystem& System, const FNiagaraEmitterHandle& EmitterHandle, ENiagaraScriptUsage Usage, FGuid UsageId, TConstArrayView<FSetParametersEntry> Entries, int32 Index, const FAddSetParametersModuleOptions& Options = FAddSetParametersModuleOptions(), bool bShouldTransact = true);

	/** How AddSetParametersEntry adds an entry, beyond its module and entry. */
	struct FAddSetParametersEntryOptions
	{
		/** Has the system recompile; an editor that compiles on its own setting, as the stack does, passes false. */
		bool bRequestCompile = true;

		/** As FAddModuleOptions::InitializeInputs, for the new entry's input only, which the module reads by the target's name; a data interface value is applied after it. */
		TFunction<void(UNiagaraNodeAssignment&, FName)> InitializeInput;
	};

	/**
	 * Whether AddSetParametersEntry would have Module, one of System's Set Parameters modules, also write Entry, and if not, why: Module must be in a stack of System and not write
	 * the target already, and the entry must be one CanAddSetParametersModule accepts.
	 */
	bool CanAddSetParametersEntry(UNiagaraSystem& System, const UNiagaraNodeAssignment& Module, const FSetParametersEntry& Entry, FText& OutReason);

	/** Has Module also write Entry, after its other entries, and unless told not to, has the system recompile. False, with nothing changed, when CanAddSetParametersEntry refuses it. */
	bool AddSetParametersEntry(UNiagaraSystem& System, UNiagaraNodeAssignment& Module, const FSetParametersEntry& Entry, const FAddSetParametersEntryOptions& Options = FAddSetParametersEntryOptions(), bool bShouldTransact = true);

	/** Whether RemoveSetParametersEntry would remove Target from Module, and if not, why: Module must be in a stack of System and write Target, by name and type. */
	bool CanRemoveSetParametersEntry(UNiagaraSystem& System, const UNiagaraNodeAssignment& Module, const FNiagaraVariableBase& Target, FText& OutReason);

	/**
	 * Stops Module writing Target, removing its input's value with it, and when nothing else writes Target clears what read it, as RemoveUnreferencedParameterUsers does; OutClearedUsers
	 * says whether that cleared any. Running instances are reset. False, with nothing changed, when CanRemoveSetParametersEntry refuses it. Removing the last entry leaves an empty module.
	 */
	bool RemoveSetParametersEntry(UNiagaraSystem& System, UNiagaraNodeAssignment& Module, const FNiagaraVariableBase& Target, bool bShouldTransact = true, bool* OutClearedUsers = nullptr);
}
