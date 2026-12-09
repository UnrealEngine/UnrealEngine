// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"

class FText;
class UNiagaraDataInterface;
class UNiagaraGraph;
class UNiagaraNodeFunctionCall;
class UNiagaraScript;
class UObject;
struct FConstStructView;
struct FNiagaraVariableBase;
struct FNiagaraVariableMetaData;

namespace UE::Niagara::AssetOperations
{
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDataInterfacesRemoved, const UNiagaraGraph&, const TArray<UNiagaraDataInterface*>&);

	/** Broadcasts after recursive input removal with a non-empty list of removed DIs. */
	FOnDataInterfacesRemoved& OnDataInterfacesRemoved();

	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnInputValueChanged, const UNiagaraNodeFunctionCall&, const FNiagaraVariableBase&);

	/** Broadcasts after SetLocalInputValue, SetObjectInputValue or ResetInput changed a stack input's value, within the transaction scope. */
	FOnInputValueChanged& OnInputValueChanged();

	/**
	 * The metadata of a system/emitter stack input. An input of a Set Parameters module has none of its own, so it takes the engine constant's
	 * or that of the parameter definition its system subscribes to, or its emitter when the emitter is edited as an asset. Any other input takes
	 * it from the called script. Unset when there is none.
	 */
	TOptional<FNiagaraVariableMetaData> GetInputMetaData(const UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input);

	/**
	 * Sets a local value on a system/emitter stack input, replacing its current source and relayouting structural changes. Compilation is caller
	 * controlled. False, with nothing changed, when the called script has no input of that name and type under the call's current static switches,
	 * when Value is not of the input type's struct, or when the input cannot hold a local value.
	 */
	bool SetLocalInputValue(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, FConstStructView Value, bool bShouldTransact = true);

	/**
	 * Assigns Object, or none when null, to a system/emitter stack input of an object type. The owning system's compiled scripts take it at once;
	 * compilation is caller controlled. False, with nothing
	 * changed, when the called script has no input of that name and type under the call's current static switches, when the type is a data
	 * interface or not an object type, or when Object is not of the input's class.
	 */
	bool SetObjectInputValue(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, UObject* Object, bool bShouldTransact = true);

	/** Whether a system/emitter stack input differs from the default its called script declares, so ResetInput would change it. Changes nothing. */
	bool CanResetInput(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input);

	/**
	 * Returns a system/emitter stack input to the default its called script declares: a local default is set as SetLocalInputValue sets it, an object
	 * default is assigned to the input's override, and any other default takes over once the override is removed. This is not a reset to the parent
	 * emitter's value. An object default reaches the owning system's compiled scripts at once; compilation is caller controlled. False, with
	 * nothing changed, when CanResetInput is false.
	 */
	bool ResetInput(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, bool bShouldTransact = true);

	/**
	 * Whether ResetInputToBase would change an input of a module in an inherited emitter: the module is in a stack the parent's merges into, and
	 * the input differs from the parent emitter's. False for a dynamic input's inputs and for system stacks. Changes nothing.
	 */
	bool CanResetInputToBase(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input);

	/**
	 * Returns a module input of an inherited emitter to the parent emitter's value, including any dynamic input or data interface the parent
	 * gives it, and gives every script compiled from the stack the rapid iteration parameters the reset added or removed. Compilation is caller
	 * controlled. False, with nothing changed, when CanResetInputToBase is false.
	 */
	bool ResetInputToBase(UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input, bool bShouldTransact = true);

	/** Whether EnableScriptVersioning would turn versioning on for Script: one without it. */
	bool CanEnableScriptVersioning(const UNiagaraScript& Script, FText& OutReason);

	/** Turns versioning on, exposing the script's only version, 1.0. False, with nothing changed and OutReason saying why, when CanEnableScriptVersioning refuses it. */
	bool EnableScriptVersioning(UNiagaraScript& Script, FText* OutReason = nullptr, bool bShouldTransact = true);

	/** Whether AddScriptVersion would add Major.Minor: versioning must be on, Major at least 1, and the version neither 1.0 nor one the script has. */
	bool CanAddScriptVersion(const UNiagaraScript& Script, int32 Major, int32 Minor, FText& OutReason);

	/** Adds version Major.Minor as a copy of the latest version before it, without exposing it, and returns its id. Invalid, with nothing changed and OutReason saying why, when CanAddScriptVersion refuses it. */
	FGuid AddScriptVersion(UNiagaraScript& Script, int32 Major, int32 Minor, FText* OutReason = nullptr, bool bShouldTransact = true);

	/** Whether ExposeScriptVersion would expose Version: one of the script's, other than the exposed one, with versioning on. */
	bool CanExposeScriptVersion(const UNiagaraScript& Script, const FGuid& Version, FText& OutReason);

	/** Exposes Version, the one a new call uses, and shows it in the version selector. False, with nothing changed and OutReason saying why, when CanExposeScriptVersion refuses it. */
	bool ExposeScriptVersion(UNiagaraScript& Script, const FGuid& Version, FText* OutReason = nullptr, bool bShouldTransact = true);

	/** Whether DeleteScriptVersion would delete Version: one of the script's other than 1.0 and the exposed one. */
	bool CanDeleteScriptVersion(const UNiagaraScript& Script, const FGuid& Version, FText& OutReason);

	/** Deletes Version and its data; what still calls it is left to the script's version fix-ups. False, with nothing changed and OutReason saying why, when CanDeleteScriptVersion refuses it. */
	bool DeleteScriptVersion(UNiagaraScript& Script, const FGuid& Version, FText* OutReason = nullptr, bool bShouldTransact = true);
}
