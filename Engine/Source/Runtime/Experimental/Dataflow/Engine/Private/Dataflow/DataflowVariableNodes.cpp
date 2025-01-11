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

void FGetDataflowVariableNode::SetVariable(UDataflow* Dataflow, FName InVariableName)
{
#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
#endif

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

#if WITH_EDITOR
		FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(this, &FGetDataflowVariableNode::OnObjectPropertyChanged);
#endif
	}
}

void FGetDataflowVariableNode::UpdateOutputTypes(const FPropertyBagPropertyDesc& Desc)
{
	// compute type
	if (!Desc.CachedProperty)
	{
		return;
	}

	FDataflowOutput* Output = FindOutput(&Value);
	check(Output);

	Output->UnlockType();

	FString ExtendedType;
	const FString CPPType = Desc.CachedProperty->GetCPPType(&ExtendedType);
	const FName ConcreteType(CPPType + ExtendedType);

	switch (Desc.ValueType)
	{
	case EPropertyBagPropertyType::Bool:
		SetOutputConcreteType(&Value, TDataflowSingleTypePolicy<bool>::TypeName);
		EvaluateFunction = &EvaluateBool;
		break;
	case EPropertyBagPropertyType::Byte:
		SetOutputConcreteType(&Value, TDataflowSingleTypePolicy<uint8>::TypeName);
		EvaluateFunction = &EvaluateByte;
		break;
	case EPropertyBagPropertyType::Int32:
		SetOutputConcreteType(&Value, TDataflowSingleTypePolicy<int32>::TypeName);
		EvaluateFunction = &EvaluateInt32;
		break;
	case EPropertyBagPropertyType::Int64:
		SetOutputConcreteType(&Value, TDataflowSingleTypePolicy<int64>::TypeName);
		EvaluateFunction = &EvaluateInt64;
		break;
	case EPropertyBagPropertyType::Float:
		SetOutputConcreteType(&Value, TDataflowSingleTypePolicy<float>::TypeName);
		EvaluateFunction = &EvaluateFloat;
		break;
	case EPropertyBagPropertyType::Double:
		// the UI shows float but behind the scene set a double property let only deal with float 
		SetOutputConcreteType(&Value, TDataflowSingleTypePolicy<float>::TypeName);
		EvaluateFunction = &EvaluateDouble;
		break;
	case EPropertyBagPropertyType::Name:
		SetOutputConcreteType(&Value, TDataflowSingleTypePolicy<FName>::TypeName);
		EvaluateFunction = &EvaluateName;
		break;
	case EPropertyBagPropertyType::String:
		SetOutputConcreteType(&Value, TDataflowSingleTypePolicy<FString>::TypeName);
		EvaluateFunction = &EvaluateString;
		break;
	case EPropertyBagPropertyType::Text:
		SetOutputConcreteType(&Value, TDataflowSingleTypePolicy<FString>::TypeName);
		EvaluateFunction = &EvaluateText;
		break;
	case EPropertyBagPropertyType::Object:
		SetOutputConcreteType(&Value, ConcreteType);
		EvaluateFunction = &EvaluateObject;
		break;
		// unsupported type for now 
	case EPropertyBagPropertyType::Enum:
	case EPropertyBagPropertyType::Struct:
	case EPropertyBagPropertyType::SoftObject:
	case EPropertyBagPropertyType::Class:
	case EPropertyBagPropertyType::SoftClass:
	case EPropertyBagPropertyType::UInt32:	// Type not fully supported at UI, will work with restrictions to type editing
	case EPropertyBagPropertyType::UInt64: // Type not fully supported at UI, will work with restrictions to type editing
	default:
		EvaluateFunction = nullptr;
		break;
	}

	Output->LockType();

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
					}
					else if (const UDataflow* DataflowAsset = DataflowInstance.GetDataflowAsset())
					{
						if (DataflowAsset->Variables.FindPropertyDescByName(VariableName) != nullptr)
						{
							EvaluateFunction(*this, DataflowAsset->Variables, Context, *Out);
						}
					}
					return;
				}
			}
		}
		Out->SetNullValue(Context);
	}
}

/*static*/ void FGetDataflowVariableNode::EvaluateBool(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	bool OutBool = false;
	if (const bool* Value = Variables.GetValueBool(Node.VariableName).TryGetValue())
	{
		OutBool = *Value;
	}
	Out.SetValue<bool>(MoveTemp(OutBool), Context);
}

/*static*/ void FGetDataflowVariableNode::EvaluateByte(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	uint8 OutUInt8 = 0;
	if (const uint8* Value = Variables.GetValueByte(Node.VariableName).TryGetValue())
	{
		OutUInt8 = *Value;
	}
	Out.SetValue<uint8>(MoveTemp(OutUInt8), Context);
}

/*static*/ void FGetDataflowVariableNode::EvaluateInt32(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	int32 OutInt32 = 0;
	if (const int32* Value = Variables.GetValueInt32(Node.VariableName).TryGetValue())
	{
		OutInt32 = *Value;
	}
	Out.SetValue<int32>(MoveTemp(OutInt32), Context);
}

/*static*/ void FGetDataflowVariableNode::EvaluateInt64(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	int64 OutInt64 = 0;
	if (const int64* Value = Variables.GetValueInt64(Node.VariableName).TryGetValue())
	{
		OutInt64 = *Value;
	}
	Out.SetValue<int64>(MoveTemp(OutInt64), Context);
}

/*static*/ void FGetDataflowVariableNode::EvaluateFloat(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	float OutFloat = 0.0f;
	if (const float* Value = Variables.GetValueFloat(Node.VariableName).TryGetValue())
	{
		OutFloat = *Value;
	}
	Out.SetValue<float>(MoveTemp(OutFloat), Context);
}

/*static*/ void FGetDataflowVariableNode::EvaluateDouble(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	// UI shows type as float but internally always uses a double and never float 
	// so let's output as float 
	float OutFloat = 0.0;
	if (const double* Value = Variables.GetValueDouble(Node.VariableName).TryGetValue())
	{
		OutFloat = *Value;
	}
	Out.SetValue<float>(MoveTemp(OutFloat), Context);
}

/*static*/ void FGetDataflowVariableNode::EvaluateName(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	FName OutName;
	if (const FName* Value = Variables.GetValueName(Node.VariableName).TryGetValue())
	{
		OutName = *Value;
	}
	Out.SetValue<FName>(MoveTemp(OutName), Context);
}

/*static*/ void FGetDataflowVariableNode::EvaluateString(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	FString OutString;
	if (const FString* Value = Variables.GetValueString(Node.VariableName).TryGetValue())
	{
		OutString = *Value;
	}
	Out.SetValue<FString>(MoveTemp(OutString), Context);
}

/*static*/ void FGetDataflowVariableNode::EvaluateText(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	FString OutString;
	if (const FText* Value = Variables.GetValueText(Node.VariableName).TryGetValue())
	{
		OutString = Value->ToString();
	}
	Out.SetValue<FString>(MoveTemp(OutString), Context);
}

/*static*/ void FGetDataflowVariableNode::EvaluateObject(const FGetDataflowVariableNode& Node, const FInstancedPropertyBag& Variables, UE::Dataflow::FContext& Context, const FDataflowOutput& Out)
{
	TObjectPtr<UObject> OutObject = nullptr;
	if (UObject* const* Value = Variables.GetValueObject<UObject>(Node.VariableName).TryGetValue())
	{
		OutObject = *Value;
	}
	Out.SetValue<TObjectPtr<UObject>>(MoveTemp(OutObject), Context);
}

