// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PoseHistoryChooserParameter.h"
#include "UAFAssetInstance.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/FortniteMainBranchObjectVersion.h"

namespace 
{

template <typename ValueType>
EPropertyBagResult GetVariableValue(const FUAFAssetInstance* Instance, const FAnimNextVariableReference& Variable, ValueType& OutValue)
{
	while(Instance)
	{
		if (Instance->GetVariable(Variable, OutValue) == EPropertyBagResult::Success)
		{
			return EPropertyBagResult::Success;
		}
	
		Instance = Instance->GetHost();
	}

	return EPropertyBagResult::PropertyNotFound;
}
	
	
// Helper function to find the first data interface instance in the context 
FUAFAssetInstance* GetFirstUAFAssetInstance(FChooserEvaluationContext& Context)
{
	for(const FStructView& Param : Context.Params)
	{
		if(Param.GetScriptStruct()->IsChildOf(FUAFAssetInstance::StaticStruct()))
		{
			return Param.GetPtr<FUAFAssetInstance>();
		}
	}

	return nullptr;
}


}

bool FPoseHistoryAnimProperty::GetValue(FChooserEvaluationContext& Context, FPoseHistoryReference& OutResult) const
{
	if(FUAFAssetInstance* Instance = GetFirstUAFAssetInstance(Context))
	{
		return GetVariableValue(Instance, Variable, OutResult) == EPropertyBagResult::Success;
	}
	return false;
}

bool FPoseHistoryAnimProperty::GetValue(FChooserEvaluationContext& Context, FPoseSearchHistory& OutResult) const
{
	if(FUAFAssetInstance* Instance = GetFirstUAFAssetInstance(Context))
	{
		return GetVariableValue(Instance, Variable, OutResult) == EPropertyBagResult::Success;
	}
	return false;
}

void FPoseHistoryAnimProperty::GetDisplayName(FText& OutName) const
{
	if (Variable.IsNone())
	{
		OutName = FText::GetEmpty();
		return;
	}

	// Variable names are qualified by their scope.
	// The column header shows only the leaf, as the other UAF chooser parameters do.
	FString DisplayName = Variable.GetName().ToString();
	int32 Index = INDEX_NONE;
	if (DisplayName.FindLastChar(TEXT(':'), Index))
	{
		DisplayName.RightChopInline(Index + 1);
	}
	OutName = FText::FromString(MoveTemp(DisplayName));
}

void FPoseHistoryAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	const UObject* VariableOwner = Variable.IsNone() ? nullptr : Variable.GetObject().Get();
	OutName = VariableOwner ? FText::FromString(VariableOwner->GetName()) : FText::GetEmpty();
}

FString FPoseHistoryAnimProperty::GetDebugName() const
{
	// Chooser traces match values to columns by debug name.
	// The parameter type keeps the debug name distinct from other parameter types bound to a same-named variable.
	return FString::Printf(TEXT("%s:%s"), *FPoseHistoryAnimProperty::StaticStruct()->GetName(), *Variable.GetName().ToString());
}

#if WITH_EDITORONLY_DATA
bool FPoseHistoryAnimProperty::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	return false;
}

void FPoseHistoryAnimProperty::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading() && Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::AnimNextVariableReferences)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Variable = FAnimNextVariableReference(VariableName_DEPRECATED);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
}
#endif