// Copyright Epic Games, Inc. All Rights Reserved.

#include "BindableValue/UAFBindableValueCustomization.h"

#include "DetailWidgetRow.h"
#include "HAL/IConsoleManager.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/UnrealType.h"
#include "IPropertyUtilities.h"

#include "AnimNextFunctionReference.h"
#include "AnimNextRigVMAsset.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "Common/SRigVMFunctionPicker.h"
#include "Variables/SVariablePicker.h"
#include "UncookedOnlyUtils.h"
#include "Variables/VariablePickerArgs.h"
#include "Variables/AnimNextVariableReference.h"
#include "Variables/AnimNextSoftVariableReference.h"
#include "Param/ParamType.h"

#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "SEnumCombo.h"
#include "IDetailChildrenBuilder.h"
#include "InstancedStructDetails.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "PropertyCustomizationHelpers.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Param/ParamCompatibility.h"
#include "Param/ParamUtils.h"
#include "RigVMCore/RigVMGraphFunctionDefinition.h"

#define LOCTEXT_NAMESPACE "UAFBindableValueCustomization"

DEFINE_LOG_CATEGORY_STATIC(LogUAFBindableValue, Log, All);

// Debug: when enabled, show variable and function GUIDs in the binding picker popup rows.
// Defined here, extern-declared in SVariablePicker.cpp and SRigVMFunctionPicker.cpp.
TAutoConsoleVariable<bool> CVarShowBindingGuids(
	TEXT("UAF.Editor.ShowBindingGuids"),
	false,
	TEXT("If true, shows the GUIDs of variables and functions in the bindable value picker popup."),
	ECVF_Default);

namespace
{

/**
 * Resolves the allowed element type from a meta tag on InPropertyHandle. For an array element the
 * lookup transparently reads the tag from the parent array property. Returns null (and warns) if
 * the tag is present but unresolvable. T is UScriptStruct or UClass.
 */
template<typename T>
T* ResolveTypeFromMetaTag(TSharedPtr<IPropertyHandle> InPropertyHandle, const FName MetaKey)
{
	if (!InPropertyHandle.IsValid() || !InPropertyHandle->HasMetaData(MetaKey))
	{
		return nullptr;
	}

	const FString& TypePath = InPropertyHandle->GetMetaData(MetaKey);
	if (TypePath.IsEmpty())
	{
		return nullptr;
	}

	T* ResolvedType = UClass::TryFindTypeSlow<T>(TypePath);
	if (ResolvedType == nullptr)
	{
		ResolvedType = LoadObject<T>(nullptr, *TypePath);
	}

	UE_CLOG(ResolvedType == nullptr, LogUAFBindableValue, Warning,
		TEXT("Bindable element-type meta tag '%s=\"%s\" could not be resolved; element will be unrestricted."),
		*MetaKey.ToString(), *TypePath);

	return ResolvedType;
}

/**
 * Returns the FAnimNextParamType that corresponds to the concrete FBindableXxx subtype.
 * For FBindableEnum, reads EnumClass from the first raw data element of InPropertyHandle.
 * For FBindableStruct/FBindableObject array elements (whose per-element StructClass/ObjectClass are
 * null) falls back to the type resolved from the BindableStructType/BindableObjectType meta tag.
 */
FAnimNextParamType GetBindableParamType(const UScriptStruct* BindableStruct, TSharedPtr<IPropertyHandle> InPropertyHandle)
{
	using EValueType     = EPropertyBagPropertyType;
	using EContainerType = EPropertyBagContainerType;

	if (!BindableStruct)
	{
		return FAnimNextParamType();
	}

	if (BindableStruct == FBindableBool::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Bool);
	}
	if (BindableStruct == FBindableFloat::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Float);
	}
	if (BindableStruct == FBindableDouble::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Double);
	}
	if (BindableStruct == FBindableInt32::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Int32);
	}
	if (BindableStruct == FBindableInt64::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Int64);
	}
	if (BindableStruct == FBindableByte::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Byte);
	}
	if (BindableStruct == FBindableName::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Name);
	}
	if (BindableStruct == FBindableVector::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Struct, EContainerType::None, TBaseStructure<FVector>::Get());
	}
	if (BindableStruct == FBindableQuat::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Struct, EContainerType::None, TBaseStructure<FQuat>::Get());
	}
	if (BindableStruct == FBindableTransform::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Struct, EContainerType::None, TBaseStructure<FTransform>::Get());
	}

	if (BindableStruct == FBindableEnum::StaticStruct())
	{
		UEnum* EnumClass = nullptr;
		if (InPropertyHandle.IsValid())
		{
			InPropertyHandle->EnumerateRawData(
				[&EnumClass](void* RawData, const int32, const int32) -> bool
				{
					if (RawData == nullptr)
					{
						return true;
					}
					const FBindableEnum* Bindable = static_cast<const FBindableEnum*>(RawData);
					EnumClass = Bindable->GetEnumClass();
					return false; // first instance only
				});
		}

		if (EnumClass)
		{
			return FAnimNextParamType(EValueType::Enum, EContainerType::None, EnumClass);
		}
		return FAnimNextParamType();
	}

	if (BindableStruct == FBindableStruct::StaticStruct())
	{
		UScriptStruct* InnerStruct = nullptr;
		if (InPropertyHandle.IsValid())
		{
			InPropertyHandle->EnumerateRawData(
				[&InnerStruct](void* RawData, const int32, const int32) -> bool
				{
					if (RawData == nullptr)
					{
						return true;
					}
					const FBindableStruct* Bindable = static_cast<const FBindableStruct*>(RawData);
					// Prefer StructClass (explicit type restriction) over ConstantValue's runtime type
					if (Bindable->GetStructClass())
					{
						InnerStruct = Bindable->GetStructClass();
					}
					else
					{
						InnerStruct = const_cast<UScriptStruct*>(Bindable->GetConstantValue().GetScriptStruct());
					}
					return false;
				});
		}
		// Array elements have a null StructClass and an empty ConstantValue; fall back to the meta tag.
		if (InnerStruct == nullptr)
		{
			InnerStruct = ResolveTypeFromMetaTag<UScriptStruct>(
				InPropertyHandle, UE::UAF::Editor::FBindableValueCustomization::BindableStructTypeMetaKey);
		}
		if (InnerStruct)
		{
			return FAnimNextParamType(EValueType::Struct, EContainerType::None, InnerStruct);
		}
		return FAnimNextParamType();
	}

	if (BindableStruct == FBindableObject::StaticStruct())
	{
		UClass* ObjClass = nullptr;
		if (InPropertyHandle.IsValid())
		{
			InPropertyHandle->EnumerateRawData(
				[&ObjClass](void* RawData, const int32, const int32) -> bool
				{
					if (RawData == nullptr)
					{
						return true;
					}
					ObjClass = static_cast<const FBindableObject*>(RawData)->GetObjectClass();
					return false;
				});
		}
		// Array elements have a null ObjectClass; fall back to the meta tag.
		if (ObjClass == nullptr)
		{
			ObjClass = ResolveTypeFromMetaTag<UClass>(
				InPropertyHandle, UE::UAF::Editor::FBindableValueCustomization::BindableObjectTypeMetaKey);
		}
		return FAnimNextParamType(EValueType::Object, EContainerType::None,
			ObjClass ? ObjClass : UObject::StaticClass());
	}

	return FAnimNextParamType();
}

