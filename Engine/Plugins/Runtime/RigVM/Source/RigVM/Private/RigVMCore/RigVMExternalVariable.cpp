// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigVMCore/RigVMExternalVariable.h"
#include "RigVMCore/RigVMRegistry.h"

#if WITH_EDITOR

#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"

FRigVMExternalVariable RigVMTypeUtils::ExternalVariableFromBPVariableDescription(
	const FBPVariableDescription& InVariableDescription)
{
	const bool bIsPublic = !((InVariableDescription.PropertyFlags & CPF_DisableEditOnInstance) == CPF_DisableEditOnInstance);
	const bool bIsReadOnly = ((InVariableDescription.PropertyFlags & CPF_BlueprintReadOnly) == CPF_BlueprintReadOnly);
	return ExternalVariableFromPinType(InVariableDescription.VarName, InVariableDescription.VarType, bIsPublic, bIsReadOnly);
}

FRigVMExternalVariable RigVMTypeUtils::ExternalVariableFromBPVariableDescription(const FBPVariableDescription& InVariableDescription, void* Container)
{
	const bool bIsPublic = !((InVariableDescription.PropertyFlags & CPF_DisableEditOnInstance) == CPF_DisableEditOnInstance);
	const bool bIsReadOnly = ((InVariableDescription.PropertyFlags & CPF_BlueprintReadOnly) == CPF_BlueprintReadOnly);
	
	FRigVMExternalVariable ExternalVariable = ExternalVariableFromPinType(InVariableDescription.VarName, InVariableDescription.VarType, bIsPublic, bIsReadOnly);
	
	if (Container != nullptr && ExternalVariable.Property != nullptr)
	{
		ExternalVariable.Memory = (uint8*)ExternalVariable.Property->ContainerPtrToValuePtr<uint8>(Container);
	}

	return ExternalVariable;
}

FRigVMExternalVariable RigVMTypeUtils::ExternalVariableFromPinType(const FName& InName, const FEdGraphPinType& InPinType, bool bInPublic, bool bInReadonly)
{
	FRigVMExternalVariable ExternalVariable;
	ExternalVariable.Name = InName;
	ExternalVariable.bIsPublic = bInPublic;
	ExternalVariable.bIsReadOnly = bInReadonly;

	if (InPinType.ContainerType == EPinContainerType::None)
	{
		ExternalVariable.bIsArray = false;
	}
	else if (InPinType.ContainerType == EPinContainerType::Array)
	{
		ExternalVariable.bIsArray = true;
	}
	else
	{
		return FRigVMExternalVariable();
	}

	if (InPinType.PinCategory == UEdGraphSchema_K2::PC_Boolean)
	{
		ExternalVariable.TypeName = TypeName::Bool;
		ExternalVariable.Size = sizeof(bool);
	}
	else if (InPinType.PinCategory == UEdGraphSchema_K2::PC_Int)
	{
		ExternalVariable.TypeName = TypeName::Int32;
		ExternalVariable.Size = sizeof(int32);
	}
	else if (InPinType.PinCategory == UEdGraphSchema_K2::PC_Enum ||
		InPinType.PinCategory == UEdGraphSchema_K2::PC_Byte)
	{
		if (UEnum* Enum = Cast<UEnum>(InPinType.PinSubCategoryObject))
		{
			ExternalVariable.TypeName = Enum->GetFName();
			ExternalVariable.TypeObject = Enum;
		}
		else
		{
			ExternalVariable.TypeName = TypeName::UInt8;
		}
		ExternalVariable.Size = sizeof(uint8);
	}
	else if (InPinType.PinCategory == UEdGraphSchema_K2::PC_Real)
	{
		if (InPinType.PinSubCategory == UEdGraphSchema_K2::PC_Float)
		{
			ExternalVariable.TypeName = TypeName::Float;
			ExternalVariable.Size = sizeof(float);
		}
		else if (InPinType.PinSubCategory == UEdGraphSchema_K2::PC_Double)
		{
			ExternalVariable.TypeName = TypeName::Double;
			ExternalVariable.Size = sizeof(double);
		}
		else
		{
			checkf(false, TEXT("Unexpected subcategory for PC_Real pin type."));
		}
	}
	else if (InPinType.PinCategory == UEdGraphSchema_K2::PC_Name)
	{
		ExternalVariable.TypeName = TypeName::FName;
		ExternalVariable.Size = sizeof(FName);
	}
	else if (InPinType.PinCategory == UEdGraphSchema_K2::PC_String)
	{
		ExternalVariable.TypeName = TypeName::FString;
		ExternalVariable.Size = sizeof(FString);
	}
	else if (InPinType.PinCategory == UEdGraphSchema_K2::PC_Text)
	{
		ExternalVariable.TypeName = TypeName::FText;
		ExternalVariable.Size = sizeof(FText);
	}
	else if (InPinType.PinCategory == UEdGraphSchema_K2::PC_Struct)
	{
		if (UScriptStruct* Struct = Cast<UScriptStruct>(InPinType.PinSubCategoryObject))
		{
			ExternalVariable.TypeName = *RigVMTypeUtils::GetUniqueStructTypeName(Struct);
			ExternalVariable.TypeObject = Struct;
			ExternalVariable.Size = Struct->GetStructureSize();
		}
	}
	else if (InPinType.PinCategory == UEdGraphSchema_K2::PC_Object)
	{
		if (UClass* Class = Cast<UClass>(InPinType.PinSubCategoryObject))
		{
			ExternalVariable.TypeName = *(Class->GetPrefixCPP() + Class->GetName());
			ExternalVariable.TypeObject = Class;
			ExternalVariable.Size = Class->GetStructureSize();
		}
	}

	return ExternalVariable;
}

