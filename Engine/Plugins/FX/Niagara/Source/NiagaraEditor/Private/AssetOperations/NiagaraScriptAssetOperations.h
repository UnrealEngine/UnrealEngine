// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Misc/Optional.h"

class UNiagaraDataInterface;
class UNiagaraGraph;
class UNiagaraNodeFunctionCall;
struct FConstStructView;
struct FNiagaraVariableBase;
struct FNiagaraVariableMetaData;

namespace UE::Niagara::AssetOperations
{
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnDataInterfacesRemoved, const UNiagaraGraph&, const TArray<UNiagaraDataInterface*>&);

	/** Broadcasts after recursive input removal with a non-empty list of removed DIs. */
	FOnDataInterfacesRemoved& OnDataInterfacesRemoved();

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
}