/**
 * Returns true if the function is bindable: 0 caller-provided inputs, exactly 1 output.
 * Input variable arguments (bIsInputVariable) are excluded -- they are read
 * from system variable storage by the wrapper event, not provided by the caller.
 */
bool IsFunctionBindable(const FRigVMGraphFunctionHeader& InHeader)
{
	int32 InputCount = 0;
	int32 OutputCount = 0;
	for (const FRigVMGraphFunctionArgument& Arg : InHeader.Arguments)
	{
		if (Arg.IsExecuteContext())
		{
			continue;
		}
		if (Arg.bIsInputVariable)
		{
			continue;
		}
		if (Arg.Direction == ERigVMPinDirection::Input)
		{
			InputCount++;
		}
		if (Arg.Direction == ERigVMPinDirection::Output)
		{
			OutputCount++;
		}
	}
	return InputCount == 0 && OutputCount == 1;
}

/**
 * Returns true if the function is bindable and its return type is compatible
 * with InTargetType (supporting promotion/demotion with data loss, e.g. float<->double).
 */
bool IsFunctionCompatibleWithBindableType(const FRigVMGraphFunctionHeader& InHeader, const FAnimNextParamType& InTargetType)
{
	if (!IsFunctionBindable(InHeader))
	{
		return false;
	}
	if (!InTargetType.IsValid())
	{
		return true;
	}
	for (const FRigVMGraphFunctionArgument& Arg : InHeader.Arguments)
	{
		if (!Arg.IsExecuteContext() && !Arg.bIsInputVariable && Arg.Direction == ERigVMPinDirection::Output)
		{
			FRigVMTemplateArgumentType RigVMArgType(Arg.CPPType, Arg.CPPTypeObject.Get());
			FAnimNextParamType ReturnType = FAnimNextParamType::FromRigVMTemplateArgument(RigVMArgType);
			return UE::UAF::FParamUtils::GetCompatibility(InTargetType, ReturnType).IsCompatibleWithDataLoss();
		}
	}
	return false;
}

enum class EFunctionBindingStatus { Valid, FunctionNotFound, ReturnTypeIncompatible };

EFunctionBindingStatus ValidateFunctionBinding(
	const FAnimNextFunctionReference& InFunction,
	const FAnimNextParamType& InTargetType,
	FName* OutResolvedName = nullptr)
{
	const FRigVMGraphFunctionHeader Header = UE::UAF::UncookedOnly::FUtils::ResolveFunctionHeader(InFunction);
	if (!Header.IsValid())
	{
		return EFunctionBindingStatus::FunctionNotFound;
	}
	if (OutResolvedName)
	{
		*OutResolvedName = Header.Name;
	}
	return IsFunctionCompatibleWithBindableType(Header, InTargetType) ? EFunctionBindingStatus::Valid : EFunctionBindingStatus::ReturnTypeIncompatible;
}

} // anonymous namespace

