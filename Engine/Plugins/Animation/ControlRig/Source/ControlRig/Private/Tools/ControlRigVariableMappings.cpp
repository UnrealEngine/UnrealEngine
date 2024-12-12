// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/ControlRigVariableMappings.h"
#include "ControlRig.h"
#include "Components/SkeletalMeshComponent.h"
#include "Animation/AnimCurveUtils.h"
#include "Algo/ForEach.h"

namespace AnimNodeLocals
{

const TCHAR* UseFunctionsName = TEXT("ControlRig.AnimNode.UseFunctions");

static bool bUseFunctions = false;
static FAutoConsoleVariableRef CVarUseCachedFunctions(
   UseFunctionsName,
   bUseFunctions,
   TEXT("Cache and use propagate functions.")
   );

template<typename ValueType, typename HierarchyValueType = ValueType>
void SetControlValue(FRigControlElement* InControlElement, FProperty* InSourceProperty, URigHierarchy* InTargetHierarchy, const UObject* InSourceInstance)
{
	const ValueType* ValuePtr = InSourceProperty->ContainerPtrToValuePtr<ValueType>(InSourceInstance);
	const FRigControlValue Value = FRigControlValue::Make<HierarchyValueType>(*ValuePtr);
	InTargetHierarchy->SetControlValue(InControlElement, Value, ERigControlValueType::Current);
}

template<typename ValueType, typename VariableValueType = ValueType>
void SetVariableValue(FRigVMExternalVariable& InVariable, FProperty* InSourceProperty, const UObject* InSourceInstance)
{
	const ValueType* ValuePtr = InSourceProperty->ContainerPtrToValuePtr<ValueType>(InSourceInstance);
	InVariable.SetValue<VariableValueType>(*ValuePtr);
}

} // end namespace AnimNodeLocals


void FControlRigVariableMappings::InitializeProperties(const UClass* InSourceClass
	, UObject* TargetInstance
	, UClass* InTargetClass
	, const TArray<FName>& InSourcePropertyNames
	, TArray<FName>& InDestPropertyNames)
{
	const bool bUseFunctions = AnimNodeLocals::bUseFunctions;

	// Build property lists
	SourceProperties.Reset(InSourcePropertyNames.Num());
	DestProperties.Reset(InSourcePropertyNames.Num());
	UpdateFunctions.Reset(InSourcePropertyNames.Num());
	Variables.Reset();

	check(InSourcePropertyNames.Num() == InDestPropertyNames.Num());

	UControlRig* TargetControlRig = Cast<UControlRig>(TargetInstance);
	URigHierarchy* TargetHierarchy = TargetControlRig ? TargetControlRig->GetHierarchy() : nullptr;

	
	for (int32 Idx = 0; Idx < InSourcePropertyNames.Num(); ++Idx)
	{
		const FName& SourceName = InSourcePropertyNames[Idx];

		FProperty* SourceProperty = FindFProperty<FProperty>(InSourceClass, SourceName);
		SourceProperties.Add(SourceProperty);
		DestProperties.Add(nullptr);

		if (bUseFunctions)
		{
			if (TargetHierarchy && SourceProperty)
			{
				const FName& DestPropertyName = InDestPropertyNames[Idx];
				if (FRigControlElement* ControlElement = TargetControlRig->FindControl(DestPropertyName))
				{
					AddControlFunction(ControlElement, SourceProperty, TargetHierarchy);
				}
				else
				{
					const FRigVMExternalVariable Variable = TargetControlRig->GetPublicVariableByName(DestPropertyName);
					if (Variable.IsValid() && !Variable.bIsReadOnly)
					{
						AddVariableFunction(Variable, SourceProperty);
					}
				}
			}
		}
	}
}

