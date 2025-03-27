// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowVariableNodes.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowInstance.h"
#include "Dataflow/DataflowNodeParameters.h"
#include "Dataflow/DataflowObjectInterface.h"

namespace UE::Dataflow
{
	void RegisterVariableNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FGetDataflowVariableNode);
	}
}


FGetDataflowVariableNode::FGetDataflowVariableNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterOutputConnection(&Value);

	UDataflow* DataflowAsset = Cast<UDataflow>(InParam.OwningObject);
	WeakDataflowPtr = DataflowAsset;
}

FGetDataflowVariableNode::~FGetDataflowVariableNode()
{
	UnregisterHandlers();
}

void FGetDataflowVariableNode::RegisterHandlers()
{
#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(this, &FGetDataflowVariableNode::OnObjectPropertyChanged);
#endif
}

void FGetDataflowVariableNode::UnregisterHandlers()
{
#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
#endif
}

void FGetDataflowVariableNode::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		// make sure the variable is up to date
		if (!VariableName.IsNone())
		{
			if (UDataflow* DataflowAsset = WeakDataflowPtr.Get())
			{
				SetVariable(DataflowAsset, VariableName);
			}
		}
	}
}

void FGetDataflowVariableNode::OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InPropertyChangedEvent)
{
	if (UDataflow* DataflowAsset = WeakDataflowPtr.Get())
	{
		if (InObject == DataflowAsset)
		{
			const FName VariablePropertyBagMemberName = GET_MEMBER_NAME_CHECKED(UDataflow, Variables);
			if (InPropertyChangedEvent.GetMemberPropertyName() == VariablePropertyBagMemberName)
			{
				const FName PropertyName = InPropertyChangedEvent.GetPropertyName();
				if (PropertyName == VariableName || PropertyName.IsNone())
				{
					// reset the variable - how do we handle renames ? 
					SetVariable(DataflowAsset, VariableName);
				}
			}
		}
	}
}

bool FGetDataflowVariableNode::TryAddVariableToDataflowAsset(UDataflow& DataflowAsset)
{
	const FPropertyBagPropertyDesc* VariableDesc = DataflowAsset.Variables.FindPropertyDescByName(VariableName);
	if (VariableDesc == nullptr)
	{
		if (const FPropertyBagPropertyDesc* Desc = VariablePropertyBag.FindPropertyDescByName(VariableName))
		{
			DataflowAsset.Variables.AddProperties({ *Desc });
			DataflowAsset.Variables.SetValue(VariableName, Desc->CachedProperty, VariablePropertyBag.GetValue().GetMemory());
			return true;
		}
	}
	return false;
}

void FGetDataflowVariableNode::SetVariable(UDataflow* Dataflow, FName InVariableName)
{
	UnregisterHandlers();

	WeakDataflowPtr = Dataflow;
	EvaluateFunction = nullptr;

	VariablePropertyBag.Reset();

	if (Dataflow)
	{
		if (const FPropertyBagPropertyDesc* Desc = Dataflow->Variables.FindPropertyDescByName(InVariableName))
		{
			VariableName = InVariableName;

			VariablePropertyBag.AddProperties({ *Desc });
			VariablePropertyBag.SetValue(VariableName, Desc->CachedProperty, Dataflow->Variables.GetValue().GetMemory());

			UpdateOutputTypes(*Desc);
			Invalidate();
		}

		RegisterHandlers();
	}
}

void FGetDataflowVariableNode::ChangeOutputType(FDataflowOutput* Output, FName NewType)
{
	if (Output && Output->GetType() != NewType)
	{
		SetConnectionConcreteType(Output, NewType);
		Output->LockType();
	}
}