namespace UE::UAF::Editor
{

const FName FBindableValueCustomization::BindableStructTypeMetaKey(TEXT("BindableStructType"));
const FName FBindableValueCustomization::BindableObjectTypeMetaKey(TEXT("BindableObjectType"));

bool FBindableValueCustomization::ShouldApplyPickerTypeFilter(const UScriptStruct* BindableStruct, bool bRequireBinding)
{
	if (BindableStruct == nullptr)
	{
		return true;
	}

	if (!bRequireBinding)
	{
		return true;
	}

	// For polymorphic bindables with RequireBinding, the type discriminator
	// (EnumClass / StructClass / ObjectClass) is set from the picked variable.
	// Filtering the picker by it would lock the user into the first-picked type.
	return BindableStruct != FBindableEnum::StaticStruct()
		&& BindableStruct != FBindableStruct::StaticStruct()
		&& BindableStruct != FBindableObject::StaticStruct();
}

bool FBindableValueCustomization::IsEnumBindableCompatibleVariableType(const FAnimNextParamType& InType)
{
	return InType.GetValueType() == EPropertyBagPropertyType::Enum;
}

void FBindableValueCustomization::CustomizeHeader(
	TSharedRef<IPropertyHandle>      InPropertyHandle,
	FDetailWidgetRow&                InHeaderRow,
	IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	PropertyHandle = InPropertyHandle;
	PropertyUtilities = InCustomizationUtils.GetPropertyUtilities();

	const FProperty*       Property    = PropertyHandle->GetProperty();
	const FStructProperty* StructProp  = CastField<FStructProperty>(Property);
	if (!StructProp)
	{
		return;
	}

	const UScriptStruct* BindableStruct = StructProp->Struct;

	// Element-type restriction for TArray<FBindableStruct>/TArray<FBindableObject>. Array elements are
	// default-constructed (null StructClass/ObjectClass), so the type must come from a property meta tag.
	// HasMetaData/GetMetaData on an element handle transparently reads from the parent array property.
	TagStructClass = ResolveTypeFromMetaTag<UScriptStruct>(PropertyHandle, BindableStructTypeMetaKey);
	TagObjectClass = ResolveTypeFromMetaTag<UClass>(PropertyHandle, BindableObjectTypeMetaKey);

	// For FBindableStruct: read StructClass and auto-initialize ConstantValue via the property system.
	// We must NOT modify raw data directly -- use copy+export+SetValueFromFormattedString so that
	// undo, dirty marking, and OnPropertyChanged callbacks all fire correctly.
	if (BindableStruct == FBindableStruct::StaticStruct())
	{
		bIsBindableStruct = true;
		bool bNeedsInitialization = false;
		// True when StructClass itself must be written (tag-restricted array element), not just ConstantValue.
		bool bNeedsStructClassStamp = false;
		PropertyHandle->EnumerateConstRawData(
			[this, &bNeedsInitialization, &bNeedsStructClassStamp](const void* RawData, const int32, const int32) -> bool
			{
				if (RawData == nullptr)
				{
					return true;
				}
				const FBindableStruct* Bindable = static_cast<const FBindableStruct*>(RawData);
				// Prefer an explicitly-set StructClass (single property, set in the node ctor); otherwise
				// fall back to the meta tag, which also requires stamping StructClass onto the element.
				const UScriptStruct* EffectiveClass = Bindable->GetStructClass();
				if (EffectiveClass == nullptr && TagStructClass != nullptr)
				{
					EffectiveClass = TagStructClass;
					bNeedsStructClassStamp = true;
				}
				if (EffectiveClass)
				{
					ResolvedStructClass = EffectiveClass;
					const FInstancedStruct& Current = Bindable->GetConstantValue();
					if (bNeedsStructClassStamp || !Current.IsValid() || Current.GetScriptStruct() != EffectiveClass)
					{
						bNeedsInitialization = true;
					}
				}
				else if (!Bindable->GetConstantValue().IsValid())
				{
					// No StructClass, no resolvable tag, no constant to infer a type from.
					bHasUnresolvedStructType = true;
				}
				return false;
			});

		if (bHasUnresolvedStructType)
		{
			UE_LOG(LogUAFBindableValue, Error,
				TEXT("FBindableStruct '%s' has no struct type; set one via the node ctor or meta=(BindableStructType=...)."),
				*PropertyHandle->GetProperty()->GetPathName());
		}

		if (bNeedsInitialization)
		{
			FString TextValue;
			PropertyHandle->EnumerateConstRawData(
				[&TextValue, BindableStruct, ResolvedClass = ResolvedStructClass, bNeedsStructClassStamp](const void* RawData, const int32, const int32) -> bool
				{
					if (RawData == nullptr)
					{
						return true;
					}
					const int32 StructSize = BindableStruct->GetStructureSize();

					TArray<uint8> CopyBuf;
					CopyBuf.SetNumUninitialized(StructSize);
					BindableStruct->InitializeStruct(CopyBuf.GetData());
					BindableStruct->CopyScriptStruct(CopyBuf.GetData(), RawData);

					FBindableStruct* Copy = static_cast<FBindableStruct*>(static_cast<void*>(CopyBuf.GetData()));
					if (bNeedsStructClassStamp)
					{
						Copy->SetStructClass(const_cast<UScriptStruct*>(ResolvedClass));
					}
					FInstancedStruct NewValue;
					NewValue.InitializeAs(ResolvedClass);
					Copy->SetConstantValue(MoveTemp(NewValue));

					TArray<uint8> DefaultBuf;
					DefaultBuf.SetNumUninitialized(StructSize);
					BindableStruct->InitializeStruct(DefaultBuf.GetData());

					BindableStruct->ExportText(TextValue, CopyBuf.GetData(), DefaultBuf.GetData(), nullptr, 0, nullptr, true);

					BindableStruct->DestroyStruct(DefaultBuf.GetData());
					BindableStruct->DestroyStruct(CopyBuf.GetData());
					return false;
				});

			PropertyHandle->SetValueFromFormattedString(TextValue);
		}
	}
	// For FBindableObject array elements: stamp ObjectClass from the meta tag so the constant-value
	// object picker (AllowedClass) and the runtime GetValue<T> check are restricted like a single property.
	else if (BindableStruct == FBindableObject::StaticStruct() && TagObjectClass != nullptr)
	{
		bool bNeedsObjectClassStamp = false;
		PropertyHandle->EnumerateConstRawData(
			[&bNeedsObjectClassStamp](const void* RawData, const int32, const int32) -> bool
			{
				if (RawData == nullptr)
				{
					return true;
				}
				bNeedsObjectClassStamp = static_cast<const FBindableObject*>(RawData)->GetObjectClass() == nullptr;
				return false;
			});

		if (bNeedsObjectClassStamp)
		{
			FString TextValue;
			PropertyHandle->EnumerateConstRawData(
				[&TextValue, BindableStruct, ObjectClass = TagObjectClass](const void* RawData, const int32, const int32) -> bool
				{
					if (RawData == nullptr)
					{
						return true;
					}
					const int32 StructSize = BindableStruct->GetStructureSize();

					TArray<uint8> CopyBuf;
					CopyBuf.SetNumUninitialized(StructSize);
					BindableStruct->InitializeStruct(CopyBuf.GetData());
					BindableStruct->CopyScriptStruct(CopyBuf.GetData(), RawData);

					static_cast<FBindableObject*>(static_cast<void*>(CopyBuf.GetData()))->SetObjectClass(const_cast<UClass*>(ObjectClass));

					TArray<uint8> DefaultBuf;
					DefaultBuf.SetNumUninitialized(StructSize);
					BindableStruct->InitializeStruct(DefaultBuf.GetData());

					BindableStruct->ExportText(TextValue, CopyBuf.GetData(), DefaultBuf.GetData(), nullptr, 0, nullptr, true);

					BindableStruct->DestroyStruct(DefaultBuf.GetData());
					BindableStruct->DestroyStruct(CopyBuf.GetData());
					return false;
				});

			PropertyHandle->SetValueFromFormattedString(TextValue);
		}
	}

	bRequireBinding = PropertyHandle->HasMetaData(TEXT("RequireBinding"));

	const FAnimNextParamType TargetParamType = GetBindableParamType(BindableStruct, PropertyHandle);

	// -----------------------------------------------------------------------
	// Shared helpers (captured by value into lambdas below)
	// -----------------------------------------------------------------------

	// Returns true if the first element has an active binding.
	auto HasBinding = [Handle = PropertyHandle]() -> bool
	{
		bool bResult = false;
		Handle->EnumerateConstRawData([&bResult](const void* RawData, const int32, const int32) -> bool
			{
				if (RawData != nullptr)
				{
					bResult = static_cast<const FBindableValueBase*>(RawData)->HasBinding();
					return false; // first only
				}
				return true;
			});
		return bResult;
	};

	// Clears the binding by modifying raw data directly and firing a property change notification.
	// Direct modification is used instead of SetValueFromFormattedString because the latter
	// fails silently for property handles backed by FStructOnScope (e.g. trait properties).
	auto ClearBindingDirect = [](TSharedPtr<IPropertyHandle> Handle)
	{
		const FScopedTransaction Transaction(LOCTEXT("ClearBindingTransaction", "Clear Binding"));
		Handle->NotifyPreChange();
		Handle->EnumerateRawData(
			[](void* RawData, const int32, const int32) -> bool
			{
				if (RawData == nullptr)
				{
					return true;
				}
				static_cast<FBindableValueBase*>(RawData)->ClearBinding();
				return true;
			});
		Handle->NotifyPostChange(EPropertyChangeType::ValueSet);
	};

	// -----------------------------------------------------------------------
	// Collect filter assets from selected objects (context sensitivity)
	// -----------------------------------------------------------------------

	{
		TArray<TWeakObjectPtr<UObject>> Objects;
		if (PropertyUtilities.IsValid())
		{
			Objects = PropertyUtilities->GetSelectedObjects();
		}

		// When the host supplies no property utilities, resolve the owning asset from the handle's outer objects instead.
		if (Objects.IsEmpty() && PropertyHandle.IsValid())
		{
			TArray<UObject*> OuterObjects;
			PropertyHandle->GetOuterObjects(OuterObjects);
			for (UObject* OuterObject : OuterObjects)
			{
				Objects.Add(OuterObject);
			}
		}

		for (const TWeakObjectPtr<UObject>& WeakObject : Objects)
		{
			UObject* Object = WeakObject.Get();
			if (!Object)
			{
				continue;
			}

			if (const UUAFRigVMAsset* Asset = Cast<UUAFRigVMAsset>(Object))
			{
				if (!CurrentRigVMAsset.IsValid())
				{
					CurrentRigVMAsset = Asset;
				}
				FilterAssets.AddUnique(Asset);
			}
			if (const UUAFRigVMAsset* OuterAsset = Object->GetTypedOuter<UUAFRigVMAsset>())
			{
				if (!CurrentRigVMAsset.IsValid())
				{
					CurrentRigVMAsset = OuterAsset;
				}
				FilterAssets.AddUnique(OuterAsset);
			}
		}

		TArray<TWeakObjectPtr<const UUAFRigVMAsset>> ReferencedAssets;
		for (const TWeakObjectPtr<const UUAFRigVMAsset>& WeakAsset : FilterAssets)
		{
			if (const UUAFRigVMAsset* Asset = WeakAsset.Get())
			{
				for (const UUAFRigVMAsset* Referenced : Asset->GetReferencedVariableAssets())
				{
					ReferencedAssets.Add(Referenced);
				}
			}
		}
		FilterAssets.Append(ReferencedAssets);
	}

	// -----------------------------------------------------------------------
	// Build FVariablePickerArgs
	// -----------------------------------------------------------------------

	FVariablePickerArgs PickerArgs;

	if (TargetParamType.IsValid() && ShouldApplyPickerTypeFilter(BindableStruct, bRequireBinding))
	{
		PickerArgs.CompatibleTypes = { TargetParamType };
	}

	// Enum-only gate applied to every FBindableEnum picker. Redundant when
	// CompatibleTypes is populated (RequireBinding=false), load-bearing when it
	// is not (RequireBinding=true): without it, floats and other non-enums
	// would appear in the picker via the empty-CompatibleTypes passthrough in
	// SVariablePicker::IsDirectlyCompatible.
	if (BindableStruct == FBindableEnum::StaticStruct())
	{
		PickerArgs.OnFilterVariableType = FOnFilterVariableType::CreateLambda(
			[](const FAnimNextParamType& InType) -> EFilterVariableResult
			{
				return IsEnumBindableCompatibleVariableType(InType)
					? EFilterVariableResult::Include
					: EFilterVariableResult::Exclude;
			});
	}

	// Helper: sets a binding by modifying raw data directly and firing a property change notification.
	// Direct modification is used instead of SetValueFromFormattedString because the latter
	// fails silently for property handles backed by FStructOnScope (e.g. trait properties).
	// The notification triggers SetOnPropertyValueChangedWithData callbacks which export the
	// full struct value (including binding via custom ExportTextItem) to the RigVM pin.
	auto SetBindingDirect = [](TSharedPtr<IPropertyHandle> Handle, const FUAFPropertyBinding& InBinding)
	{
		const FScopedTransaction Transaction(LOCTEXT("SetBindingTransaction", "Set Binding"));
		Handle->NotifyPreChange();
		Handle->EnumerateRawData(
			[&InBinding](void* RawData, const int32, const int32) -> bool
			{
				if (RawData == nullptr)
				{
					return true;
				}
				static_cast<FBindableValueBase*>(RawData)->SetBinding(InBinding);
				return true;
			});
		Handle->NotifyPostChange(EPropertyChangeType::ValueSet);
	};

	// Write a Variable binding.
	PickerArgs.OnVariablePicked = FOnVariablePicked::CreateLambda(
		[this, SetBindingDirect, BindableStruct](const FAnimNextSoftVariableReference& SoftRef, const FAnimNextParamType& Type)
		{
			// For FBindableEnum, update EnumClass on the raw data BEFORE the notify from
			// SetBindingDirect fires. This way any owner-level sync (e.g.
			// FUAFEnumCompareCondition::PostEditNodeChangeChainProperty) sees the new
			// enum class when it runs off our NotifyPostChange.
			if (BindableStruct == FBindableEnum::StaticStruct() && Type.IsValid())
			{
				UEnum* PickedEnum = const_cast<UEnum*>(Cast<UEnum>(Type.GetValueTypeObject()));
				if (PickedEnum)
				{
					PropertyHandle->EnumerateRawData(
						[PickedEnum](void* RawData, const int32, const int32) -> bool
						{
							if (RawData == nullptr)
							{
								return true;
							}
							static_cast<FBindableEnum*>(RawData)->SetEnumClass(PickedEnum);
							return true;
						});
				}
			}

			FUAFPropertyBinding NewBinding;
			NewBinding.SourceType     = EUAFBindingSourceType::Variable;
			NewBinding.SourceVariable = FAnimNextVariableReference(SoftRef);
			SetBindingDirect(PropertyHandle, NewBinding);
				
			// Refresh to allow the binding widget alignment to change correctly 	 	
			// and so siblings whose EnumClass was synced by the
			// owner's PostEditNodeChangeChainProperty pick up the new combo enum.
			if (PropertyUtilities.IsValid())
			{
				PropertyUtilities->RequestForceRefresh();
			}
		});

	// Write a SubProperty binding.
	PickerArgs.OnSubPropertyVariablePicked = FOnSubPropertyVariablePicked::CreateLambda(
		[this, SetBindingDirect](
			const FAnimNextSoftVariableReference& TopVarRef,
			const TArray<FName>&                  SubPropertyPath,
			const FAnimNextParamType& /*LeafType*/)
		{
			FUAFPropertyBinding NewBinding;
			NewBinding.SourceType     = EUAFBindingSourceType::SubProperty;
			NewBinding.SourceVariable = FAnimNextVariableReference(TopVarRef);
			for (const FName& Seg : SubPropertyPath)
			{
				NewBinding.SubPropertyPath.AddPathSegment(Seg);
			}
			SetBindingDirect(PropertyHandle, NewBinding);

			FSlateApplication::Get().DismissAllMenus();

			// Refresh to allow the binding widget alignment to change correctly 		
			if (PropertyUtilities.IsValid())
			{
				PropertyUtilities->RequestForceRefresh();
			}
		});

	// -----------------------------------------------------------------------
	// Context sensitivity
	// -----------------------------------------------------------------------

	if (FilterAssets.Num() > 0)
	{
		OnIsContextSensitiveDelegate = FOnIsContextSensitive::CreateLambda([this]() -> bool
		{
			return bIsContextSensitive;
		});

		PickerArgs.OnIsContextSensitive = &OnIsContextSensitiveDelegate;

		PickerArgs.OnContextSensitivityChanged = FOnContextSensitivityChanged::CreateLambda(
			[this](bool bInIsContextSensitive)
			{
				bIsContextSensitive = bInIsContextSensitive;
			});

		PickerArgs.OnGetIncludeExcludeFilter = FOnGetIncludeExcludeFilter::CreateLambda(
			[this](EAnimNextExportedVariableFlags& OutFlagInclusionFilter, EAnimNextExportedVariableFlags& OutFlagExclusionFilter)
			{
				if (bIsContextSensitive && FilterAssets.Num() > 0)
				{
					OutFlagInclusionFilter = EAnimNextExportedVariableFlags::Declared;
					OutFlagExclusionFilter = EAnimNextExportedVariableFlags::Referenced;
				}
				else
				{
					OutFlagInclusionFilter = EAnimNextExportedVariableFlags::Declared | EAnimNextExportedVariableFlags::Public;
					OutFlagExclusionFilter = EAnimNextExportedVariableFlags::Referenced;
				}
			});

		PickerArgs.OnFilterVariable = FOnFilterVariable::CreateLambda(
			[this](const FAnimNextSoftVariableReference& InVariableReference) -> EFilterVariableResult
			{
				if (!bIsContextSensitive || FilterAssets.Num() == 0)
				{
					return EFilterVariableResult::Include;
				}
				for (const TWeakObjectPtr<const UUAFRigVMAsset>& WeakFilterAsset : FilterAssets)
				{
					if (const UUAFRigVMAsset* FilterAsset = WeakFilterAsset.Get())
					{
						if (InVariableReference.GetSoftObjectPath() == FSoftObjectPath(FilterAsset))
						{
							return EFilterVariableResult::Include;
						}
					}
				}
				return EFilterVariableResult::Exclude;
			});
	}

	// -----------------------------------------------------------------------
	// Build row: [ConstantValue (hidden when bound)] [SComboButton + SVariablePicker] [x]
	// -----------------------------------------------------------------------

	ConstantValueHandle = PropertyHandle->GetChildHandle(FName("ConstantValue"));

	TSharedRef<SWidget> ConstantWidget = SNullWidget::NullWidget;
	if (ConstantValueHandle.IsValid())
	{
		// Forwards any property level meta data to the constant value (meta = .. on UPROPERTY) 
		if (const FProperty* OuterProperty = PropertyHandle->GetMetaDataProperty())
		{
			if (const TMap<FName, FString>* MetaDataMap = OuterProperty->GetMetaDataMap())
			{
				for (const TPair<FName, FString>& Entry : *MetaDataMap)
				{
					ConstantValueHandle->SetInstanceMetaData(Entry.Key, Entry.Value);
				}
			}
		}

		// Forwards any runtime level meta data overrides on the property to the constant value 
		if (const TMap<FName, FString>* InstanceMap = PropertyHandle->GetInstanceMetaDataMap())
		{
			for (const TPair<FName, FString>& Entry : *InstanceMap)
			{
				ConstantValueHandle->SetInstanceMetaData(Entry.Key, Entry.Value);
			}
		}
		
		UEnum* EnumClass = nullptr;
		if (BindableStruct == FBindableEnum::StaticStruct())
		{
			PropertyHandle->EnumerateRawData([&EnumClass](void* RawData, const int32, const int32) -> bool
			{
				if (RawData == nullptr)
				{
					return true;
				}
				EnumClass = static_cast<const FBindableEnum*>(RawData)->GetEnumClass();
				return false;
			});
		}

		if (EnumClass)
		{
			// ContentPadding + Font match the tight vertical size and text size of the
			// generic UENUM property editor row (e.g. EUAFEqualityOperator) so sibling
			// rows align. SEnumComboBox otherwise defaults to the 10pt Slate font,
			// which is larger than the 9pt PropertyWindow.NormalFont used by details.
			ConstantWidget = SNew(SEnumComboBox, EnumClass)
				.ContentPadding(FMargin(2.f, 0.f))
				.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
				.CurrentValue_Lambda([Handle = ConstantValueHandle]() -> int32
				{
					int32 Value = 0;
					Handle->GetValue(Value);
					return Value;
				})
				.OnEnumSelectionChanged_Lambda([Handle = PropertyHandle, StructType = BindableStruct](int32 NewValue, ESelectInfo::Type)
				{
					// Use copy+export+SetValueFromFormattedString on the parent handle so
					// the value change and pin default text update happen atomically.
					// Direct SetValue on the child handle gets overwritten by the workspace
					// re-importing the old pin default text during the change notification.
					FString TextValue;
					Handle->EnumerateConstRawData(
						[&TextValue, NewValue, StructType](const void* RawData, const int32, const int32) -> bool
						{
							if (RawData == nullptr)
							{
								return true;
							}
							const int32 StructSize = StructType->GetStructureSize();

							TArray<uint8> CopyBuf;
							CopyBuf.SetNumUninitialized(StructSize);
							StructType->InitializeStruct(CopyBuf.GetData());
							StructType->CopyScriptStruct(CopyBuf.GetData(), RawData);
							static_cast<FBindableEnum*>(static_cast<void*>(CopyBuf.GetData()))->SetConstantValue(NewValue);

							StructType->ExportText(TextValue, CopyBuf.GetData(), CopyBuf.GetData(), nullptr, 0, nullptr, /*bAllowNativeOverride=*/true);

							StructType->DestroyStruct(CopyBuf.GetData());
							return false;
						});

					Handle->SetValueFromFormattedString(TextValue);
				});
		}
		else if (bIsBindableStruct && ResolvedStructClass)
		{
			// FBindableStruct with known type: show type name label; child properties exposed in CustomizeChildren
			ConstantWidget = SNew(STextBlock)
				.Text(ResolvedStructClass->GetDisplayNameText());
		}
		else if (bIsBindableStruct && bHasUnresolvedStructType)
		{
			// No struct type could be resolved -- show a short error (full guidance is logged once above).
			ConstantWidget = SNew(STextBlock)
				.Text(LOCTEXT("BindableStructNoType", "No struct type"))
				.ColorAndOpacity(FLinearColor::Red)
				.ToolTipText(LOCTEXT("BindableStructNoTypeTooltip",
					"This FBindableStruct has no struct type. Set one via the owning node's constructor "
					"or the meta=(BindableStructType=\"...\") tag. See the log for details."));
		}
		else if (BindableStruct == FBindableObject::StaticStruct())
		{
			UClass* ObjClass = nullptr;
			PropertyHandle->EnumerateRawData([&ObjClass](void* RawData, const int32, const int32) -> bool
			{
				if (RawData == nullptr)
				{
					return true;
				}
				ObjClass = static_cast<const FBindableObject*>(RawData)->GetObjectClass();
				return false;
			});

			// Array elements fall back to the meta-tag class (TagObjectClass) when ObjectClass is null.
			if (ObjClass == nullptr && TagObjectClass != nullptr)
			{
				ObjClass = const_cast<UClass*>(TagObjectClass);
			}

			const bool bShowThumbnail = !PropertyHandle->HasMetaData(TEXT("DisplayThumbnail")) || PropertyHandle->GetBoolMetaData(TEXT("DisplayThumbnail"));
			ConstantWidget = SNew(SObjectPropertyEntryBox)
				.PropertyHandle(ConstantValueHandle)
				.AllowedClass(ObjClass ? ObjClass : UObject::StaticClass())
				.DisplayThumbnail(bShowThumbnail);
		}
		else if (BindableStruct == FBindableTransform::StaticStruct())
		{
			bIsBindableTransform = true;
		}
		else
		{
			ConstantWidget = ConstantValueHandle->CreatePropertyValueWidgetWithCustomization(nullptr);
		}
	}

	// When the constant value changes through the widget, also notify the parent FBindableXxx
	// handle. This ensures that external callbacks (e.g. trait pin default update) that are
	// registered on the parent handle see the change and export the full struct value.
	if (ConstantValueHandle.IsValid())
	{
		// The constant value property node can outlive the details customization (e.g. on force refresh)
		// so capturing raw 'this' with a non-shared pointer based delegate could lead to accessing freed memory
		ConstantValueHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateSPLambda(this, [this]()
		{
			PropertyHandle->NotifyPreChange();
			PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		}));
	}