void FControlRigVariableMappings::PropagateInputProperties(const UObject* InSourceInstance, UControlRig* InTargetControlRig, TArray<FName>& InDestPropertyNames)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()
	QUICK_SCOPE_CYCLE_COUNTER(FControlRigVariableMappings_PropagateInputProperties);

	if (!InSourceInstance)
	{
		return;
	}

	if (!InTargetControlRig)
	{
		return;
	}

	URigHierarchy* TargetHierarchy = InTargetControlRig->GetHierarchy();
	if (!TargetHierarchy)
	{
		return;
	}

	if (AnimNodeLocals::bUseFunctions && !UpdateFunctions.IsEmpty())
	{
		Algo::ForEach(UpdateFunctions, [InSourceInstance](const PropertyUpdateFunction& InFunc)
			{
				InFunc(InSourceInstance);
			});
	}
	else
	{
		PropagateInputPropertiesNoCache(InSourceInstance, InTargetControlRig, TargetHierarchy, InDestPropertyNames);
	}
}

void FControlRigVariableMappings::UpdateCurveInputs(UControlRig* InControlRig, const TMap<FName, FName> &InputMapping, const FBlendedCurve& InCurveData)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	// now go through variable mapping table and see if anything is mapping through input
	if (InputMapping.Num() > 0 && InControlRig)
	{
		UE::Anim::FCurveUtils::BulkGet(InCurveData, InputCurveMappings,
			[&InControlRig](const FControlRigCurveMapping& InBulkElement, float InValue)
			{
				FRigVMExternalVariable Variable = InControlRig->GetPublicVariableByName(InBulkElement.SourceName);
				if (!Variable.bIsReadOnly && Variable.TypeName == TEXT("float"))
				{
					Variable.SetValue<float>(InValue);
				}
				else
				{
					UE_LOG(LogAnimation, Warning, TEXT("[%s] Missing Input Variable [%s]"), *GetNameSafe(InControlRig->GetClass()), *InBulkElement.SourceName.ToString());
				}
			});
	}
}

void FControlRigVariableMappings::UpdateCurveOutputs(UControlRig* InControlRig, const TMap<FName, FName> &OutputMapping, FBlendedCurve& InCurveData)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	if (OutputMapping.Num() > 0 && InControlRig)
	{
		UE::Anim::FCurveUtils::BulkSet(InCurveData, OutputCurveMappings,
			[&InControlRig](const FControlRigCurveMapping& InBulkElement) -> float
			{
				FRigVMExternalVariable Variable = InControlRig->GetPublicVariableByName(InBulkElement.SourceName);
				if (Variable.TypeName == TEXT("float"))
				{
					return Variable.GetValue<float>();
				}
				else
				{
					UE_LOG(LogAnimation, Warning, TEXT("[%s] Missing Output Variable [%s]"), *GetNameSafe(InControlRig->GetClass()), *InBulkElement.SourceName.ToString());
				}

				return 0.0f;
			});
	}
}

