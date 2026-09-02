// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChooserParameters.h"
#include "UAFAssetInstance.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/FortniteMainBranchObjectVersion.h"

namespace UE::UAF::Private
{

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

template <typename ValueType>
EPropertyBagResult GetVariableValue(const FUAFAssetInstance* Instance, const FAnimNextVariableReference& Variable, ValueType& OutValue)
{
	return Instance->GetVariable(Variable, OutValue);
}

template <typename ValueType>
EPropertyBagResult SetVariableValue(const FUAFAssetInstance* Instance, const FAnimNextVariableReference& Variable, ValueType Value)
{
	return Instance->SetVariable(Variable, Value);
}

}

bool FBoolAnimProperty::GetValue(FChooserEvaluationContext& Context, bool& OutResult) const
{
	if(FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
	{
		return UE::UAF::Private::GetVariableValue(Instance, Variable, OutResult) == EPropertyBagResult::Success;
	}
	return false;
}

bool FBoolAnimProperty::SetValue(FChooserEvaluationContext& Context, bool InValue) const
{
	if(FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
	{
		return UE::UAF::Private::SetVariableValue(Instance, Variable, InValue) == EPropertyBagResult::Success;
	}
	return false;
}

void FBoolAnimProperty::GetDisplayName(FText& OutName) const
{
	FString DisplayName = Variable.GetName().ToString();
	int Index = -1;
	DisplayName.FindLastChar(':', Index);
	if (Index>=0)
	{
		DisplayName = DisplayName.RightChop(Index + 1);
	}
	
	OutName = FText::FromString(DisplayName);
}

void FBoolAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	OutName = FText::FromString(Variable.GetObject().GetName());
}

#if WITH_EDITORONLY_DATA
bool FBoolAnimProperty::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	return false;
}

void FBoolAnimProperty::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading() && Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::AnimNextVariableReferences)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Variable = FAnimNextVariableReference(VariableName_DEPRECATED);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
}
#endif

bool FFloatAnimProperty::GetValue(FChooserEvaluationContext& Context, double& OutResult) const
{
	if(FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
	{
		return UE::UAF::Private::GetVariableValue(Instance, Variable, OutResult) == EPropertyBagResult::Success;
	}
	return false;
}

bool FFloatAnimProperty::SetValue(FChooserEvaluationContext& Context, double InValue) const
{
	if(FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
 	{
		return UE::UAF::Private::SetVariableValue(Instance, Variable, InValue) == EPropertyBagResult::Success;
 	}
 	return false;
}

void FFloatAnimProperty::GetDisplayName(FText& OutName) const
{
	FString DisplayName = Variable.GetName().ToString();
	int Index = -1;
	DisplayName.FindLastChar(':', Index);
	if (Index>=0)
	{
		DisplayName = DisplayName.RightChop(Index + 1);
	}
	
	OutName = FText::FromString(DisplayName);
}

void FFloatAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	OutName = FText::FromString(Variable.GetObject().GetName());
}

#if WITH_EDITORONLY_DATA
bool FFloatAnimProperty::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	return false;
}

void FFloatAnimProperty::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading() && Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::AnimNextVariableReferences)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Variable = FAnimNextVariableReference(VariableName_DEPRECATED);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
}
#endif

bool FEnumAnimProperty::GetValue(FChooserEvaluationContext& Context, uint8& OutResult) const
{
	if(FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
	{
		return UE::UAF::Private::GetVariableValue(Instance, Variable, OutResult) == EPropertyBagResult::Success;
	}
	return false;
}

bool FEnumAnimProperty::SetValue(FChooserEvaluationContext& Context, uint8 InValue) const
{
	if(FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
	{
		return UE::UAF::Private::SetVariableValue(Instance, Variable, InValue) == EPropertyBagResult::Success;
	}
	return false;
}

void FEnumAnimProperty::GetDisplayName(FText& OutName) const
{
	FString DisplayName = Variable.GetName().ToString();
	int Index = -1;
	DisplayName.FindLastChar(':', Index);
	if (Index>=0)
	{
		DisplayName = DisplayName.RightChop(Index + 1);
	}
	
	OutName = FText::FromString(DisplayName);
}

void FEnumAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	OutName = FText::FromString(Variable.GetObject().GetName());
}

#if WITH_EDITORONLY_DATA
bool FEnumAnimProperty::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	return false;
}

void FEnumAnimProperty::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading() && Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::AnimNextVariableReferences)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Variable = FAnimNextVariableReference(VariableName_DEPRECATED);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
}
#endif


