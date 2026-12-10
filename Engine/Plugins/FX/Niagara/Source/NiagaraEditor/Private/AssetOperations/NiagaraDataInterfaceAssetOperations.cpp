// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetOperations/NiagaraDataInterfaceAssetOperations.h"

#include "EdGraph/EdGraphPin.h"
#include "NiagaraDataInterface.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptRuntimeData.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"
#include "NiagaraUserRedirectionParameterStore.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace UE::Niagara::AssetOperations
{

void PropagateDataObjectChange(UNiagaraSystem& System, TConstArrayView<UNiagaraDataInterface*> DataInterfaces)
{
	if (DataInterfaces.IsEmpty())
	{
		return;
	}
	for (UNiagaraDataInterface* DataInterface : DataInterfaces)
	{
		if (UNiagaraDataInterface* Compiled = FNiagaraEditorUtilities::GetResolvedRuntimeInstanceForEditorDataInterfaceInstance(System, *DataInterface))
		{
			Compiled->Modify(false);
			DataInterface->CopyTo(Compiled);
		}
		else if (System.GetExposedParameters().FindVariableFromDataInterface(DataInterface) != nullptr)
		{
			System.GetExposedParameters().OnInterfaceChange();
		}
	}
	System.OnCompiledDataInterfaceChanged();
}

void PropagateObjectAssetChange(UNiagaraSystem& System, UNiagaraNode& OwningNode, FName VariableReadName, UObject* NewValue)
{
	const FNiagaraEmitterHandle* EmitterHandle;
	TArray<const UNiagaraScript*> CompiledScripts;
	FNiagaraStackGraphUtilities::GetEmitterHandleAndCompiledScriptsForStackNode(System, OwningNode, EmitterHandle, CompiledScripts);
	if (ensureMsgf(CompiledScripts.Num() > 0, TEXT("Could not find compiled scripts for UObject input node.")))
	{
		FNameBuilder EmitterNamespace;
		if (EmitterHandle != nullptr)
		{
			EmitterHandle->GetName().ToString(EmitterNamespace);
			EmitterNamespace.AppendChar('.');
		}

		for (const UNiagaraScript* CompiledScript : CompiledScripts)
		{
			for (const FNiagaraScriptUObjectCompileInfo& CompileInfo : CompiledScript->GetCachedDefaultUObjects())
			{
				if (CompileInfo.Variable.GetName() != VariableReadName)
				{
					continue;
				}

				// Two copies of one parent emitter share the node's Set name, so only the info writing to this emitter's namespace is its own.
				if (EmitterHandle != nullptr)
				{
					const bool bIsThisEmitter = CompileInfo.RegisteredParameterMapWrites.ContainsByPredicate([&EmitterNamespace](FName WriteName)
					{
						FNameBuilder WriteNameBuilder;
						WriteName.ToString(WriteNameBuilder);
						return WriteNameBuilder.ToView().StartsWith(EmitterNamespace.ToView());
					});
					if (!bIsThisEmitter)
					{
						continue;
					}
				}

				const_cast<FNiagaraScriptUObjectCompileInfo&>(CompileInfo).Object = NewValue;

				const FNiagaraScriptRuntimeData* ScriptRuntimeData = System.GetScriptRuntimeData(EmitterHandle, *CompiledScript).Get();
				if (ScriptRuntimeData == nullptr)
				{
					continue;
				}

				for (const FNiagaraResolvedUObjectInfo& ResolvedInfo : ScriptRuntimeData->GetResolvedUObjects())
				{
					if (CompileInfo.RegisteredParameterMapWrites.Contains(ResolvedInfo.ResolvedVariable.GetName()))
					{
						const_cast<FNiagaraResolvedUObjectInfo&>(ResolvedInfo).Object = NewValue;
					}
				}
			}
		}
	}

	System.OnCompiledUObjectChanged();
}

void PropagateObjectInputChange(UNiagaraSystem& System, UNiagaraNodeFunctionCall& FunctionCall, const FNiagaraVariableBase& Input)
{
	const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), &FunctionCall);
	const UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(FunctionCall, AliasedHandle);
	UEdGraphNode* LinkedNode = OverridePin != nullptr && OverridePin->LinkedTo.Num() == 1 && OverridePin->LinkedTo[0] != nullptr ? OverridePin->LinkedTo[0]->GetOwningNodeUnchecked() : nullptr;
	UNiagaraNodeInput* InputNode = Cast<UNiagaraNodeInput>(LinkedNode);
	if (InputNode != nullptr && InputNode->GetDataInterface() == nullptr)
	{
		PropagateObjectAssetChange(System, *InputNode, InputNode->Input.GetName(), InputNode->GetObjectAsset());
	}
}

} // namespace UE::Niagara::AssetOperations