void FControlRigVariableMappings::PropagateInputPropertiesNoCache(const UObject* InSourceInstance, const UControlRig* InTargetControlRig, URigHierarchy* InTargetHierarchy, TArray<FName>& InDestPropertyNames)
{
	check(SourceProperties.Num() == DestProperties.Num());

	for (int32 PropIdx = 0; PropIdx < SourceProperties.Num(); ++PropIdx)
	{
		FProperty* CallerProperty = SourceProperties[PropIdx];

		if (FRigControlElement* ControlElement = InTargetControlRig->FindControl(InDestPropertyNames[PropIdx]))
		{
			const uint8* SrcPtr = CallerProperty->ContainerPtrToValuePtr<uint8>(InSourceInstance);

			bool bIsValid = false;
			FRigControlValue Value;
			switch (ControlElement->Settings.ControlType)
			{
			case ERigControlType::Bool:
			{
				if (ensure(CastField<FBoolProperty>(CallerProperty)))
				{
					Value = FRigControlValue::Make<bool>(*(bool*)SrcPtr);
					bIsValid = true;
				}
				break;
			}
			case ERigControlType::Float:
			case ERigControlType::ScaleFloat:
			{
				if (ensure(CastField<FFloatProperty>(CallerProperty)))
				{
					Value = FRigControlValue::Make<float>(*(float*)SrcPtr);
					bIsValid = true;
				}
				break;
			}
			case ERigControlType::Integer:
			{
				if (ensure(CastField<FIntProperty>(CallerProperty)))
				{
					Value = FRigControlValue::Make<int32>(*(int32*)SrcPtr);
					bIsValid = true;
				}
				break;
			}
			case ERigControlType::Vector2D:
			{
				FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty);
				if (ensure(StructProperty))
				{
					if (ensure(StructProperty->Struct == TBaseStructure<FVector2D>::Get()))
					{
						const FVector2D& SrcVector = *(FVector2D*)SrcPtr;
						Value = FRigControlValue::Make<FVector2D>(SrcVector);
						bIsValid = true;
					}
				}
				break;
			}
			case ERigControlType::Position:
			case ERigControlType::Scale:
			{
				FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty);
				if (ensure(StructProperty))
				{
					if (ensure(StructProperty->Struct == TBaseStructure<FVector>::Get()))
					{
						const FVector& SrcVector = *(FVector*)SrcPtr;
						Value = FRigControlValue::Make<FVector>(SrcVector);
						bIsValid = true;
					}
				}
				break;
			}
			case ERigControlType::Rotator:
			{
				FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty);
				if (ensure(StructProperty))
				{
					if (ensure(StructProperty->Struct == TBaseStructure<FRotator>::Get()))
					{
						const FRotator& SrcRotator = *(FRotator*)SrcPtr;
						Value = FRigControlValue::Make<FRotator>(SrcRotator);
						bIsValid = true;
					}
				}
				break;
			}
			case ERigControlType::Transform:
			{
				FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty);
				if (ensure(StructProperty))
				{
					if (ensure(StructProperty->Struct == TBaseStructure<FTransform>::Get()))
					{
						const FTransform& SrcTransform = *(FTransform*)SrcPtr;
						Value = FRigControlValue::Make<FTransform>(SrcTransform);
						bIsValid = true;
					}
				}
				break;
			}
			case ERigControlType::TransformNoScale:
			{
				FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty);
				if (ensure(StructProperty))
				{
					if (ensure(StructProperty->Struct == TBaseStructure<FTransform>::Get()))
					{
						const FTransform& SrcTransform = *(FTransform*)SrcPtr;
						Value = FRigControlValue::Make<FTransformNoScale>(SrcTransform);
						bIsValid = true;
					}
				}
				break;
			}
			case ERigControlType::EulerTransform:
			{
				FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty);
				if (ensure(StructProperty))
				{
					if (ensure(StructProperty->Struct == TBaseStructure<FTransform>::Get()))
					{
						const FTransform& SrcTransform = *(FTransform*)SrcPtr;
						Value = FRigControlValue::Make<FEulerTransform>(FEulerTransform(SrcTransform));
						bIsValid = true;
					}
				}
				break;
			}
			default:
			{
				checkNoEntry();
			}
			}

			if (bIsValid)
			{
				InTargetHierarchy->SetControlValue(ControlElement, Value, ERigControlValueType::Current);
			}
			continue;
		}

		FRigVMExternalVariable Variable = InTargetControlRig->GetPublicVariableByName(InDestPropertyNames[PropIdx]);
		if (Variable.IsValid())
		{
			if (Variable.bIsReadOnly)
			{
				continue;
			}

			const uint8* SrcPtr = CallerProperty->ContainerPtrToValuePtr<uint8>(InSourceInstance);

			if (CastField<FBoolProperty>(CallerProperty) != nullptr && Variable.TypeName == RigVMTypeUtils::TypeName::Bool)
			{
				const bool Value = *(const bool*)SrcPtr;
				Variable.SetValue<bool>(Value);
			}
			else if (CastField<FFloatProperty>(CallerProperty) != nullptr && (Variable.TypeName == RigVMTypeUtils::TypeName::Float || Variable.TypeName == RigVMTypeUtils::TypeName::Double))
			{
				const float Value = *(const float*)SrcPtr;
				if (Variable.TypeName == RigVMTypeUtils::TypeName::Float)
				{
					Variable.SetValue<float>(Value);
				}
				else
				{
					Variable.SetValue<double>(Value);
				}
			}
			else if (CastField<FDoubleProperty>(CallerProperty) != nullptr && (Variable.TypeName == RigVMTypeUtils::TypeName::Float || Variable.TypeName == RigVMTypeUtils::TypeName::Double))
			{
				const double Value = *(const double*)SrcPtr;
				if (Variable.TypeName == RigVMTypeUtils::TypeName::Float)
				{
					Variable.SetValue<float>((float)Value);
				}
				else
				{
					Variable.SetValue<double>(Value);
				}
			}
			else if (CastField<FIntProperty>(CallerProperty) != nullptr && Variable.TypeName == RigVMTypeUtils::TypeName::Int32)
			{
				const int32 Value = *(const int32*)SrcPtr;
				Variable.SetValue<int32>(Value);
			}
			else if (CastField<FNameProperty>(CallerProperty) != nullptr && Variable.TypeName == RigVMTypeUtils::TypeName::FName)
			{
				const FName Value = *(const FName*)SrcPtr;
				Variable.SetValue<FName>(Value);
			}
			else if (CastField<FNameProperty>(CallerProperty) != nullptr && Variable.TypeName == RigVMTypeUtils::TypeName::FString)
			{
				const FString Value = *(const FString*)SrcPtr;
				Variable.SetValue<FString>(Value);
			}
			else if (FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty))
			{
				if (StructProperty->Struct == Variable.TypeObject)
				{
					StructProperty->Struct->CopyScriptStruct(Variable.Memory, SrcPtr, 1);
				}
			}
			else if (FArrayProperty* ArrayProperty = CastField<FArrayProperty>(CallerProperty))
			{
				if (ensure(ArrayProperty->SameType(Variable.Property)))
				{
					ArrayProperty->CopyCompleteValue(Variable.Memory, SrcPtr);
				}
			}
			else if (FObjectProperty* ObjectProperty = CastField<FObjectProperty>(CallerProperty))
			{
				if (ensure(ObjectProperty->SameType(Variable.Property)))
				{
					ObjectProperty->CopyCompleteValue(Variable.Memory, SrcPtr);
				}
			}
			else if (FEnumProperty* EnumProperty = CastField<FEnumProperty>(CallerProperty))
			{
				if (ensure(EnumProperty->SameType(Variable.Property)))
				{
					EnumProperty->CopyCompleteValue(Variable.Memory, SrcPtr);
				}
			}
			else
			{
				ensureMsgf(false, TEXT("Property %s type %s not recognized"), *CallerProperty->GetName(), *CallerProperty->GetCPPType());
			}
		}
	}
}

