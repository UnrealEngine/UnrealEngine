// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Delegates/Delegate.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class FText;
class UObject;
class UNiagaraNode;
class UNiagaraNodeFunctionCall;
class UNiagaraNodeOutput;
class UNiagaraScript;
class UNiagaraSystem;
enum class ENiagaraScriptUsage : uint8;
struct FNiagaraVariable;
struct FVersionedNiagaraEmitter;

namespace UE::Niagara::AssetOperations
{
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnModuleEnabledChanged, UNiagaraNodeFunctionCall&);
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnModuleRemoved, UNiagaraSystem&, UNiagaraNodeFunctionCall&, const TArray<UObject*>&);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnModuleAdded, UNiagaraSystem&, UNiagaraNodeFunctionCall&);
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnParameterUsersRemoved, UNiagaraSystem&, FGuid, const TArray<FNiagaraVariable>&);

	/** Broadcasts after applying the enabled state, including repeated values, within the operation's transaction scope. */
	FOnModuleEnabledChanged& OnModuleEnabledChanged();

	/** Broadcasts after removal and layout, within the transaction scope. The payload contains removed parameter DIs. */
	FOnModuleRemoved& OnModuleRemoved();

	/** Broadcasts after AddModule placed the module and laid out its graph, within the transaction scope. */
	FOnModuleAdded& OnModuleAdded();

	/** Broadcasts within the transaction scope with the emitter handle id given to RemoveUnreferencedParameterUsers and the parameters it cleared. */
	FOnParameterUsersRemoved& OnParameterUsersRemoved();

	/** BaseEmitter is selected by the caller; an empty context treats modules as non-inherited. */
	bool CanMoveAndDeleteModule(const UNiagaraNodeFunctionCall& ModuleNode, const UNiagaraNodeOutput& OutputNode,
		FVersionedNiagaraEmitter BaseEmitter);

	void SetModuleEnabled(UNiagaraNodeFunctionCall& ModuleNode, bool bEnabled, bool bShouldTransact = true);

	/**
	 * Requires a valid stack in OwningSystem. Removing a Set Parameters module also clears what read its targets downstream, as
	 * RemoveUnreferencedParameterUsers does, and running instances are reset. Successful removal publishes OnModuleRemoved.
	 */
	bool RemoveModule(UNiagaraSystem& OwningSystem, FGuid OwningEmitterId, UNiagaraNodeFunctionCall& ModuleNode, bool bShouldTransact = true);

	/**
	 * For each parameter no graph references any more, clears what reads it outside the graphs: renderer and simulation stage bindings and, for a
	 * User parameter, data interface user parameter bindings and the exposed parameter. Emitter and Particles parameters are looked up in the
	 * EmitterHandleId emitter's graph and cleared from that emitter; User and System parameters in the system's and every emitter's graph and
	 * cleared from all of them; other namespaces are left alone. StackContext parameters, as a Set Parameters module in a simulation stage writes
	 * them, are read in StackContextNamespace, the namespace of the stage they run in. Publishes OnParameterUsersRemoved and returns true when
	 * it clears any.
	 */
	bool RemoveUnreferencedParameterUsers(UNiagaraSystem& System, FGuid EmitterHandleId, TConstArrayView<FNiagaraVariable> Parameters, TOptional<FName> StackContextNamespace = TOptional<FName>(), bool bShouldTransact = true);

	/**
	 * The output node of one of the system's stacks: a system stack with an invalid EmitterHandleId, else that emitter's, with UsageId telling
	 * event handler and simulation stage stacks apart. Null when there is no such stack, as for a lightweight emitter.
	 */
	UNiagaraNodeOutput* FindStackOutputNode(UNiagaraSystem& System, FGuid EmitterHandleId, ENiagaraScriptUsage Usage, FGuid UsageId);

	/** The emitter whose stacks hold Node, an invalid id for the system's own stacks. False for a node in no stack of the system. */
	bool FindStackEmitterHandleId(const UNiagaraSystem& System, const UNiagaraNode& Node, FGuid& OutEmitterHandleId);

	/** How AddModule places a module, beyond its stack and index. */
	struct FAddModuleOptions
	{
		/** The script version to call; invalid selects the exposed version, as the stack's add menu does. */
		FGuid Version;

		/**
		 * Moves the module to the nearest index that satisfies its dependencies, as the add menu does when appending. Needs the system open in an
		 * editor, whose view of the system lists the stack's modules for FNiagaraStackGraphUtilities::DependencyUtilities::FindBestIndexForModuleInStack: debt niagara-engine-6neh.
		 */
		bool bFixupIndexForDependencies = false;

		/** Has the system recompile; an editor that compiles on its own setting, as the stack does, passes false. */
		bool bRequestCompile = true;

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
	 * module count] or INDEX_NONE.
	 */
	bool CanAddModule(UNiagaraSystem& System, FGuid EmitterHandleId, ENiagaraScriptUsage Usage, FGuid UsageId, const UNiagaraScript& ModuleScript, int32 Index, FText& OutReason, const FGuid& Version = FGuid());

	/**
	 * Adds a call to ModuleScript to the stack at Index in module order, INDEX_NONE appending, and unless told not to, has the system recompile. Broadcasts
	 * OnModuleAdded. Null, with nothing changed, when CanAddModule refuses it. Without Options.InitializeInputs the module's inputs are left as
	 * its graph gives them, which for some scripts is not what the stack's add menu makes. The returned node belongs to the stack's graph and is
	 * gone once the module is removed, undo included.
	 */
	UNiagaraNodeFunctionCall* AddModule(UNiagaraSystem& System, FGuid EmitterHandleId, ENiagaraScriptUsage Usage, FGuid UsageId, UNiagaraScript& ModuleScript, int32 Index, const FAddModuleOptions& Options = FAddModuleOptions(), bool bShouldTransact = true);
}