void FGetDataflowVariableNode::UpdateOutputTypes(const FPropertyBagPropertyDesc& Desc)
{
	using namespace UE::Dataflow;
	// compute type
	if (!Desc.CachedProperty)
	{
		return;
	}

	FDataflowOutput* Output = FindOutput(&Value);
	check(Output);

	ContainerType = Desc.ContainerTypes.GetFirstContainerType();

	const bool bIsArrayType = (ContainerType == EPropertyBagContainerType::Array);
	const FName ConcreteType = FDataflowConnection::GetTypeNameFromProperty(Desc.CachedProperty);

	switch (Desc.ValueType)
	{
	case EPropertyBagPropertyType::Bool:
		ChangeOutputType(Output, GetTypeName<bool>(bIsArrayType));
		EvaluateFunction = &EvaluateBool;
		break;
	case EPropertyBagPropertyType::Byte:
		ChangeOutputType(Output, GetTypeName<uint8>(bIsArrayType));
		EvaluateFunction = &EvaluateByte;
		break;
	case EPropertyBagPropertyType::Int32:
		ChangeOutputType(Output, GetTypeName<int32>(bIsArrayType));
		EvaluateFunction = &EvaluateInt32;
		break;
	case EPropertyBagPropertyType::Int64:
		ChangeOutputType(Output, GetTypeName<int64>(bIsArrayType));
		EvaluateFunction = &EvaluateInt64;
		break;
	case EPropertyBagPropertyType::Float:
		ChangeOutputType(Output, GetTypeName<float>(bIsArrayType));
		EvaluateFunction = &EvaluateFloat;
		break;
	case EPropertyBagPropertyType::Double:
		// the UI shows float but behind the scene set a double property let only deal with float 
		ChangeOutputType(Output, GetTypeName<float>(bIsArrayType));
		EvaluateFunction = &EvaluateDouble;
		break;
	case EPropertyBagPropertyType::Name:
		ChangeOutputType(Output, GetTypeName<FName>(bIsArrayType));
		EvaluateFunction = &EvaluateName;
		break;
	case EPropertyBagPropertyType::String:
		ChangeOutputType(Output, GetTypeName<FString>(bIsArrayType));
		EvaluateFunction = &EvaluateString;
		break;
	case EPropertyBagPropertyType::Text:
		ChangeOutputType(Output, GetTypeName<FText>(bIsArrayType));
		EvaluateFunction = &EvaluateText;
		break;
	case EPropertyBagPropertyType::Object:
		ChangeOutputType(Output, ConcreteType);
		EvaluateFunction = &EvaluateObject;
		break;
	case EPropertyBagPropertyType::Struct:
		ChangeOutputType(Output, ConcreteType);
		EvaluateFunction = &EvaluateStruct;
		break;
		// unsupported type for now 
	case EPropertyBagPropertyType::Enum:
	case EPropertyBagPropertyType::SoftObject:
	case EPropertyBagPropertyType::Class:
	case EPropertyBagPropertyType::SoftClass:
	case EPropertyBagPropertyType::UInt32:	// Type not fully supported at UI, will work with restrictions to type editing
	case EPropertyBagPropertyType::UInt64: // Type not fully supported at UI, will work with restrictions to type editing
	default:
		EvaluateFunction = nullptr;
		break;
	}

	if (TStrongObjectPtr<UDataflow> DataflowAsset = WeakDataflowPtr.Pin())
	{
		DataflowAsset->RefreshEdNodeByGuid(GetGuid());
	}
}

void FGetDataflowVariableNode::OnPropertyChanged(UE::Dataflow::FContext& Context, const FPropertyChangedEvent& InPropertyChangedEvent)
{
#if WITH_EDITOR
	const FName PropertyName = InPropertyChangedEvent.GetPropertyName();
	const FName MemberPropertyName = InPropertyChangedEvent.GetMemberPropertyName();
	const FName VariablePropertyBagMemberName = GET_MEMBER_NAME_CHECKED(FGetDataflowVariableNode, VariablePropertyBag);

	if (PropertyName == VariablePropertyBagMemberName || MemberPropertyName == VariablePropertyBagMemberName)
	{
		// update the variable value in the dataflow asset
		if (const TStrongObjectPtr<UDataflow> DataflowAsset = WeakDataflowPtr.Pin())
		{
			if (const FPropertyBagPropertyDesc* SourceDesc = VariablePropertyBag.FindPropertyDescByName(VariableName))
			{
				if (SourceDesc->CachedProperty)
				{
					EPropertyBagResult Result = DataflowAsset->Variables.SetValue(VariableName, SourceDesc->CachedProperty, VariablePropertyBag.GetValue().GetMemory());
					if (Result == EPropertyBagResult::Success)
					{
						DataflowAsset->Modify();
						FDataflowAssetDelegates::OnVariablesChanged.Broadcast(DataflowAsset.Get(), VariableName);

						FPropertyChangedEvent PropertyChangedEvent(nullptr);
						if (UClass* DataflowClass = DataflowAsset->GetClass())
						{
							FProperty* MemberProperty = DataflowClass->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UDataflow, Variables));
							PropertyChangedEvent.SetActiveMemberProperty(MemberProperty);
						}
						DataflowAsset->PostEditChangeProperty(PropertyChangedEvent);
						Invalidate();
					}
				}
			}
		}
	}