FRigVMExternalVariable RigVMTypeUtils::ExternalVariableFromCPPTypePath(const FName& InName, const FString& InCPPTypePath, bool bInPublic, bool bInReadonly)
{
	FRigVMExternalVariable Variable;
	if (InCPPTypePath.StartsWith(TEXT("TMap<")))
	{
		return Variable;
	}
	
	Variable.Name = InName;
	Variable.bIsPublic = bInPublic;
	Variable.bIsReadOnly = bInReadonly;

	FString CPPTypePath = InCPPTypePath;
	Variable.bIsArray = RigVMTypeUtils::IsArrayType(CPPTypePath);
	if (Variable.bIsArray)
	{
		CPPTypePath = BaseTypeFromArrayType(CPPTypePath);
	}

	if (CPPTypePath == TypeString::Bool)
	{
		Variable.TypeName = *CPPTypePath;
		Variable.Size = sizeof(bool);
	}
	else if (CPPTypePath == TypeString::Float)
	{
		Variable.TypeName = *CPPTypePath;
		Variable.Size = sizeof(float);
	}
	else if (CPPTypePath == TypeString::Double)
	{
		Variable.TypeName = *CPPTypePath;
		Variable.Size = sizeof(double);
	}
	else if (CPPTypePath == TypeString::Int32)
	{
		Variable.TypeName = *CPPTypePath;
		Variable.Size = sizeof(int32);
	}
	else if (CPPTypePath == TypeString::FString)
	{
		Variable.TypeName = *CPPTypePath;
		Variable.Size = sizeof(FString);
	}
	else if (CPPTypePath == TypeString::FName)
	{
		Variable.TypeName = *CPPTypePath;
		Variable.Size = sizeof(FName);
	}
	else if (CPPTypePath == TypeString::FText)
	{
		Variable.TypeName = *CPPTypePath;
		Variable.Size = sizeof(FText);
	}
	else if(UScriptStruct* ScriptStruct = RigVMTypeUtils::FindObjectFromCPPTypeObjectPath<UScriptStruct>(CPPTypePath))
	{
		Variable.TypeName = *RigVMTypeUtils::GetUniqueStructTypeName(ScriptStruct);
		Variable.TypeObject = ScriptStruct;
		Variable.Size = ScriptStruct->GetStructureSize();
	}
	else if (UEnum* Enum= RigVMTypeUtils::FindObjectFromCPPTypeObjectPath<UEnum>(CPPTypePath))
	{
		Variable.TypeName = *CPPTypeFromEnum(Enum);
		Variable.TypeObject = Enum;
		Variable.Size = static_cast<int32>(Enum->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal));
	}
	else
	{
		check(false);
	}

	return Variable;
}