	// Validate function binding once at widget creation time (not per-frame).
	// Also resolve the current display name from GUID (handles function renames).
	EFunctionBindingStatus CachedFunctionStatus = EFunctionBindingStatus::Valid;
	FName CachedFunctionDisplayName;
	PropertyHandle->EnumerateConstRawData(
		[&CachedFunctionStatus, &CachedFunctionDisplayName, TargetParamType](const void* RawData, const int32, const int32) -> bool
		{
			if (RawData == nullptr)
			{
				return true;
			}
			const FBindableValueBase* Base = static_cast<const FBindableValueBase*>(RawData);
			if (const FUAFPropertyBinding* Binding = Base->GetBinding())
			{
				if (Binding->SourceType == EUAFBindingSourceType::Function && !Binding->SourceFunction.IsNone())
				{
					CachedFunctionStatus = ValidateFunctionBinding(Binding->SourceFunction, TargetParamType, &CachedFunctionDisplayName);
				}
			}
			return false;
		});

	InHeaderRow
	.NameContent()
	[
		PropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		SNew(SHorizontalBox)
		// Constant value editor -- hidden when binding is required or when bound.
		// FillContentWidth so the constant value shrinks when space is limited,
		// ensuring the binding picker lozenges remain visible.
		+ SHorizontalBox::Slot()
		.FillContentWidth(1.f)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.Clipping(EWidgetClipping::ClipToBounds)
			.MinDesiredWidth(150.f)
			.Visibility_Lambda([HasBinding, bRequiresBinding = bRequireBinding]() -> EVisibility
			{
				return (bRequiresBinding || HasBinding()) ? EVisibility::Collapsed : EVisibility::Visible;
			})
			[
				ConstantWidget
			]
		]