void FControlRigVariableMappings::AddControlFunction(FRigControlElement* InControlElement, FProperty* InSourceProperty, URigHierarchy* InTargetHierarchy)
{
	using namespace AnimNodeLocals;

	switch (InControlElement->Settings.ControlType)
	{
		case ERigControlType::Bool:
		{
			if (ensure(CastField<FBoolProperty>(InSourceProperty)))
			{
				return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
					{
						SetControlValue<bool>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
					});
			}
			break;
		}
		case ERigControlType::Float:
		case ERigControlType::ScaleFloat:
		{
			if (ensure(CastField<FFloatProperty>(InSourceProperty)))
			{
				return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
					{
						SetControlValue<float>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
					});
			}
			break;
		}
		case ERigControlType::Integer:
		{
			if (ensure(CastField<FIntProperty>(InSourceProperty)))
			{
				return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
					{
						SetControlValue<int32>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
					});
			}
			break;
		}
		case ERigControlType::Vector2D:
		{
			FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty);
			if (ensure(StructProperty))
			{
				if (ensure(StructProperty->Struct == TBaseStructure<FVector2D>::Get()))
				{
					return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
						{
							SetControlValue<FVector2D>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
						});
				}
			}
			break;
		}
		case ERigControlType::Position:
		case ERigControlType::Scale:
		{
			FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty);
			if (ensure(StructProperty))
			{
				if (ensure(StructProperty->Struct == TBaseStructure<FVector>::Get()))
				{
					return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
						{
							SetControlValue<FVector>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
						});
				}
			}
			break;
		}
		case ERigControlType::Rotator:
		{
			FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty);
			if (ensure(StructProperty))
			{
				if (ensure(StructProperty->Struct == TBaseStructure<FRotator>::Get()))
				{
					return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
						{
							SetControlValue<FRotator>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
						});
				}
			}
			break;
		}
		case ERigControlType::Transform:
		{
			FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty);
			if (ensure(StructProperty))
			{
				if (ensure(StructProperty->Struct == TBaseStructure<FTransform>::Get()))
				{
					return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
						{
							SetControlValue<FTransform>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
						});
				}
			}
			break;
		}
		case ERigControlType::TransformNoScale:
		{
			FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty);
			if (ensure(StructProperty))
			{
				if (ensure(StructProperty->Struct == TBaseStructure<FTransform>::Get()))
				{
					return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
						{
							SetControlValue<FTransform, FTransformNoScale>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
						});
				}
			}
			break;
		}
		case ERigControlType::EulerTransform:
		{
			FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty);
			if (ensure(StructProperty))
			{
				if (ensure(StructProperty->Struct == TBaseStructure<FTransform>::Get()))
				{
					return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
						{
							const FTransform* ValuePtr = InSourceProperty->ContainerPtrToValuePtr<FTransform>(InSourceInstance);
							const FRigControlValue Value = FRigControlValue::Make<FEulerTransform>(FEulerTransform(*ValuePtr));
							InTargetHierarchy->SetControlValue(InControlElement, Value, ERigControlValueType::Current);
						});
				}
			}
			break;
		}
		default:
		{
			checkNoEntry();
		}
	}
}