#endif
}

void FGetDataflowVariableNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Value))
	{
		if (EvaluateFunction)
		{
			if (const UE::Dataflow::FEngineContext* EngineContext = Context.AsType<UE::Dataflow::FEngineContext>())
			{
				if (IDataflowInstanceInterface* Interface = Cast<IDataflowInstanceInterface>(EngineContext->Owner))
				{
					const FDataflowInstance& DataflowInstance = Interface->GetDataflowInstance();
					if (DataflowInstance.GetVariableOverrides().IsVariableOverridden(VariableName))
					{
						EvaluateFunction(*this, DataflowInstance.GetVariableOverrides().GetVariables(), Context, *Out);
						return;
					}
				}
				// no override or engine context , use the default defined in the dataflow asset
				if (TStrongObjectPtr<UDataflow> DataflowAsset = WeakDataflowPtr.Pin())
				{
					if (DataflowAsset->Variables.FindPropertyDescByName(VariableName) != nullptr)
					{
						EvaluateFunction(*this, DataflowAsset->Variables, Context, *Out);
						return;
					}
				}
			}
		}
		// nothing worked, just write a null value that will read as default value
		Out->SetNullValue(Context);
	}
}

/*static*/ void FGetDataflowVariableNode::EvaluateBool(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	switch (Node.ContainerType)
	{
	case EPropertyBagContainerType::None:
	{
		bool OutBool = false;
		if (const bool* Value = Variables.GetValueBool(Node.VariableName).TryGetValue())
		{
			OutBool = *Value;
		}
		Out.SetValue<bool>(MoveTemp(OutBool), Context);
		break;
	}
	case EPropertyBagContainerType::Array:
	{
		TArray<bool> OutBoolArray;
		if (const FPropertyBagArrayRef* ArrayRef = Variables.GetArrayRef(Node.VariableName).TryGetValue())
		{
			OutBoolArray.SetNum(ArrayRef->Num());
			for (int32 Index = 0; Index < ArrayRef->Num(); Index++)
			{
				OutBoolArray[Index] = ArrayRef->GetValueBool(Index).GetValue();
			}
		}
		Out.SetValue(MoveTemp(OutBoolArray), Context);
		break;
	}
	}
}

/*static*/ void FGetDataflowVariableNode::EvaluateByte(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	switch (Node.ContainerType)
	{
	case EPropertyBagContainerType::None:
	{
		uint8 OutUInt8 = 0;
		if (const uint8* Value = Variables.GetValueByte(Node.VariableName).TryGetValue())
		{
			OutUInt8 = *Value;
		}
		Out.SetValue<uint8>(MoveTemp(OutUInt8), Context);
		break;
	}
	case EPropertyBagContainerType::Array:
	{
		TArray<uint8> OutInt8Array;
		if (const FPropertyBagArrayRef* ArrayRef = Variables.GetArrayRef(Node.VariableName).TryGetValue())
		{
			OutInt8Array.SetNum(ArrayRef->Num());
			for (int32 Index = 0; Index < ArrayRef->Num(); Index++)
			{
				OutInt8Array[Index] = ArrayRef->GetValueByte(Index).GetValue();
			}
		}
		Out.SetValue(MoveTemp(OutInt8Array), Context);
		break;
	}
	}
}

/*static*/ void FGetDataflowVariableNode::EvaluateInt32(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	switch (Node.ContainerType)
	{
	case EPropertyBagContainerType::None:
	{
		int32 OutInt32 = 0;
		if (const int32* Value = Variables.GetValueInt32(Node.VariableName).TryGetValue())
		{
			OutInt32 = *Value;
		}
		Out.SetValue<int32>(MoveTemp(OutInt32), Context);
		break;
	}
	case EPropertyBagContainerType::Array:
	{
		TArray<int32> OutInt32Array;
		if (const FPropertyBagArrayRef* ArrayRef = Variables.GetArrayRef(Node.VariableName).TryGetValue())
		{
			OutInt32Array.SetNum(ArrayRef->Num());
			for (int32 Index = 0; Index < ArrayRef->Num(); Index++)
			{
				OutInt32Array[Index] = ArrayRef->GetValueInt32(Index).GetValue();
			}
		}
		Out.SetValue(MoveTemp(OutInt32Array), Context);
		break;
	}
	}
}