		// Binding picker combo (tabbed: Variables | Functions).
		// When binding is required it uses the standard combo style otherwise it uses a compact borderless style instead
		// When the binding is either required or bound it fills the full width
		// FillContentWidth so both slots shrink proportionally when space is limited.
		// MinWidth ensures the lozenges are never fully squeezed out.
		+ SHorizontalBox::Slot()
		.FillContentWidth(1.f)
		.MinWidth(40.f)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.HAlign(bRequireBinding || HasBinding() ? HAlign_Fill : HAlign_Right)
			[
				SNew(SComboButton)
				.ComboButtonStyle(FAppStyle::Get(), bRequireBinding ? "ComboButton" : "SimpleComboButton")
				.ToolTipText_Lambda([Handle = PropertyHandle]() -> FText
				{
					FText Result;
					Handle->EnumerateConstRawData(
						[&Result](const void* RawData, const int32, const int32) -> bool
						{
							if (RawData == nullptr)
							{
								return true;
							}
							const FBindableValueBase* Base = static_cast<const FBindableValueBase*>(RawData);
							const FUAFPropertyBinding* PropertyBinding = Base->GetBinding();
							if (!PropertyBinding)
							{
								return false;
							}

							TStringBuilder<256> Builder;

							if (PropertyBinding->SourceType == EUAFBindingSourceType::Function && !PropertyBinding->SourceFunction.IsNone())
							{
								Builder.Append(TEXT("Function: "));
								Builder.Append(PropertyBinding->SourceFunction.GetEventName().ToString());
								if (const UObject* Asset = PropertyBinding->SourceFunction.GetObject())
								{
									Builder.Append(TEXT("\nAsset: "));
									Builder.Append(Asset->GetPathName());
								}
							}
							else if (!PropertyBinding->SourceVariable.IsNone())
							{
								Builder.Append(TEXT("Variable: "));
								Builder.Append(PropertyBinding->SourceVariable.GetName().ToString());
								if (PropertyBinding->SourceType == EUAFBindingSourceType::SubProperty
									&& PropertyBinding->SubPropertyPath.NumSegments() > 0)
								{
									Builder.Append(TEXT("."));
									Builder.Append(PropertyBinding->SubPropertyPath.ToString());
								}
								if (const UObject* Asset = PropertyBinding->SourceVariable.GetObject())
								{
									Builder.Append(TEXT("\nAsset: "));
									Builder.Append(Asset->GetPathName());
								}
							}

							Result = FText::FromString(Builder.ToString());
							return false;
						});
					return Result;
				})
				.ButtonContent()
				[
					SNew(SHorizontalBox)
					// Binding Image 
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Center)
					.Padding(0.f, 2.f, 2.f, 2.f)
					[
						SNew(SImage)
						.Image_Lambda([Handle = PropertyHandle, TargetParamType, CachedFunctionStatus]() -> const FSlateBrush*
						{
							bool bIsFunctionBinding = false;
							Handle->EnumerateConstRawData(
								[&bIsFunctionBinding](const void* RawData, const int32, const int32) -> bool
								{
									if (RawData != nullptr)
									{
										const FBindableValueBase* Base = static_cast<const FBindableValueBase*>(RawData);
										if (const FUAFPropertyBinding* PropertyBinding = Base->GetBinding())
										{
											bIsFunctionBinding = PropertyBinding->SourceType == EUAFBindingSourceType::Function && !PropertyBinding->
												SourceFunction.IsNone();
										}
										return false;
									}
									return true;
								});
							if (bIsFunctionBinding)
							{
								if (CachedFunctionStatus != EFunctionBindingStatus::Valid)
								{
									return FAppStyle::GetBrush(TEXT("Icons.WarningWithColor"));
								}
								return FAppStyle::GetBrush(TEXT("GraphEditor.Function_16x"));
							}
							FEdGraphPinType PinType = UE::UAF::UncookedOnly::FUtils::GetPinTypeFromParamType(TargetParamType);
							return FBlueprintEditorUtils::GetIconFromPin(PinType, true);
						})
						.ColorAndOpacity_Lambda([Handle = PropertyHandle, TargetParamType, CachedFunctionStatus]() -> FSlateColor
						{
							bool bIsFunctionBinding = false;
							Handle->EnumerateConstRawData(
								[&bIsFunctionBinding](const void* RawData, const int32, const int32) -> bool
								{
									if (RawData == nullptr)
									{
										return true;
									}
									const FBindableValueBase* Base = static_cast<const FBindableValueBase*>(RawData);
									if (const FUAFPropertyBinding* PropertyBinding = Base->GetBinding())
									{
										bIsFunctionBinding = PropertyBinding->SourceType == EUAFBindingSourceType::Function && !PropertyBinding->SourceFunction.IsNone();
									}
									return false;
								});
							if (bIsFunctionBinding && CachedFunctionStatus != EFunctionBindingStatus::Valid)
							{
								return FLinearColor::Red;
							}
							FEdGraphPinType PinType = UE::UAF::UncookedOnly::FUtils::GetPinTypeFromParamType(TargetParamType);
							return GetDefault<UEdGraphSchema_K2>()->GetPinTypeColor(PinType);
						})
					]
					// Bindings text 
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Left)
					.Padding(0.f, 2.f, 0.f, 2.f)
					[
						SNew(STextBlock)
						.TextStyle(&FCoreStyle::Get().GetWidgetStyle<FTextBlockStyle>("SmallText"))
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.Text_Lambda([Handle = PropertyHandle, CachedFunctionStatus, CachedFunctionDisplayName]() -> FText
						{
							FText Result;
							Handle->EnumerateConstRawData(
								[&Result, CachedFunctionStatus, CachedFunctionDisplayName](const void* RawData, const int32, const int32) -> bool
								{
									if (RawData == nullptr)
									{
										return true;
									}
									const FBindableValueBase* Base = static_cast<const FBindableValueBase*>(RawData);
									if (const FUAFPropertyBinding* Binding = Base->GetBinding())
									{
										if (Binding->SourceType == EUAFBindingSourceType::Function && !Binding->SourceFunction.IsNone())
										{
											// Use the resolved name from GUID lookup (handles renames).
											// Fall back to parsing EventName for legacy data without GUID.
											FString Name;
											if (!CachedFunctionDisplayName.IsNone())
											{
												Name = CachedFunctionDisplayName.ToString();
											}
											else
											{
												Name = Binding->SourceFunction.GetEventName().ToString();
												Name.RemoveFromStart(UE::UAF::InternalFunctionPrefix);
											}

											if (CachedFunctionStatus == EFunctionBindingStatus::FunctionNotFound)
											{
												Name += TEXT(" (Missing)");
											}
											else if (CachedFunctionStatus == EFunctionBindingStatus::ReturnTypeIncompatible)
											{
												Name += TEXT(" (Type Mismatch)");
											}
											Result = FText::FromString(Name);
										}
										else if (!Binding->SourceVariable.IsNone())
										{
											FString DisplayName = Binding->SourceVariable.GetName().ToString();
											if (Binding->SourceType == EUAFBindingSourceType::SubProperty
												&& Binding->SubPropertyPath.NumSegments() > 0)
											{
												DisplayName += TEXT(".") + Binding->SubPropertyPath.ToString();
											}
											Result = FText::FromString(DisplayName);
										}
									}
									return false;
								});
							return Result;
						})
					]
				]
				.OnGetMenuContent_Lambda(
					[this, PickerArgs, SetBindingDirect, TargetParamType]() -> TSharedRef<SWidget>
				{
					TSharedRef<SWidgetSwitcher> Switcher = SNew(SWidgetSwitcher);

					// Tab 0: Variables (existing variable picker)
					Switcher->AddSlot()
					[
						SNew(SVariablePicker).Args(PickerArgs)
					];

					// Tab 1: Functions (parameterless function picker, content-only = no nested combo button)
					Switcher->AddSlot()
					[
						SNew(SRigVMFunctionPicker)
						.CurrentAsset(FAssetData(const_cast<UUAFRigVMAsset*>(CurrentRigVMAsset.Get())))
						.AllowNew(false)
						.AllowClear(false)
						.ContentOnly(true)
						.FilterAssets(FilterAssets)
						.IsContextSensitive(bIsContextSensitive)
						.OnFilterFunction_Lambda([TargetParamType](const FRigVMGraphFunctionHeader& InHeader) -> bool
						{
							return IsFunctionCompatibleWithBindableType(InHeader, TargetParamType);
						})
						.OnRigVMFunctionPicked_Lambda(
							[this, Handle = PropertyHandle, SetBindingDirect, WeakAsset = CurrentRigVMAsset]
							(const FRigVMGraphFunctionHeader& InHeader)
						{
							if (!InHeader.IsValid())
							{
								return;
							}

							if (const UUAFRigVMAssetEditorData* EditorData = Cast<UUAFRigVMAssetEditorData>(InHeader.LibraryPointer.GetAssetData().GetAsset()))
							{
								const UUAFRigVMAsset* Asset = UncookedOnly::FUtils::GetAsset<UUAFRigVMAsset>(EditorData);
								FUAFPropertyBinding NewBinding;
								NewBinding.SourceType = EUAFBindingSourceType::Function;
								NewBinding.SourceFunction = FAnimNextFunctionReference::FromHeader(InHeader, Asset);
								SetBindingDirect(Handle, NewBinding);

								// Refresh to allow the binding widget alignment to change correctly
								if (PropertyUtilities.IsValid())
								{
									PropertyUtilities->RequestForceRefresh();
								}
							}
						})
					];

					return SNew(SBox)
						.WidthOverride(400.f)
						.HeightOverride(400.f)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(4.f)
							[
								SNew(SSegmentedControl<int32>)
								.Value(0)
								.OnValueChanged_Lambda([Switcher](int32 Value)
								{
									Switcher->SetActiveWidgetIndex(Value);
								})
								+ SSegmentedControl<int32>::Slot(0)
								.Text(LOCTEXT("VariablesTab", "Variables"))
								+ SSegmentedControl<int32>::Slot(1)
								.Text(LOCTEXT("FunctionsTab", "Functions"))
							]
							+ SVerticalBox::Slot()
							.FillHeight(1.0f)
							[
								Switcher
							]
						];
				})
				]
		]

		// Clear button -- only visible when a binding is active.
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ContentPadding(FMargin(0.0f, 2.0f, 4.0f, 2.0f))
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("ClearBindingTooltip", "Clear Binding"))
			.Visibility_Lambda([HasBinding, bRequireBinding = bRequireBinding]() -> EVisibility
			{
				if (bRequireBinding)
				{
					return EVisibility::Collapsed;
				}
				return HasBinding() ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.OnClicked_Lambda([Handle = PropertyHandle, ClearBindingDirect, WeakPropertyUtils = PropertyUtilities.ToWeakPtr()]() -> FReply
			{
				ClearBindingDirect(Handle);
				
				// Refresh to allow the binding widget alignment to change correctly 	
				if (const TSharedPtr<IPropertyUtilities> PropertyUtils = WeakPropertyUtils.Pin())
				{
					PropertyUtils->RequestForceRefresh();
				}
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.X"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		]
	];

	// Right-click "Clear Binding" context menu action on the detail row.
	if (!bRequireBinding)
	{
		InHeaderRow.AddCustomContextMenuAction(
			FUIAction(
				FExecuteAction::CreateLambda([Handle = PropertyHandle, ClearBindingDirect, WeakPropertyUtils = PropertyUtilities.ToWeakPtr()]() 
				{ 
					ClearBindingDirect(Handle);
					
					// Refresh to allow the binding widget alignment to change correctly 	
					if (const TSharedPtr<IPropertyUtilities> PropertyUtils = WeakPropertyUtils.Pin())
					{
						PropertyUtils->RequestForceRefresh();
					}
				}),
				FCanExecuteAction::CreateLambda([HasBinding]() { return HasBinding(); })),
			LOCTEXT("ClearBindingAction",        "Clear Binding"),
			LOCTEXT("ClearBindingActionTooltip", "Remove the variable binding from this property"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.X"));
	}
}

void FBindableValueCustomization::CustomizeChildren(
	TSharedRef<IPropertyHandle>      InPropertyHandle,
	IDetailChildrenBuilder&          ChildBuilder,
	IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	// When binding is mandatory, there are no constant-value children to expose.
	if (bRequireBinding)
	{
		return;
	}

	// For FBindableStruct with a known StructClass, expose the inner struct fields directly as children.
	if (bIsBindableStruct && ResolvedStructClass && ConstantValueHandle.IsValid())
	{
		// Lambda to check if binding is active (greyed out when bound).
		auto HasBinding = [Handle = PropertyHandle]() -> bool
		{
			bool bResult = false;
			Handle->EnumerateConstRawData([&bResult](const void* RawData, const int32, const int32) -> bool
			{
				if (RawData == nullptr)
				{
					return true;
				}
				bResult = static_cast<const FBindableValueBase*>(RawData)->HasBinding();
				return false;
			});
			return bResult;
		};

		TSharedRef<FInstancedStructProvider> StructProvider =
			MakeShared<FInstancedStructProvider>(ConstantValueHandle);
		ConstantValueHandle->RemoveChildren();
		TArray<TSharedPtr<IPropertyHandle>> ChildProperties = ConstantValueHandle->AddChildStructure(StructProvider);
		for (const TSharedPtr<IPropertyHandle>& ChildHandle : ChildProperties)
		{
			if (ChildHandle.IsValid())
			{
				ChildBuilder.AddProperty(ChildHandle.ToSharedRef())
					.IsEnabled(TAttribute<bool>::CreateLambda([HasBinding]() { return !HasBinding(); }));
			}
		}
	}
	else if (bIsBindableTransform && ConstantValueHandle.IsValid())
	{
		auto HasBinding = [Handle = PropertyHandle]() -> bool
		{
			bool bResult = false;
			Handle->EnumerateConstRawData([&bResult](const void* RawData, const int32, const int32) -> bool
			{
				if (RawData == nullptr)
				{
					return true;
				}
				bResult = static_cast<const FBindableValueBase*>(RawData)->HasBinding();
				return false;
			});
			return bResult;
		};

		// Iterate children generically -- the property system applies the correct
		// customizations for each sub-property (FVector inline editors, etc.).
		uint32 NumChildren = 0;
		ConstantValueHandle->GetNumChildren(NumChildren);
		for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
		{
			TSharedPtr<IPropertyHandle> ChildHandle = ConstantValueHandle->GetChildHandle(ChildIndex);
			if (ChildHandle.IsValid())
			{
				ChildBuilder.AddProperty(ChildHandle.ToSharedRef())
					.IsEnabled(TAttribute<bool>::CreateLambda([HasBinding]() { return !HasBinding(); }));
			}
		}
	}
	// All other types: intentionally empty -- suppresses ConstantValue and Binding as separate child rows.
}

} // namespace UE::UAF::Editor

#undef LOCTEXT_NAMESPACE