void FControlRigVariableMappings::AddUpdateFunction(PropertyUpdateFunction&& InFunction)
{
	UpdateFunctions.Add(MoveTemp(InFunction));
}

void FControlRigVariableMappings::AddVariableFunction(const FRigVMExternalVariable& InVariable, FProperty* InSourceProperty)
{
	using namespace AnimNodeLocals;
	
	const int32 VariableIndex = Variables.Add(InVariable);
	
	if (CastField<FBoolProperty>(InSourceProperty) && InVariable.TypeName == RigVMTypeUtils::TypeName::Bool)
	{
		return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
		{
			SetVariableValue<bool>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
		});
	}
	else if (CastField<FFloatProperty>(InSourceProperty) && (InVariable.TypeName == RigVMTypeUtils::TypeName::Float || InVariable.TypeName == RigVMTypeUtils::TypeName::Double))
	{
		if(InVariable.TypeName == RigVMTypeUtils::TypeName::Float)
		{
			return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				SetVariableValue<float>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
			});
		}
		else
		{
			return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				SetVariableValue<float, double>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
			});
		}
	}
	else if (CastField<FDoubleProperty>(InSourceProperty) && (InVariable.TypeName == RigVMTypeUtils::TypeName::Float || InVariable.TypeName == RigVMTypeUtils::TypeName::Double))
	{
		if(InVariable.TypeName == RigVMTypeUtils::TypeName::Float)
		{
			return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				SetVariableValue<double, float>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
			});
		}
		else
		{
			return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				SetVariableValue<double>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
			});
		}
	}
	else if (CastField<FIntProperty>(InSourceProperty) && InVariable.TypeName == RigVMTypeUtils::TypeName::Int32)
	{
		return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
		{
			SetVariableValue<int32>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
		});
	}
	else if (CastField<FNameProperty>(InSourceProperty) && InVariable.TypeName == RigVMTypeUtils::TypeName::FName)
	{
		return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
		{
			SetVariableValue<FName>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
		});
	}
	else if (CastField<FNameProperty>(InSourceProperty) && InVariable.TypeName == RigVMTypeUtils::TypeName::FString)
	{
		return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
		{
			SetVariableValue<FString>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
		});
	}
	else if (FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty))
	{
		return AddUpdateFunction([StructProperty, this, VariableIndex](const UObject* InSourceInstance)
		{
			const uint8* SrcPtr = StructProperty->ContainerPtrToValuePtr<uint8>(InSourceInstance);
			StructProperty->Struct->CopyScriptStruct(Variables[VariableIndex].Memory, SrcPtr, 1);
		});
	}
	else if(FArrayProperty* ArrayProperty = CastField<FArrayProperty>(InSourceProperty))
	{
		if(ensure(ArrayProperty->SameType(InVariable.Property)))
		{
			return AddUpdateFunction([ArrayProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				const uint8* SrcPtr = ArrayProperty->ContainerPtrToValuePtr<uint8>(InSourceInstance);
				ArrayProperty->CopyCompleteValue(Variables[VariableIndex].Memory, SrcPtr);
			});
		}
	}
	else if(FObjectProperty* ObjectProperty = CastField<FObjectProperty>(InSourceProperty))
	{
		if(ensure(ObjectProperty->SameType(InVariable.Property)))
		{
			return AddUpdateFunction([ObjectProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				const uint8* SrcPtr = ObjectProperty->ContainerPtrToValuePtr<uint8>(InSourceInstance);
				ObjectProperty->CopyCompleteValue(Variables[VariableIndex].Memory, SrcPtr);
			});
		}
	}
	else if(FEnumProperty* EnumProperty = CastField<FEnumProperty>(InSourceProperty))
	{
		if(ensure(EnumProperty->SameType(InVariable.Property)))
		{
			return AddUpdateFunction([EnumProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				const uint8* SrcPtr = EnumProperty->ContainerPtrToValuePtr<uint8>(InSourceInstance);
				EnumProperty->CopyCompleteValue(Variables[VariableIndex].Memory, SrcPtr);
			});
		}
	}
	else
	{
		ensureMsgf(false, TEXT("Property %s type %s not recognized"), *InSourceProperty->GetName(), *InSourceProperty->GetCPPType());
	}
}

