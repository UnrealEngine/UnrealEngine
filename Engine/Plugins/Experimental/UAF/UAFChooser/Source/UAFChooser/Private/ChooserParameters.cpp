// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChooserParameters.h"
#include "ChooserParameterUtils.h"
#include "AnimNextRigVMAsset.h"
#include "ProxyTable.h"
#include "UAFAssetInstance.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "Variables/UAFVariableScope.h"

#define LOCTEXT_NAMESPACE "UAFChooserParameters"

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
EPropertyBagResult SetVariableValue(const FUAFAssetInstance* Instance, const FAnimNextVariableReference& Variable, const ValueType& Value)
{
	return Instance->SetVariable(Variable, Value);
}

// Variable names are stored qualified by their containing scope; the chooser table column
// header only has room for the leaf.
void GetVariableDisplayName(const FAnimNextVariableReference& Variable, FText& OutName)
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

void GetVariableContainerName(const FAnimNextVariableReference& Variable, FText& OutName)
{
	OutName = FText::FromString(Variable.GetObject().GetName());
}

void AddVariableSearchName(const FAnimNextVariableReference& Variable, FStringBuilderBase& Builder)
{
	Builder.Append(Variable.GetName().ToString());
	Builder.Append(";");
}

// Write only parameters can only ever resolve for variables UAF itself owns: Input scope
// storage is written from outside UAF and is read only from within it.  Parameters which
// only read are fine either way and should not use this.
bool HasInputScopeError(const FAnimNextVariableReference& Variable, FText& OutMessage)
{
	if (const UUAFRigVMAsset* Asset = Cast<UUAFRigVMAsset>(Variable.GetObject()))
	{
		if (Asset->GetVariableScope(Variable.GetName()) == EUAFVariableScope::Input)
		{
			OutMessage = LOCTEXT("InputScopeVariableError", "Input scope variables can not be accessed from inside UAF.  Bind an Internal scope variable instead.");
			return true;
		}
	}

	return false;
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
	UE::UAF::Private::GetVariableDisplayName(Variable, OutName);
}

void FBoolAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	UE::UAF::Private::GetVariableContainerName(Variable, OutName);
}

void FBoolAnimProperty::AddSearchNames(FStringBuilderBase& Builder) const
{
	UE::UAF::Private::AddVariableSearchName(Variable, Builder);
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
	UE::UAF::Private::GetVariableDisplayName(Variable, OutName);
}

void FFloatAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	UE::UAF::Private::GetVariableContainerName(Variable, OutName);
}

void FFloatAnimProperty::AddSearchNames(FStringBuilderBase& Builder) const
{
	UE::UAF::Private::AddVariableSearchName(Variable, Builder);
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
	UE::UAF::Private::GetVariableDisplayName(Variable, OutName);
}

void FEnumAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	UE::UAF::Private::GetVariableContainerName(Variable, OutName);
}

void FEnumAnimProperty::AddSearchNames(FStringBuilderBase& Builder) const
{
	UE::UAF::Private::AddVariableSearchName(Variable, Builder);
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
	UE::UAF::Private::GetVariableDisplayName(Variable, OutName);
}

void FNameAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	UE::UAF::Private::GetVariableContainerName(Variable, OutName);
}

void FNameAnimProperty::AddSearchNames(FStringBuilderBase& Builder) const
{
	UE::UAF::Private::AddVariableSearchName(Variable, Builder);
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
	UE::UAF::Private::GetVariableDisplayName(Variable, OutName);
}

void FObjectAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	UE::UAF::Private::GetVariableContainerName(Variable, OutName);
}

void FObjectAnimProperty::AddSearchNames(FStringBuilderBase& Builder) const
{
	UE::UAF::Private::AddVariableSearchName(Variable, Builder);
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
	UE::UAF::Private::GetVariableDisplayName(Variable, OutName);
}

void FRandomizeAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	UE::UAF::Private::GetVariableContainerName(Variable, OutName);
}

void FRandomizeAnimProperty::AddSearchNames(FStringBuilderBase& Builder) const
{
	UE::UAF::Private::AddVariableSearchName(Variable, Builder);
}

bool FStructAnimProperty::SetValue(FChooserEvaluationContext& Context, const FInstancedStruct& InValue) const
{
	const UScriptStruct* ScriptStruct = InValue.GetScriptStruct();
	if (ScriptStruct == nullptr)
	{
		return false;
	}

	if (FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
	{
		bool bWritten = false;

		// Copying through the raw property keeps this to an exact type match.  Handing the
		// payload to SetVariable instead would let a struct which is merely a base of the
		// variable's type through, and copy only that base slice over the variable, leaving
		// the remainder of it stale.
		EPropertyBagResult Result = Instance->AccessVariableProperty(Variable,
			[ScriptStruct, &InValue, &bWritten](const FProperty* Property, TArrayView<uint8> Data)
			{
				const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
				if (StructProperty != nullptr && StructProperty->Struct.Get() == ScriptStruct)
				{
					ScriptStruct->CopyScriptStruct(Data.GetData(), InValue.GetMemory());
					bWritten = true;
				}
			});

		return Result == EPropertyBagResult::Success && bWritten;
	}
	return false;
}

void FStructAnimProperty::GetDisplayName(FText& OutName) const
{
	UE::UAF::Private::GetVariableDisplayName(Variable, OutName);
}

void FStructAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	UE::UAF::Private::GetVariableContainerName(Variable, OutName);
}

void FStructAnimProperty::AddSearchNames(FStringBuilderBase& Builder) const
{
	UE::UAF::Private::AddVariableSearchName(Variable, Builder);
}

bool FStructAnimProperty::HasCompileErrors(FText& OutMessage) const
{
	if (UE::UAF::Private::HasInputScopeError(Variable, OutMessage))
	{
		return true;
	}

#if WITH_EDITOR
	// Without a resolvable struct type the owning column has no type for its row values, and
	// would silently write nothing.
	if (!Variable.IsNone() && GetStructType() == nullptr)
	{
		OutMessage = LOCTEXT("UnresolvedStructTypeError", "Could not resolve the struct type of the bound variable.");
		return true;
	}
#endif

	return false;
}

#if WITH_EDITOR
UScriptStruct* FStructAnimProperty::GetStructType() const
{
	if (const FStructProperty* StructProperty = CastField<FStructProperty>(Variable.ResolveProperty()))
	{
		return StructProperty->Struct;
	}

	return nullptr;
}
#endif

bool FProxyTableAnimProperty::GetValue(FChooserEvaluationContext& Context, const UProxyTable*& OutResult) const
{
	if (FUAFAssetInstance* Instance = UE::UAF::Private::GetFirstUAFAssetInstance(Context))
	{
		UObject* Result = nullptr;
		if (UE::UAF::Private::GetVariableValue(Instance, Variable, Result) == EPropertyBagResult::Success)
		{
			OutResult = Cast<UProxyTable>(Result);
			return true;
		}
	}
	return false;
}

void FProxyTableAnimProperty::GetDisplayName(FText& OutName) const
{
	UE::UAF::Private::GetVariableDisplayName(Variable, OutName);
}

void FProxyTableAnimProperty::GetContainerName(IHasContextClass* Owner, FText& OutName) const
{
	UE::UAF::Private::GetVariableContainerName(Variable, OutName);
}

void FProxyTableAnimProperty::AddSearchNames(FStringBuilderBase& Builder) const
{
	UE::UAF::Private::AddVariableSearchName(Variable, Builder);
}

#undef LOCTEXT_NAMESPACE
