// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraAssetOperationsTestUtilities.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeInput.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace NiagaraAssetOperationsTests
{

UNiagaraNodeAssignment* AddAssignment(UNiagaraNodeOutput& Output, FName Name)
{
	return FNiagaraStackGraphUtilities::AddParameterModuleToStack({FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), Name)}, Output, INDEX_NONE, {TEXT("0.0")});
}

UNiagaraNodeInput* AddCurveInput(UNiagaraNodeFunctionCall& Module, FName Name)
{
	const FNiagaraParameterHandle Handle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle::CreateModuleParameterHandle(Name), &Module);
	UEdGraphPin& Pin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(Module, Handle, FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), FGuid(), FGuid());
	UNiagaraDataInterface* DataInterface = nullptr;
	FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(Pin, UNiagaraDataInterfaceCurve::StaticClass(), Name.ToString(), DataInterface);
	return CastChecked<UNiagaraNodeInput>(DataInterface->GetOuter());
}

}

#endif