FRigVMExternalVariable RigVMTypeUtils::ExternalVariableFromCPPType(const FName& InName, const FString& InCPPType, UObject* InCPPTypeObject, bool bInPublic, bool bInReadonly)
{
	FRigVMExternalVariable Variable;
	if (InCPPType.StartsWith(TEXT("TMap<")))
	{
		return Variable;
	}
	
	Variable.Name = InName;
	Variable.bIsPublic = bInPublic;
	Variable.bIsReadOnly = bInReadonly;

	FString CPPType = InCPPType;
	Variable.bIsArray = RigVMTypeUtils::IsArrayType(CPPType);
	if (Variable.bIsArray)
	{
		CPPType = BaseTypeFromArrayType(CPPType);
	}

	if (CPPType == TypeString::Bool)
	{
		Variable.TypeName = *CPPType;
		Variable.Size = sizeof(bool);
	}
	else if (CPPType == TypeString::Float)
	{
		Variable.TypeName = *CPPType;
		Variable.Size = sizeof(float);
	}
	else if (CPPType == TypeString::Double)
	{
		Variable.TypeName = *CPPType;
		Variable.Size = sizeof(double);
	}
	else if (CPPType == TypeString::Int32)
	{
		Variable.TypeName = *CPPType;
		Variable.Size = sizeof(int32);
	}
	else if (CPPType == TypeString::FString)
	{
		Variable.TypeName = *CPPType;
		Variable.Size = sizeof(FString);
	}
	else if (CPPType == TypeString::FName)
	{
		Variable.TypeName = *CPPType;
		Variable.Size = sizeof(FName);
	}
	else if (CPPType == TypeString::FText)
	{
		Variable.TypeName = *CPPType;
		Variable.Size = sizeof(FText);
	}
	else if(UScriptStruct* ScriptStruct = RigVMTypeUtils::FindObjectFromCPPTypeObjectPath<UScriptStruct>(CPPType))
	{
		Variable.TypeName = *RigVMTypeUtils::GetUniqueStructTypeName(ScriptStruct);
		Variable.TypeObject = ScriptStruct;
		Variable.Size = ScriptStruct->GetStructureSize();
	}
	else if (UEnum* Enum= RigVMTypeUtils::FindObjectFromCPPTypeObjectPath<UEnum>(CPPType))
	{
		Variable.TypeName = *CPPTypeFromEnum(Enum);
		Variable.TypeObject = Enum;
		Variable.Size = static_cast<int32>(Enum->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal));
	}
	else
	{
		Variable.TypeName = *CPPType;
		Variable.TypeObject = InCPPTypeObject;
		Variable.Size = InCPPTypeObject->StaticClass()->GetStructureSize();
	}

	return Variable;
}

#endif // WITH_EDITOR

TRigVMTypeIndex FRigVMExternalVariable::GetTypeIndex() const
{
	if(IsValid(true))
	{
		return FRigVMRegistry_RWLock::Get().GetTypeIndexFromCPPType(GetExtendedCPPType().ToString());
	}
	return INDEX_NONE;
}
RIGVM_API TArray<FRigVMExternalVariableDef> RigVMTypeUtils::GetExternalVariableDefs(const TArray<FRigVMExternalVariable>& ExternalVariables)
{
	TArray<FRigVMExternalVariableDef> VariableDefs;

	for (const FRigVMExternalVariable& Var : ExternalVariables)
	{
		VariableDefs.Add(Var);
	}

	return VariableDefs;
}