void FControlRigVariableMappings::CacheCurveMappings(const TMap<FName, FName>& InInputMapping, const TMap<FName, FName>& InOutputMapping, URigHierarchy* InHierarchy)
{
	CacheCurveMappings(InInputMapping, InputCurveMappings, InHierarchy);
	CacheCurveMappings(InOutputMapping, OutputCurveMappings, InHierarchy);
}

void FControlRigVariableMappings::CacheCurveMappings(const TMap<FName, FName>& InMapping, FControlRigVariableMappings::FCurveMappings& InCurveMappings,	URigHierarchy* InHierarchy)
{
	for (auto Iter = InMapping.CreateConstIterator(); Iter; ++Iter)
	{
		// we need to have list of variables using pin
		const FName SourcePath = Iter.Key();
		const FName TargetPath = Iter.Value();

		if (SourcePath != NAME_None && TargetPath != NAME_None)
		{
			InCurveMappings.Add(SourcePath, TargetPath);

			if (InHierarchy)
			{
				const FRigElementKey Key(TargetPath, ERigElementType::Control);
				if (const FRigControlElement* ControlElement = InHierarchy->Find<FRigControlElement>(Key))
				{
					CurveInputToControlIndex.Add(TargetPath, ControlElement->GetIndex());
					continue;
				}
			}
		}

		// @todo: should we clear the item if not found?
	}
}
