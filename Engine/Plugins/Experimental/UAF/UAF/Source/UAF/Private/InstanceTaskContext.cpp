// Copyright Epic Games, Inc. All Rights Reserved.

#include "InstanceTaskContext.h"

#include "UAFAssetInstance.h"

namespace UE::UAF
{

FInstanceTaskContext::FInstanceTaskContext(FUAFAssetInstance& InInstance)
	: Instance(InInstance)
{
}

bool FInstanceTaskContext::AccessVariableInternal(const FAnimNextVariableReference& InVariable, const FAnimNextParamType& InType, TFunctionRef<void(TArrayView<uint8>&)> InFunction) const
{
	// Input-scope variables never resolve to container storage, and handing out a raw
	// mutable view into the shared Input storage is forbidden; run the mutator under the
	// input context lock instead. Module tasks are the host's scheduled writes (e.g.
	// component pose bindings), so writing Input storage here is sanctioned.
	if (FUAFInstanceVariableData::IsInputDomainVariable(InVariable))
	{
		return Instance.Variables.WriteInputVariable(InVariable, InType, [&InFunction](TArrayView<uint8> InData)
		{
			InFunction(InData);
		}) == EPropertyBagResult::Success;
	}

	TArrayView<uint8> Data;
	EPropertyBagResult Result = Instance.Variables.AccessVariable(InVariable, InType, Data);
	if (Result == EPropertyBagResult::Success)
	{
		InFunction(Data);
		return true;
	}
	return false;
}

bool FInstanceTaskContext::SetVariableInternal(const FAnimNextVariableReference& InVariable, const FAnimNextParamType& InType, TConstArrayView<uint8> InNewValue) const
{
	// Module tasks are the host's scheduled writes, so Input-scope targets are sanctioned
	// here; the instance-side API rejects them (Input storage is not container-backed)
	if (FUAFInstanceVariableData::IsInputDomainVariable(InVariable))
	{
		return Instance.Variables.SetInputVariable(InVariable, InType, InNewValue) == EPropertyBagResult::Success;
	}

	return Instance.Variables.SetVariable(InVariable, InType, InNewValue) == EPropertyBagResult::Success;
}

bool FInstanceTaskContext::AccessVariablesStructInternal(const UScriptStruct* InStruct, TFunctionRef<void(FStructView)> InFunction) const
{
	return Instance.Variables.AccessVariablesStructInternal(InStruct, InFunction);
}

};
 