/*static*/ void FGetDataflowVariableNode::EvaluateInt64(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	switch (Node.ContainerType)
	{
	case EPropertyBagContainerType::None:
	{
		int64 OutInt64 = 0;
		if (const int64* Value = Variables.GetValueInt64(Node.VariableName).TryGetValue())
		{
			OutInt64 = *Value;
		}
		Out.SetValue<int64>(MoveTemp(OutInt64), Context);
		break;
	}
	case EPropertyBagContainerType::Array:
	{
		TArray<int64> OutInt64Array;
		if (const FPropertyBagArrayRef* ArrayRef = Variables.GetArrayRef(Node.VariableName).TryGetValue())
		{
			OutInt64Array.SetNum(ArrayRef->Num());
			for (int32 Index = 0; Index < ArrayRef->Num(); Index++)
			{
				OutInt64Array[Index] = ArrayRef->GetValueInt64(Index).GetValue();
			}
		}
		Out.SetValue(MoveTemp(OutInt64Array), Context);
		break;
	}
	}
}

/*static*/ void FGetDataflowVariableNode::EvaluateFloat(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	switch (Node.ContainerType)
	{
	case EPropertyBagContainerType::None:
	{
		float OutFloat = 0.0f;
		if (const float* Value = Variables.GetValueFloat(Node.VariableName).TryGetValue())
		{
			OutFloat = *Value;
		}
		Out.SetValue<float>(MoveTemp(OutFloat), Context);
		break;
	}
	case EPropertyBagContainerType::Array:
	{
		TArray<float> OutFloatArray;
		if (const FPropertyBagArrayRef* ArrayRef = Variables.GetArrayRef(Node.VariableName).TryGetValue())
		{
			OutFloatArray.SetNum(ArrayRef->Num());
			for (int32 Index = 0; Index < ArrayRef->Num(); Index++)
			{
				OutFloatArray[Index] = ArrayRef->GetValueFloat(Index).GetValue();
			}
		}
		Out.SetValue(MoveTemp(OutFloatArray), Context);
		break;
	}
	}
}

/*static*/ void FGetDataflowVariableNode::EvaluateDouble(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	// UI shows type as float but internally always uses a double and never float 
	// so let's output as float 
	switch (Node.ContainerType)
	{
	case EPropertyBagContainerType::None:
	{
		float OutFloat = 0.0;
		if (const double* Value = Variables.GetValueDouble(Node.VariableName).TryGetValue())
		{
			OutFloat = *Value;
		}
		Out.SetValue<float>(MoveTemp(OutFloat), Context);
		break;
	}
	case EPropertyBagContainerType::Array:
	{
		TArray<float> OutFloatArray;
		if (const FPropertyBagArrayRef* ArrayRef = Variables.GetArrayRef(Node.VariableName).TryGetValue())
		{
			OutFloatArray.SetNum(ArrayRef->Num());
			for (int32 Index = 0; Index < ArrayRef->Num(); Index++)
			{
				OutFloatArray[Index] = static_cast<float>(ArrayRef->GetValueDouble(Index).GetValue());
			}
		}
		Out.SetValue(MoveTemp(OutFloatArray), Context);
		break;
	}
	}
}

/*static*/ void FGetDataflowVariableNode::EvaluateName(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	switch (Node.ContainerType)
	{
	case EPropertyBagContainerType::None:
	{
		FName OutName;
		if (const FName* Value = Variables.GetValueName(Node.VariableName).TryGetValue())
		{
			OutName = *Value;
		}
		Out.SetValue<FName>(MoveTemp(OutName), Context);
		break;
	}
	case EPropertyBagContainerType::Array:
	{
		TArray<FName> OutNameArray;
		if (const FPropertyBagArrayRef* ArrayRef = Variables.GetArrayRef(Node.VariableName).TryGetValue())
		{
			OutNameArray.SetNum(ArrayRef->Num());
			for (int32 Index = 0; Index < ArrayRef->Num(); Index++)
			{
				OutNameArray[Index] = ArrayRef->GetValueName(Index).GetValue();
			}
		}
		Out.SetValue(MoveTemp(OutNameArray), Context);
		break;
	}
	}
}