bool FNameAnimProperty::GetValue(FChooserEvaluationContext& Context, FName& OutResult) const
{
	if(FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
	{
		return UE::UAF::Private::GetVariableValue(Instance, Variable, OutResult) == EPropertyBagResult::Success;
	}
	return false;
}

bool FNameAnimProperty::SetValue(FChooserEvaluationContext& Context, const FName& InValue) const
{
	if(FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
 	{
		return UE::UAF::Private::SetVariableValue(Instance, Variable, InValue) == EPropertyBagResult::Success;
 	}
 	return false;
}

void FNameAnimProperty::GetDisplayName(FText& OutName) const
{
	FString DisplayName = Variable.GetName().ToString();
	int Index = -1;
	DisplayName.FindLastChar(':', Index);
	if (Index>=0)
	{
		DisplayName = DisplayName.RightChop(Index + 1);
	}
	
	OutName = FText::FromString(DisplayName);
}

void FNameAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	OutName = FText::FromString(Variable.GetObject().GetName());
}

bool FObjectAnimProperty::GetValue(FChooserEvaluationContext& Context, FSoftObjectPath& OutResult) const
{
	if(FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
	{
		UObject* Result = nullptr;
		if (UE::UAF::Private::GetVariableValue(Instance, Variable, Result) == EPropertyBagResult::Success)
		{
			if (Result)
			{
				// todo: support reading soft object reference variables
				OutResult = Result;
			}
			return true;
		}
	}
	return false;
}

bool FObjectAnimProperty::GetValue(FChooserEvaluationContext& Context, UObject*& OutResult) const
{
	if(FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
	{
		return UE::UAF::Private::GetVariableValue(Instance, Variable, OutResult) == EPropertyBagResult::Success;
	}
	return false;
}

bool FObjectAnimProperty::SetValue(FChooserEvaluationContext& Context, const FSoftObjectPath& InValue) const
{
	if(FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
	{
		// todo: support writing to a Soft Object Ptr property without loading the asset
		UObject* Value = InValue.ResolveObject();
		return UE::UAF::Private::SetVariableValue(Instance, Variable, Value) == EPropertyBagResult::Success;
	}
	return false;
}

bool FObjectAnimProperty::SetValue(FChooserEvaluationContext& Context, UObject* InValue) const
{
	if(FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
	{
		return UE::UAF::Private::SetVariableValue(Instance, Variable, InValue) == EPropertyBagResult::Success;
	}
	return false;
}

void FObjectAnimProperty::GetDisplayName(FText& OutName) const
{
	FString DisplayName = Variable.GetName().ToString();
	int Index = -1;
	DisplayName.FindLastChar(':', Index);
	if (Index>=0)
	{
		DisplayName = DisplayName.RightChop(Index + 1);
	}
	
	OutName = FText::FromString(DisplayName);
}

void FObjectAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	OutName = FText::FromString(Variable.GetObject().GetName());
}

#if WITH_EDITOR
UClass* FObjectAnimProperty::GetAllowedClass() const
{
	if (Variable.IsValid())
	{
		if (const UUAFSharedVariables* Asset = Cast<UUAFSharedVariables>(Variable.GetObject()))
		{
			if (const FPropertyBagPropertyDesc* Desc = Asset->FindVariableDescByName(Variable.GetName()))
			{
				if (const UClass* VariableClass = Cast<UClass>(Desc->ValueTypeObject))
				{
					return const_cast<UClass*>(VariableClass);
				}
			}

		}
	}
	
	return FChooserParameterObjectBase::GetAllowedClass();
}
#endif

bool FRandomizeAnimProperty::GetValue(FChooserEvaluationContext& Context, FChooserRandomizationContext*& OutResult) const
{
	if (FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
	{
		EPropertyBagResult Result = Instance->AccessVariable<FChooserRandomizationContext>(Variable, [&OutResult](FChooserRandomizationContext& Variable) { OutResult = &Variable; });
		return Result == EPropertyBagResult::Success;
	}
	return false;
}

void FRandomizeAnimProperty::GetDisplayName(FText& OutName) const
{
	FString DisplayName = Variable.GetName().ToString();
	int Index = -1;
	DisplayName.FindLastChar(':', Index);
	if (Index >= 0)
	{
			DisplayName = DisplayName.RightChop(Index + 1);
	}
	OutName = FText::FromString(DisplayName);
}

void FRandomizeAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{

	OutName = FText::FromString(Variable.GetObject().GetName());
}