/*static*/ void FGetDataflowVariableNode::EvaluateString(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	switch (Node.ContainerType)
	{
	case EPropertyBagContainerType::None:
	{
		FString OutString;
		if (const FString* Value = Variables.GetValueString(Node.VariableName).TryGetValue())
		{
			OutString = *Value;
		}
		Out.SetValue<FString>(MoveTemp(OutString), Context);
		break;
	}
	case EPropertyBagContainerType::Array:
	{
		TArray<FString> OutStringArray;
		if (const FPropertyBagArrayRef* ArrayRef = Variables.GetArrayRef(Node.VariableName).TryGetValue())
		{
			OutStringArray.SetNum(ArrayRef->Num());
			for (int32 Index = 0; Index < ArrayRef->Num(); Index++)
			{
				OutStringArray[Index] = ArrayRef->GetValueString(Index).GetValue();
			}
		}
		Out.SetValue(MoveTemp(OutStringArray), Context);
		break;
	}
	}
}

/*static*/ void FGetDataflowVariableNode::EvaluateText(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	switch (Node.ContainerType)
	{
	case EPropertyBagContainerType::None:
	{
		FString OutString;
		if (const FText* Value = Variables.GetValueText(Node.VariableName).TryGetValue())
		{
			OutString = Value->ToString();
		}
		Out.SetValue<FString>(MoveTemp(OutString), Context);
		break;
	}
	case EPropertyBagContainerType::Array:
	{
		TArray<FString> OutStringArray;
		if (const FPropertyBagArrayRef* ArrayRef = Variables.GetArrayRef(Node.VariableName).TryGetValue())
		{
			OutStringArray.SetNum(ArrayRef->Num());
			for (int32 Index = 0; Index < ArrayRef->Num(); Index++)
			{
				OutStringArray[Index] = ArrayRef->GetValueText(Index).GetValue().ToString();
			}
		}
		Out.SetValue(MoveTemp(OutStringArray), Context);
		break;
	}
	}
}

/*static*/ void FGetDataflowVariableNode::EvaluateObject(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	switch(Node.ContainerType)
	{
	case EPropertyBagContainerType::None:
	{
		TObjectPtr<UObject> OutObject = nullptr;
		if (UObject* const* Value = Variables.GetValueObject<UObject>(Node.VariableName).TryGetValue())
		{
			OutObject = *Value;
		}
		Out.SetValue<TObjectPtr<UObject>>(MoveTemp(OutObject), Context);
		break;
	}
	case EPropertyBagContainerType::Array:
	{
		TArray<TObjectPtr<UObject>> OutObjectArray;
		if (const FPropertyBagArrayRef* ArrayRef = Variables.GetArrayRef(Node.VariableName).TryGetValue())
		{
			OutObjectArray.SetNum(ArrayRef->Num());
			for (int32 Index = 0; Index < ArrayRef->Num(); Index++)
			{
				OutObjectArray[Index] = ArrayRef->GetValueObject(Index).GetValue();
			}
		}
		Out.SetValue(MoveTemp(OutObjectArray), Context);
		break;
	}
	}
}

/*static*/ void FGetDataflowVariableNode::EvaluateStruct(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	switch (Node.ContainerType)
	{
	case EPropertyBagContainerType::None:
	{
		FConstStructView OutStruct;
		if (const FStructView* const Value = Variables.GetValueStruct(Node.VariableName).TryGetValue())
		{
			OutStruct = *Value;
		}
		Out.SetValueFromStructView(OutStruct, Context);
		break;
	}
	case EPropertyBagContainerType::Array:
	{
		FConstStructArrayView OutStructArrayView;
		if (const FPropertyBagArrayRef* const ArrayRef = Variables.GetArrayRef(Node.VariableName).TryGetValue())
		{
			if (const int32 Count = ArrayRef->Num())
			{
				if (const FStructView* const Value = ArrayRef->GetValueStruct(0).TryGetValue())
				{
					if (const UScriptStruct* const ScriptStruct = Value->GetScriptStruct())
					{
						OutStructArrayView = FConstStructArrayView(
							*ScriptStruct,
							(const void*)Value->GetMemory(),
							Count);
					}
				}
			}
		}
		Out.SetValueFromStructArrayView(OutStructArrayView, Context);
		break;
	}
	}
}

