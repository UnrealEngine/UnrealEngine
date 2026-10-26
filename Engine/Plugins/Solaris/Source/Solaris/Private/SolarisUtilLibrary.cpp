// Copyright Epic Games, Inc. All Rights Reserved.

// Must include its own header first
#include "SolarisUtilLibrary.h"
#include "VerseContentScope.h"
#include "VerseFallbackContentScope.h"
#include "VerseVM/VVMExecutionContext.h"
#include "VerseStm.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SolarisUtilLibrary)

#if WITH_VERSE_BPVM
#include "UObject/VerseStringProperty.h"
#include "VerseVM/VVMNativeFunction.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VerseVM/VVMVerseStruct.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseClassVarProxy.h"
#include "UObject/PropertyOptional.h"
#include "UObject/ScriptInterface.h"
#include "PropertyReference.h"
#include "VerseFunctionReport.h"
#include "VerseValue.h"
#include "VerseString.h"
#include "VerseVM/VBPVMDynamicProperty.h"
#include "VerseRuntimeType.h"
#include "UObject/Script.h"
#include "UObject/ObjectInstancingGraph.h"
#include "UObject/UObjectThreadContext.h"
#include "Math/UnrealMathUtility.h"
#include "AutoRTFM.h"
#include "VerseProfilingLibrary.h"
#include "SolarisCVars.h"
#include "VerseNativeCVars.h"
#include "uLang/Common/Common.h"


#include "IVersePredictsModule.h"
#include "SolarisModule.h"

namespace {
using FPropertyProperty = TProperty<FProperty*, FProperty>;

using FOptionalPropertyProperty = TProperty<FOptionalProperty*, FProperty>;
}

DEFINE_FUNCTION(USolarisUtilLibrary::execIsNonNullObject)
{
	P_GET_OBJECT(UObject, Object);
	P_FINISH;
	*(bool*)RESULT_PARAM = !!Object;
}

DEFINE_FUNCTION(USolarisUtilLibrary::execHasInterface)
{
	P_GET_OBJECT(UObject, Object);
	P_GET_OBJECT(UVerseClass, InterfaceClass);
	P_FINISH;

	UVerseClass* Class = Cast<UVerseClass>(Object->GetClass());
	bool bHasInterface = false;
	if (Class)
	{
		bHasInterface = Class->ImplementsInterface(InterfaceClass);
	}

	*(bool*)RESULT_PARAM = bHasInterface;
}

DEFINE_FUNCTION(USolarisUtilLibrary::execDynamicCastClassOrInterfaceType)
{
	P_GET_OBJECT(UObject, Object);
	P_GET_OBJECT(UObject, TargetClassObj);
	P_FINISH;

	UObject* ResultObject = nullptr;

	UClass* TargetClassType = CastChecked<UClass>(TargetClassObj);

	if (Object && TargetClassType)
	{
		if (TargetClassType->HasAnyClassFlags(CLASS_Interface)
			? Object->GetClass()->ImplementsInterface(TargetClassType)
			: Object->IsA(TargetClassType))
		{
			ResultObject = Object;
		}
	}

	*(UObject**)RESULT_PARAM = ResultObject;
}

DEFINE_FUNCTION(USolarisUtilLibrary::execMakeOptionFromValue)
{
	P_GET_OBJECT(FOptionalProperty, OptionProperty); // This is really an FOptionalProperty
	void* ResultValuePointer = OptionProperty->MarkSetAndGetInitializedValuePointerToReplace(RESULT_PARAM);
	Stack.StepCompiledIn<FProperty>(ResultValuePointer); // This argument's type is really the value type of the option
	P_FINISH;
}

DEFINE_FUNCTION(USolarisUtilLibrary::execMakeUnsetOption)
{
	P_GET_OBJECT(FOptionalProperty, OptionProperty);
	P_FINISH;
	OptionProperty->ClearValue(RESULT_PARAM);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execIsOptionSet)
{
	Stack.StepCompiledIn<FOptionalProperty>(nullptr); // This argument's type is really an option
	P_FINISH;

	FOptionalProperty* OptionProperty = CastFieldChecked<FOptionalProperty>(Stack.MostRecentProperty);
	void* OptionAddr = Stack.MostRecentPropertyAddress;
 	auto* Proxy = CVerseClassVarProxy::FindProxyOf(OptionAddr);
	*reinterpret_cast<bool*>(RESULT_PARAM) =
		Proxy
		? (!Proxy->IsInvoked() || OptionProperty->IsSet(Proxy->GetResultAddress()))
		: OptionProperty->IsSet(OptionAddr);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execGetOptionValue)
{
	Stack.StepCompiledIn<FOptionalProperty>(nullptr); // This argument's type is really an option
	P_FINISH;

	FOptionalProperty* OptionProperty = CastFieldChecked<FOptionalProperty>(Stack.MostRecentProperty);
	void* OptionAddr = Stack.MostRecentPropertyAddress;

	auto* Proxy = CVerseClassVarProxy::FindProxyOf(OptionAddr);
	if (Proxy)
	{
		OptionAddr = Proxy->GetResultAddress();
	}

	if (RESULT_PARAM)
	{
		OptionProperty->GetValueProperty()->CopyCompleteValue(RESULT_PARAM, OptionAddr); // Return value type
		if (Proxy)
		{
			Proxy->MapTo(RESULT_PARAM);
		}
	}
	Stack.MostRecentProperty = OptionProperty->GetValueProperty();
	Stack.MostRecentPropertyAddress = reinterpret_cast<uint8*>(OptionAddr);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execReplaceOptionValue)
{
	PARAM_PASSED_BY_VAL_ZEROED(ResultProperty, FOptionalPropertyProperty, FOptionalProperty*);
	Stack.StepCompiledIn<FOptionalProperty>(nullptr);
	FOptionalProperty* OptionProperty = CastFieldChecked<FOptionalProperty>(Stack.MostRecentProperty);
	if (OptionProperty->IsSet(Stack.MostRecentPropertyAddress))
	{
		void* ResultValue = ResultProperty->MarkSetAndGetInitializedValuePointerToReplace(RESULT_PARAM);
		Stack.StepCompiledIn<FProperty>(ResultValue);
	}
	else
	{
		Stack.StepCompiledIn<FProperty>(nullptr);
		ResultProperty->ClearValue(RESULT_PARAM);
	}
	P_FINISH;
}

DEFINE_FUNCTION(USolarisUtilLibrary::execReferenceIsValid)
{
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.MostRecentProperty = nullptr;
	FReferencePropertyValue ReferenceProperty;
	FMemory::Memzero(ReferenceProperty);
	Stack.Step(Stack.Object, &ReferenceProperty);

	P_FINISH;

	auto Proxy = CVerseClassVarProxy::FindProxyOf(ReferenceProperty.PropertyAddress);
	*reinterpret_cast<bool*>(RESULT_PARAM) =
		Proxy || ((ReferenceProperty.Property != nullptr) && (ReferenceProperty.PropertyAddress != nullptr));
}

DEFINE_FUNCTION(USolarisUtilLibrary::execDestroyClassVarProxy)
{
	P_GET_PROPERTY(FIntProperty, bPassResultThrough);

	Stack.MostRecentProperty = nullptr;
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.Step(Stack.Object, (bPassResultThrough && RESULT_PARAM) ? RESULT_PARAM : nullptr);
	P_FINISH;

	auto* Proxy = CVerseClassVarProxy::FindProxyOf(Stack.MostRecentPropertyAddress);
	if (!Proxy)
	{
		return;
	}

	if (bPassResultThrough && RESULT_PARAM)
	{
		Proxy->CopyResultTo(RESULT_PARAM);
	}
	CVerseClassVarProxy::Delete(Proxy);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execAddressof)
{
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.MostRecentProperty = nullptr;
	Stack.StepCompiledIn<FProperty>(nullptr);
	P_FINISH;
	FReferencePropertyHelper ResultHelper;
	ResultHelper.Set(RESULT_PARAM, Stack.MostRecentProperty, Stack.MostRecentPropertyAddress);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execResetStruct)
{
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.MostRecentProperty = nullptr;
	Stack.StepCompiledIn<FStructProperty>(nullptr);
	P_FINISH;
	const UScriptStruct* Struct = CastFieldChecked<FStructProperty>(Stack.MostRecentProperty)->Struct;
	Struct->DestroyStruct(Stack.MostRecentPropertyAddress);
	Struct->InitializeStruct(Stack.MostRecentPropertyAddress);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execDereference)
{
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.MostRecentProperty = nullptr;

	Stack.StepCompiledIn<FReferenceProperty>(nullptr);
	FReferencePropertyValue* ReferenceProperty = reinterpret_cast<FReferencePropertyValue*>(Stack.MostRecentPropertyAddress);

	P_FINISH;

	auto* Proxy = ReferenceProperty ? CVerseClassVarProxy::FindProxyOf(ReferenceProperty) : nullptr;
	if (Proxy)
	{
		ULANG_ASSERT(ReferenceProperty);
		Proxy->SetResultType(ReferenceProperty->Property);
		Stack.MostRecentProperty = ReferenceProperty->Property;
		Stack.MostRecentPropertyAddress = Proxy->GetResultAddress();

		if (RESULT_PARAM)
		{
			Proxy->MapTo(RESULT_PARAM);
			ReferenceProperty->Property->CopyCompleteValueToScriptVM(RESULT_PARAM, Stack.MostRecentPropertyAddress);
		}

		return;
	}

	if (ReferenceProperty != nullptr)
	{
		if (RESULT_PARAM)
		{
			ReferenceProperty->Property->CopyCompleteValueToScriptVM(RESULT_PARAM, ReferenceProperty->PropertyAddress);
		}

		Stack.MostRecentProperty = ReferenceProperty->Property;
		Stack.MostRecentPropertyAddress = ReferenceProperty->PropertyAddress;

		// these references aren't reused after they're dereferenced, so
		// clear the source reference value so we don't have to worry about 
		// dangling pointers and GC implications
		FMemory::Memzero(*ReferenceProperty);
	}
}

void BlockFunctionCallHelper(UObject* TargetObject, UClass* CurrentClass, UClass* AncestorClass, FFrame& Stack, RESULT_DECL)
{
	if (CurrentClass == AncestorClass)
	{
		return;
	}

	UVerseClass* SuperClass = Cast<UVerseClass>(CurrentClass->GetSuperClass());
	if (SuperClass)
	{
		BlockFunctionCallHelper(TargetObject, SuperClass, AncestorClass, Stack, RESULT_PARAM);
	}

	static FName BlockName("$Block");
	if (UFunction* BlockFunction = CurrentClass->FindFunctionByName(BlockName, EIncludeSuperFlag::ExcludeSuper))
	{
		// Call $Block without parameters
		TargetObject->ProcessEvent(BlockFunction, nullptr);
	}
}

// call any $Block functions in order from AncestorClass to Target->Class
DEFINE_FUNCTION(USolarisUtilLibrary::execCallBlockFunctions)
{
	P_GET_OBJECT(UObject, TargetObject);
	P_GET_OBJECT(UObject, AncestorClassObject);
	P_FINISH;
	
	BlockFunctionCallHelper(TargetObject, TargetObject->GetClass(), Cast<UClass>(AncestorClassObject), Stack, RESULT_PARAM);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execValidate)
{
	FProperty* ValueProperty = nullptr;
	Stack.Step(Stack.Object, &ValueProperty);
	// Pass the argument right through
	Stack.Step(Stack.Object, RESULT_PARAM);
	P_FINISH;

	if (!ValueProperty)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, TEXT("NULL property argument passed into Validate()."));
		return;
	}

	ValidateInternal(ValueProperty, RESULT_PARAM);
}

bool USolarisUtilLibrary::ValidateInternal(FProperty* Property, const void* Data)
{
	if (!Data)
	{
		return true;
	}

	ensure(Property->ArrayDim == 1); // Verse doesn't generate static arrays so this should always hold

	if (FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
	{
		if (ObjectProperty->HasAnyPropertyFlags(CPF_NonNullable))
		{
			const TObjectPtr<UObject>& ObjectPtr = *reinterpret_cast<const TObjectPtr<UObject>*>(Data);
			if (VersePredicts().ClientShouldAbortOnAccessOf(ObjectPtr))
			{
				VersePredicts().ClientAbortCurrentPredictsContext();
				return false;
			}
			else if (!ObjectPtr)
			{
				RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, TEXT("Attempt to read a NULL value from `%s`."), *Property->GetName());
				return false;
			}
		}
	}
	else if (FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
	{
		if (const void* ValueData = OptionalProperty->GetValuePointerForReadIfSet(Data))
		{
			if (!ValidateInternal(OptionalProperty->GetValueProperty(), ValueData))
			{
				return false;
			}
		}
	}
	else if (FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
	{
		FScriptArrayHelper ArrayHelper(ArrayProperty, Data);
		for (int32 Index = 0; Index < ArrayHelper.Num(); ++Index)
		{
			if (!ValidateInternal(ArrayProperty->Inner, ArrayHelper.GetElementPtr(Index)))
			{
				return false;
			}
		}
	}
	else if (FMapProperty* MapProperty = CastField<FMapProperty>(Property))
	{
		FScriptMapHelper MapHelper(MapProperty, Data);
		for (int32 Index = 0; Index < MapHelper.Num(); ++Index)
		{
			if (!ValidateInternal(MapProperty->KeyProp, MapHelper.GetKeyPtr(Index))
				|| !ValidateInternal(MapProperty->ValueProp, MapHelper.GetValuePtr(Index)))
			{
				return false;
			}
		}
	}
	else if (FStructProperty* StructProperty = CastField<FStructProperty>(Property))
	{
		if (StructProperty->Struct->IsA<UVerseStruct>())
		{
			for (TFieldIterator<FProperty> PropertyIt(StructProperty->Struct); PropertyIt; ++PropertyIt)
			{
				if (!ValidateInternal(*PropertyIt, PropertyIt->ContainerPtrToValuePtr<void>(Data)))
				{
					return false;
				}
			}
		}
	}
	else if (FVerseDynamicProperty* DynamicProperty = CastField<FVerseDynamicProperty>(Property))
	{
		if (!UE::Verse::FRuntimeTypeDynamic::Get().IsValid(Data))
		{
			TUtf8StringBuilder<64> Builder;
			UE::Verse::FRuntimeTypeDynamic::Get().AppendDiagnosticString(Builder, Data, 0);
			RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, TEXT("Attempt to read an invalid value from `%s`: %hs"), *Property->GetName(), *Builder);
			return false;
		}
	}

	return true;
}

static void EnsureValidFunction(const FVerseFunction& Function, FFrame& Stack)
{
	if (Function.IsValid())
	{
		return;
	}
	
	TUtf8StringBuilder<64> Builder;
	Function.AppendDiagnosticString(Builder, 0);
	FString FunctionDebugFString = FString(MoveTemp(Builder));

	FString CallerFullName = Stack.Node->GetFullName();
	if (Stack.MostRecentProperty)
	{
		FString PropertyFullName = Stack.MostRecentProperty->GetFullName();
		ensureAlwaysMsgf(
			false,
			TEXT("Attempting to call invalid function %s contained in %s from %s"),
			*FunctionDebugFString,
			*PropertyFullName,
			*CallerFullName);
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(
			::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidFunctionCall,
			TEXT("Attempting to call invalid function %s contained in %s from %s"),
			*FunctionDebugFString,
			*PropertyFullName,
			*CallerFullName);
	}
	else
	{
		ensureAlwaysMsgf(
			false,
			TEXT("Attempting to call invalid function %s from %s"),
			*FunctionDebugFString,
			*CallerFullName);
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(
			::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidFunctionCall,
			TEXT("Attempting to call invalid function %s from %s"),
			*FunctionDebugFString,
			*CallerFullName);
	}
}

DEFINE_FUNCTION(USolarisUtilLibrary::execCallClassVarProxyGetter)
{
	void* PropAddr = Stack.MostRecentPropertyAddress;

	Stack.Step(Stack.Object, RESULT_PARAM);
	P_FINISH;

	auto* Proxy = CVerseClassVarProxy::FindProxyOf(Stack.MostRecentPropertyAddress);
	if (!Proxy)
	{
		return;
	}

	Proxy->MapTo(PropAddr);
	if (!Proxy->Invoke())
	{
		CVerseClassVarProxy::Delete(Proxy);
		return;
	}

	if (RESULT_PARAM)
	{
		Proxy->CopyResultTo(RESULT_PARAM);
	}
}

DEFINE_FUNCTION(USolarisUtilLibrary::execCallClassVarProxySetter)
{
	void* PropAddr = Stack.MostRecentPropertyAddress;

	Stack.MostRecentProperty = nullptr;
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.Step(Stack.Object, nullptr);

	if (Stack.bAbortingExecution)
	{
		return;
	}

	// read RHS type
	FProperty* RHSType = nullptr;
	Stack.Step(Stack.Object, &RHSType);

	auto* Proxy = CVerseClassVarProxy::FindProxyOf(Stack.MostRecentPropertyAddress);
	if (!Proxy)
	{
		// no proxy; write the value directly

		::Verse::Stm::StmSave(Stack.MostRecentProperty, Stack.MostRecentPropertyAddress, false);

		PropAddr = Stack.MostRecentPropertyAddress;

		// evaluate RHS
		Stack.Step(Stack.Object, PropAddr);
		P_FINISH;

		return;
	}

	void* RHSData = Proxy->SetSetterRHS(RHSType);

	// get RHS value
	Stack.Step(Stack.Object, RHSData);
	P_FINISH;

	if (!Proxy->Invoke())
	{
		CVerseClassVarProxy::Delete(Proxy);
		return;
	}

	Proxy->MapTo(PropAddr);

	if (RESULT_PARAM)
	{
		Proxy->CopyResultTo(RESULT_PARAM);
	}
}

DEFINE_FUNCTION(USolarisUtilLibrary::execDidClassVarProxyCallSucceed)
{
	Stack.MostRecentProperty = nullptr;
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.Step(Stack.Object, nullptr);
	P_FINISH;

	auto* Proxy = CVerseClassVarProxy::FindProxyOf(Stack.MostRecentPropertyAddress);
	*reinterpret_cast<bool*>(RESULT_PARAM) = !Proxy || Proxy->DidInvocationSucceed();
}

DEFINE_FUNCTION(USolarisUtilLibrary::execUnsafeCast)
{
	P_GET_PROPERTY_REF(FVerseDynamicProperty, DynamicallyTypedValue);
	P_GET_OBJECT(UObject, Obj);
	P_FINISH;

	if (RESULT_PARAM)
	{
		UE::FDynamicallyTypedValue* Result = static_cast<UE::FDynamicallyTypedValue*>(RESULT_PARAM);
		*Result = DynamicallyTypedValue;
	}
}

static void PredictsGetVar(FFrame& Stack, RESULT_DECL, const bool bIsRef)
{
	// arg1: "any", with an object (or a reference to one) inside

	Stack.MostRecentProperty = nullptr;
	Stack.MostRecentPropertyAddress = nullptr;
	P_GET_PROPERTY(FVerseDynamicProperty, MaybeObjOrRef);

	UObject* Self{};
	{
		using namespace UE::Verse;
		auto& Type = static_cast<FRuntimeType&>(MaybeObjOrRef.GetType());
		if (Type.Kind == FRuntimeType::EKind::Object)
		{
			Self = *static_cast<UObject**>(MaybeObjOrRef.GetDataPointer());
		}
		else if (Type.Kind == FRuntimeType::EKind::Reference)
		{
			auto& RefType = static_cast<UE::Verse::FRuntimeTypeReference&>(Type);
			RETURN_RAISE_VERSE_RUNTIME_ERROR_UNLESS(RefType.GetValueType().Kind == FRuntimeType::EKind::Object,
													ErrRuntime_Internal,
													TEXT("Attempt to look up <predicts> var of non-object reference."));
			Self = *static_cast<UObject**>(RefType.GetPointee(MaybeObjOrRef.GetDataPointer()));
		}
	}
	RETURN_RAISE_VERSE_RUNTIME_ERROR_UNLESS(Self,
											ErrRuntime_Internal,
											TEXT("Attempt to look up <predicts> var of null object."));

	// arg2: field name (string)
	Stack.MostRecentProperty = nullptr;
	Stack.StepCompiledIn<FVerseStringProperty>(nullptr);
	auto* FieldName = reinterpret_cast<const verse::string*>(Stack.MostRecentPropertyAddress);
	RETURN_RAISE_VERSE_RUNTIME_ERROR_UNLESS(FieldName,
											ErrRuntime_Internal,
											TEXT("Attempt to look up <predicts> var with null FieldName."));

	// arg3: explicit type
	P_GET_OBJECT(UStruct, Type);

	FProperty* ValueProperty{};
	Stack.Step(Stack.Object, &ValueProperty);
	RETURN_RAISE_VERSE_RUNTIME_ERROR_UNLESS(ValueProperty,
											ErrRuntime_Internal,
											TEXT("Attempt to look up <predicts> var with null type."));
	P_FINISH;

	// TODO: this is slightly incomplete, because we have two different "kinds" of references; for eg
	// intrinsic ops like +=, we use "bpvm references", but for eg array RefCalls we use
	// FReferenceProperty. the below logic only does "bpvm references", but will have to be updated
	// once <predicts>-vars support arrays.

	VersePredicts().ServerMarkObjectFieldDirty(Self, *FieldName);

	UVerseClass* Class = CastChecked<UVerseClass>(Self->GetClass());
	const FPredictsVarInfo* VarInfo = Class->FindPredictsVar(FAnsiString{**FieldName});
	checkf(VarInfo, TEXT("missing FProperty for <predicts> field `%hs` for class `%s`"), *FAnsiString{**FieldName}, *Class->GetPathName());
	FProperty* Prop = Class->FindPropertyByName(VarInfo->PropertyName);
	check(Prop);

	Stack.MostRecentProperty = Prop;
	Stack.MostRecentPropertyAddress = Prop->ContainerPtrToValuePtr<uint8>(Self);
	Stack.MostRecentPropertyContainer = reinterpret_cast<uint8*>(Self);

	if (RESULT_PARAM)
	{
		UE::Verse::FRuntimeType& ReturnType = UE::Verse::GetRuntimeTypeFromProperty(ValueProperty);
		ReturnType.DestroyValue(RESULT_PARAM);
		ReturnType.InitializeValueFromCopy(RESULT_PARAM, Stack.MostRecentPropertyAddress);
	}
}

DEFINE_FUNCTION(USolarisUtilLibrary::execPredictsGetVarValue)
{
	PredictsGetVar(Stack, RESULT_PARAM, /* bIsRef = */ false);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execPredictsGetVarRef)
{
	PredictsGetVar(Stack, RESULT_PARAM, /* bIsRef = */ true);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execAccessStructMemberViaClassVarProxy)
{
	// get the struct ref
	Stack.MostRecentProperty = nullptr;
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.MostRecentPropertyContainer = nullptr;
	Stack.Step(Stack.Object, nullptr);

	if (Stack.bAbortingExecution)
	{
		return;
	}

	ULANG_ASSERT(Stack.MostRecentPropertyAddress);

	FName MemberName;
	Stack.Step(Stack.Object, &MemberName);
	if (MemberName == FName{})
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarRead,
																		 TEXT("Attempt to read a struct member with an empty FName."));
		return;
	}

	FProperty* MemberProp = nullptr;
	Stack.Step(Stack.Object, &MemberProp);
	if (!MemberProp)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarRead,
																		 TEXT("Attempt to read a `var` of a NULL `FProperty*`."));
		return;
	}

	P_FINISH;

	if (auto* Proxy = CVerseClassVarProxy::FindProxyOf(Stack.MostRecentPropertyAddress))
	{
		Proxy->AppendArg(MemberName);
		Proxy->SetResultType(MemberProp);

		Stack.MostRecentPropertyContainer = nullptr;
		Stack.MostRecentPropertyAddress = Proxy->GetResultAddress();
		Stack.MostRecentProperty = MemberProp;

		if (RESULT_PARAM)
		{
			Proxy->MapTo(RESULT_PARAM);
			Stack.MostRecentProperty->CopyCompleteValue(RESULT_PARAM, Stack.MostRecentPropertyAddress);
		}
		return;
	}

	// nb: we don't create a proxy here because struct properties can only be dynamically read
	//		 if the struct is used as a data type for a class var.
	Stack.MostRecentPropertyContainer = Stack.MostRecentPropertyAddress;
	Stack.MostRecentPropertyAddress = MemberProp->ContainerPtrToValuePtr<uint8>(Stack.MostRecentPropertyAddress);
	Stack.MostRecentProperty = MemberProp;
	if (RESULT_PARAM)
	{
		MemberProp->CopyCompleteValue(RESULT_PARAM, Stack.MostRecentPropertyAddress);
	}
}

DEFINE_FUNCTION(USolarisUtilLibrary::execMakeClassVarProxy)
{
	P_GET_PROPERTY(FIntProperty, bSetter);

	P_GET_OBJECT(UObject, Obj);
	if (!Obj)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarRead, TEXT("Attempt to access a `var` out of a NULL object."));
		return;
	}

	FName VarName;
	Stack.Step(Stack.Object, &VarName);
	if (VarName == FName{})
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarRead, TEXT("Attempt to access a `var` with an empty FName."));
		return;
	}

	FProperty* VarProp = nullptr;
	Stack.Step(Stack.Object, &VarProp);
	if (!VarProp)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarRead, TEXT("Attempt to access a `var` of a NULL `FProperty*`."));
		return;
	}
	P_FINISH;

	// When the class is a Blueprint-generated subclass of a UVerseClass (e.g. an entity prefab whose parent is an
	// asset-reflected umg_widget_entity subclass), Obj->GetClass() is a UBlueprintGeneratedClass, not a UVerseClass.
	// Walk up the super chain to find the UVerseClass that owns the accessor table.
	UVerseClass* Class = nullptr;
	for (UClass* ClassCandidate = Obj->GetClass(); ClassCandidate; ClassCandidate = ClassCandidate->GetSuperClass())
	{
		Class = Cast<UVerseClass>(ClassCandidate);
		if (Class)
		{
			break;
		}
	}
	if (!Class)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarRead, TEXT("Attempt to access a `var` on an object whose class chain contains no UVerseClass."));
		return;
	}

	if (VarProp->HasAllPropertyFlags(CPF_Virtual))
	{
		// Why are ChildProperties FFields and not FProperties?
		// If linear search is to slow then add map to UVerseClass. 
		bool bNext = true;
		for (UStruct* Temp = Class; bNext && Temp; Temp = Temp->GetSuperStruct())
		{
			for (FField* Child = Temp->ChildProperties; bNext && Child; Child = Child->Next)
			{
				if (Child->NamePrivate == VarProp->NamePrivate)
				{
					VarProp = (FProperty*)Child;
					bNext = false;
				}
			}
		}
	}

	const FVerseClassVarAccessors* Accessors = Class->FindAccessors(VarName);

	CVerseClassVarProxy* Proxy{};
	if (Accessors)
	{
		TWeakPtr<CVerseClassVarProxy, ESPMode::NotThreadSafe> SharedProxy = CVerseClassVarProxy::New(Obj, VarProp, bSetter ? &Accessors->Setters : &Accessors->Getters);
		Proxy = SharedProxy.Pin().Get();
		Proxy->MapTo(Proxy->GetResultAddress());

		if (!AutoRTFM::IsTransactional())
		{
			::Verse::Stm::OnRollback([SharedProxy] { CVerseClassVarProxy::Delete(SharedProxy.Pin().Get()); });
		}
	}

	Stack.MostRecentProperty = VarProp;
	Stack.MostRecentPropertyAddress = Proxy ? Proxy->GetResultAddress() : VarProp->ContainerPtrToValuePtr<uint8>(Obj);
	Stack.MostRecentPropertyContainer = reinterpret_cast<uint8*>(Obj);

	if (RESULT_PARAM)
	{
		VarProp->CopyCompleteValueToScriptVM(RESULT_PARAM, Stack.MostRecentPropertyAddress);
		if (Proxy)
		{
			Proxy->MapTo(RESULT_PARAM);
		}
	}
}

DEFINE_FUNCTION(USolarisUtilLibrary::execWriteClassVar)
{
	P_GET_OBJECT(UObject, Obj);
	if (!Obj)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarWrite,
																		 TEXT("Attempt to write a `var` of a NULL object."));
		return;
	}
	// See note in execMakeClassVarProxy: walk up to find the UVerseClass ancestor when Obj is an instance of a
	// Blueprint-generated subclass of a UVerseClass.
	UVerseClass* Class = nullptr;
	for (UClass* ClassCandidate = Obj->GetClass(); ClassCandidate; ClassCandidate = ClassCandidate->GetSuperClass())
	{
		Class = Cast<UVerseClass>(ClassCandidate);
		if (Class)
		{
			break;
		}
	}
	if (!Class)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarWrite,
																		 TEXT("Attempt to write a `var` of an object whose class chain contains no UVerseClass."));
		return;
	}

	FName VarName;
	Stack.Step(Stack.Object, &VarName);
	if (VarName == FName{})
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarWrite,
																		 TEXT("Attempt to write a `var` with an empty FName."));
		return;
	}

	FProperty* VarProp = nullptr;
	Stack.Step(Stack.Object, &VarProp);
	if (!VarProp)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarWrite,
																		 TEXT("Attempt to write a `var` of a NULL `FProperty*`."));
		return;
	}

	const FVerseClassVarAccessors* Accessors = Class->FindAccessors(VarName);
	if (!Accessors)
	{
		if (!Obj->IsA(reinterpret_cast<UVerseClass*>(VarProp->InternalGetOwnerAsUObjectUnsafe())))
		{
			RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarWrite,
																			 TEXT("Attempt to write a `var` with an FProperty whose owner is not a UVerseClass."));
			return;
		}

		// this var has no custom verse setter, so we just write it as usual
		Stack.MostRecentProperty = VarProp;
		Stack.MostRecentPropertyAddress = VarProp->ContainerPtrToValuePtr<uint8>(Obj);
		Stack.MostRecentPropertyContainer = reinterpret_cast<uint8*>(Obj);

		::Verse::Stm::StmSave(Stack.MostRecentProperty, Stack.MostRecentPropertyAddress, false);

		// evaluate last arg (value)
		Stack.Step(Stack.Object, Stack.MostRecentPropertyAddress);
		P_FINISH;

		return;
	}

	// call the level-1 setter
	TWeakPtr<CVerseClassVarProxy, ESPMode::NotThreadSafe> SharedProxy = CVerseClassVarProxy::New(Obj, VarProp, &Accessors->Setters);
	CVerseClassVarProxy* Proxy = SharedProxy.Pin().Get();
	
	if (!AutoRTFM::IsTransactional())
	{
		::Verse::Stm::OnRollback([SharedProxy] { CVerseClassVarProxy::Delete(SharedProxy.Pin().Get()); });
	}

	void* RHSData = Proxy->SetSetterRHS(VarProp);
	Stack.Step(Stack.Object, RHSData);
	P_FINISH;

	TFunction<void()>&& InvokeProxy = [SharedProxy] {
		if (CVerseClassVarProxy* Proxy = SharedProxy.Pin().Get())
		{
			Proxy->Invoke();
			CVerseClassVarProxy::Delete(Proxy);
		}
	};

	// this var has a setter function; if Obj is currently initializing it means
	// that the var is being written during Obj's archetype expression, so we defer
	// the actual write until class-scope "block:" expressions are about to run
	if (FObjectInitializer* ObjInitializer = FUObjectThreadContext::Get().TopInitializer();
			ObjInitializer && Obj == ObjInitializer->GetObj())
	{
		ObjInitializer->AddPropertyPostInitCallback(MoveTemp(InvokeProxy));
	}
	else
	{
		InvokeProxy();
	}
}

const FSolarisReflectedTypeConversions& FSolarisReflectedTypeConversions::Get()
{
	static const FSolarisReflectedTypeConversions Instance;
	return Instance;
}

FSolarisReflectedTypeConversions::FSolarisReflectedTypeConversions()
{
	struct FTypeRefinements
	{
		// A byte that carries an enum (TEnumAsByte) is an enum value, stored the way Verse stores one: no conversion.
		static bool IsPlainByte(const FProperty* Property)
		{
			return CastFieldChecked<FByteProperty>(Property)->Enum == nullptr;
		}

		static bool EnumHasInt32Storage(const FProperty* Property)
		{
			return CastFieldChecked<FEnumProperty>(Property)->GetUnderlyingProperty()->IsA<FIntProperty>();
		}

		static bool EnumHasInt64Storage(const FProperty* Property)
		{
			return CastFieldChecked<FEnumProperty>(Property)->GetUnderlyingProperty()->IsA<FInt64Property>();
		}

		static bool CanRepresentArray(const FProperty* Property)
		{
			const FSolarisReflectedTypeConversions& Conversions = FSolarisReflectedTypeConversions::Get();
			return Conversions.FindEntry(CastFieldChecked<FArrayProperty>(Property)->Inner) != nullptr;
		}

		static bool CanRepresentMap(const FProperty* Property)
		{
			const FSolarisReflectedTypeConversions& Conversions = FSolarisReflectedTypeConversions::Get();
			const FMapProperty* MapProperty = CastFieldChecked<FMapProperty>(Property);
			return Conversions.FindEntry(MapProperty->KeyProp) != nullptr || Conversions.FindEntry(MapProperty->ValueProp) != nullptr;
		}

		// An option over an object converts even though the object does not: Verse's object property is non-nullable, so
		// its option uses the intrusive unset state (one pointer), while TOptional<TObjectPtr<T>> carries a flag. Soft, weak
		// and lazy references are FObjectPropertyBase too but have no intrusive state, so they lay out the same both ways.
		// A bare nullable object or interface, which Verse also sees as an option, is not an FOptionalProperty on the UE side
		// and has no row: its Verse option is the same pointer and crosses in place (ConvertValue unwraps it in a container).
		static bool CanRepresentOptional(const FProperty* Property)
		{
			const FSolarisReflectedTypeConversions& Conversions = FSolarisReflectedTypeConversions::Get();
			const FProperty* Value = CastFieldChecked<FOptionalProperty>(Property)->GetValueProperty();
			return Value->IsA<FObjectProperty>() || Conversions.FindEntry(Value) != nullptr;
		}
	};

#pragma push_macro("MAKE_FUNCTION")
#pragma push_macro("MAKE_CONTAINER")
#define MAKE_FUNCTION(Name) FConversionFunc{ USolarisUtilLibrary::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, Name)), &Apply<&USolarisUtilLibrary::Name> }
#define MAKE_CONTAINER(Name) FConversionFunc{ nullptr, &Name }

	Entries =
	{
		// UE property class                refinement                                 UE to Verse                                 Verse to UE
		{ FStrProperty::StaticClass(),      nullptr,                                   MAKE_FUNCTION(ConvertFStringToVerseString), MAKE_FUNCTION(ConvertVerseStringToFString) },
		{ FIntProperty::StaticClass(),      nullptr,                                   MAKE_FUNCTION(ConvertI32ToI64),             MAKE_FUNCTION(ConvertI64ToI32)             },
		{ FInt8Property::StaticClass(),     nullptr,                                   MAKE_FUNCTION(ConvertI8ToI64),              MAKE_FUNCTION(ConvertI64ToI8)              },
		{ FByteProperty::StaticClass(),     FTypeRefinements::IsPlainByte,             MAKE_FUNCTION(ConvertByteToI64),            MAKE_FUNCTION(ConvertI64ToByte)            },
		{ FFloatProperty::StaticClass(),    nullptr,                                   MAKE_FUNCTION(ConvertF32ToF64),             MAKE_FUNCTION(ConvertF64ToF32)             },
		{ FEnumProperty::StaticClass(),     FTypeRefinements::EnumHasInt32Storage,     MAKE_FUNCTION(ConvertI32ToByte),            MAKE_FUNCTION(ConvertByteToI32)            },
		{ FEnumProperty::StaticClass(),     FTypeRefinements::EnumHasInt64Storage,     MAKE_FUNCTION(ConvertI64ToByte),            MAKE_FUNCTION(ConvertByteToI64)            },
		{ FArrayProperty::StaticClass(),    FTypeRefinements::CanRepresentArray,       MAKE_CONTAINER(ConvertArray),               MAKE_CONTAINER(ConvertArray)               },
		{ FMapProperty::StaticClass(),      FTypeRefinements::CanRepresentMap,         MAKE_CONTAINER(ConvertMap),                 MAKE_CONTAINER(ConvertMap)                 },
		{ FOptionalProperty::StaticClass(), FTypeRefinements::CanRepresentOptional,    MAKE_CONTAINER(ConvertOptional),            MAKE_CONTAINER(ConvertOptional)            },
		{ FSetProperty::StaticClass(),      nullptr,                                   MAKE_CONTAINER(ConvertSet),                 MAKE_CONTAINER(ConvertSet)                 },
		{ FInterfaceProperty::StaticClass(), nullptr,                                  MAKE_CONTAINER(ConvertInterfaceToObject),   MAKE_CONTAINER(ConvertObjectToInterface)   },
	};
#pragma pop_macro("MAKE_CONTAINER")
#pragma pop_macro("MAKE_FUNCTION")
}

const FSolarisReflectedTypeConversions::FEntry* FSolarisReflectedTypeConversions::FindEntry(const FProperty* Property) const
{
	const FFieldClass* Class = Property->GetClass();

	for (const FEntry& Entry : Entries)
	{
		if (Entry.Class == Class && (Entry.Applies == nullptr || Entry.Applies(Property)))
		{
			return &Entry;
		}
	}

	return nullptr;
}

const FSolarisReflectedTypeConversions::FConversionFunc* FSolarisReflectedTypeConversions::FindConversionToVerse(const FProperty* Property) const
{
	const FEntry* Entry = FindEntry(Property);
	return Entry ? &Entry->ToVerse : nullptr;
}

const FSolarisReflectedTypeConversions::FConversionFunc* FSolarisReflectedTypeConversions::FindConversionFromVerse(const FProperty* Property) const
{
	const FEntry* Entry = FindEntry(Property);
	return Entry ? &Entry->FromVerse : nullptr;
}

/**
 * Whether Struct is the storage type of the value Value is (VerseScriptReflection.cpp, storage types): a native struct of
 * one property, at offset zero and the struct's whole size, of the value's property class. `name` beside an FName, `text`
 * beside an FText, a soft reference beside a soft pointer; the struct is laid out as the value, so its copy is the value's.
 */
static bool IsStorageOf(const FStructProperty* Struct, const FProperty* Value)
{
	const FProperty* Storage = Struct->Struct ? CastField<FProperty>(Struct->Struct->ChildProperties) : nullptr;
	return Storage && Storage->Next == nullptr && Storage->GetOffset_ForInternal() == 0 && Storage->GetSize() == Struct->GetSize()
		&& Storage->GetClass() == Value->GetClass() && Struct->Struct->GetCppStructOps() != nullptr;
}

/** The side of a crossing that is the storage type of the other side, if either is; null otherwise. */
static const FStructProperty* FindStorageStruct(const FProperty* Destination, const FProperty* Source)
{
	if (const FStructProperty* Struct = CastField<FStructProperty>(Destination); Struct && IsStorageOf(Struct, Source))
	{
		return Struct;
	}
	if (const FStructProperty* Struct = CastField<FStructProperty>(Source); Struct && IsStorageOf(Struct, Destination))
	{
		return Struct;
	}
	return nullptr;
}

void FSolarisReflectedTypeConversions::ConvertValue(const FProperty* Destination, void* DestinationAddress, const FProperty* Source, const void* SourceAddress)
{
	const FSolarisReflectedTypeConversions& Conversions = Get();

	// A nullable UE object reference is a Verse option (VerseScriptReflection.cpp, IsNullableReference), and the Verse
	// option of an object is one pointer, null when unset: the object property under it is non-nullable, so the option
	// uses the intrusive unset state, which lives at the option's own address. Beside a UE object or interface, then, the
	// option is its value: the pointer is copied, or made from the interface, and a null lands as unset. Only when both
	// sides are options (TOptional<TObjectPtr<T>> beside `?t`) do the two layouts differ and ConvertOptional apply.
	auto UnwrapIntrusiveOption = [](const FProperty*& Property, const FProperty* Other)
	{
		const FOptionalProperty* Option = CastField<FOptionalProperty>(Property);
		if (Option && Option->GetValueProperty()->IsA<FObjectPropertyBase>() && Option->GetValueProperty()->HasIntrusiveUnsetOptionalState() && !Other->IsA<FOptionalProperty>())
		{
			Property = Option->GetValueProperty();
		}
	};
	UnwrapIntrusiveOption(Destination, Source);
	UnwrapIntrusiveOption(Source, Destination);

	// Find a conversion one way or the other
	const FConversionFunc* Conversion = Conversions.FindConversionToVerse(Source);
	if (!Conversion)
	{
		Conversion = Conversions.FindConversionFromVerse(Destination);
	}

	if (Conversion == nullptr)
	{
		// If they're the same type, just copy directly. This shouldn't really happen in practice
		if (Destination->SameType(Source))
		{
			Destination->CopyCompleteValue(DestinationAddress, SourceAddress);
		}
		else if (const FStructProperty* Storage = FindStorageStruct(Destination, Source))
		{
			Storage->CopyCompleteValue(DestinationAddress, SourceAddress);
		}
		else
		{
			// The Verse object property is non-nullable and may name the class through a different UClass object, so the
			// two sides are not the same type to FProperty; the value is one pointer either way.
			const FObjectPropertyBase* DestinationObject = CastField<FObjectPropertyBase>(Destination);
			const FObjectPropertyBase* SourceObject = CastField<FObjectPropertyBase>(Source);
			if (ensureMsgf(DestinationObject && SourceObject, TEXT("No conversion from %s to %s."), *Source->GetClass()->GetName(), *Destination->GetClass()->GetName()))
			{
				DestinationObject->SetObjectPropertyValue(DestinationAddress, SourceObject->GetObjectPropertyValue(SourceAddress));
			}
		}

		return;
	}

	Conversion->Invoke(Destination, DestinationAddress, Source, SourceAddress);
}

void FSolarisReflectedTypeConversions::ConvertInterfaceToObject(const FProperty*, void* DestinationAddress, const FProperty*, const void* SourceAddress)
{
	*static_cast<UObject**>(DestinationAddress) = static_cast<const FScriptInterface*>(SourceAddress)->GetObject();
}

void FSolarisReflectedTypeConversions::ConvertObjectToInterface(const FProperty* Destination, void* DestinationAddress, const FProperty*, const void* SourceAddress)
{
	// As execObjectToInterface: an object that does not implement the interface becomes a null interface.
	UClass* InterfaceClass = CastFieldChecked<FInterfaceProperty>(Destination)->InterfaceClass;
	UObject* Object = *static_cast<UObject* const*>(SourceAddress);
	FScriptInterface& Interface = *static_cast<FScriptInterface*>(DestinationAddress);
	if (Object && Object->GetClass()->ImplementsInterface(InterfaceClass))
	{
		Interface.SetObject(Object);
		Interface.SetInterface(Object->GetInterfaceAddress(InterfaceClass));
	}
	else
	{
		Interface.SetObject(nullptr);
	}
}

void FSolarisReflectedTypeConversions::ConvertArray(const FProperty* Destination, void* DestinationAddress, const FProperty* Source, const void* SourceAddress)
{
	const FArrayProperty* DestinationArray = CastFieldChecked<FArrayProperty>(Destination);
	const FArrayProperty* SourceArray = CastFieldChecked<FArrayProperty>(Source);
	FScriptArrayHelper DestinationElements(DestinationArray, DestinationAddress);
	FScriptArrayHelper SourceElements(SourceArray, SourceAddress);
	DestinationElements.Resize(SourceElements.Num());
	for (int32 Index = 0; Index < SourceElements.Num(); ++Index)
	{
		ConvertValue(DestinationArray->Inner, DestinationElements.GetRawPtr(Index), SourceArray->Inner, SourceElements.GetRawPtr(Index));
	}
}

void FSolarisReflectedTypeConversions::ConvertMap(const FProperty* Destination, void* DestinationAddress, const FProperty* Source, const void* SourceAddress)
{
	const FMapProperty* DestinationMap = CastFieldChecked<FMapProperty>(Destination);
	const FMapProperty* SourceMap = CastFieldChecked<FMapProperty>(Source);
	FScriptMapHelper DestinationPairs(DestinationMap, DestinationAddress);
	FScriptMapHelper SourcePairs(SourceMap, SourceAddress);
	DestinationPairs.EmptyValues(SourcePairs.Num());
	FDefaultConstructedPropertyElement Key(DestinationMap->KeyProp);
	FDefaultConstructedPropertyElement Value(DestinationMap->ValueProp);
	for (int32 Index = 0; Index < SourcePairs.GetMaxIndex(); ++Index)
	{
		if (SourcePairs.IsValidIndex(Index))
		{
			ConvertValue(DestinationMap->KeyProp, Key.GetObjAddress(), SourceMap->KeyProp, SourcePairs.GetKeyPtr(Index));
			ConvertValue(DestinationMap->ValueProp, Value.GetObjAddress(), SourceMap->ValueProp, SourcePairs.GetValuePtr(Index));
			DestinationPairs.AddPair(Key.GetObjAddress(), Value.GetObjAddress());
		}
	}
}

void FSolarisReflectedTypeConversions::ConvertOptional(const FProperty* Destination, void* DestinationAddress, const FProperty* Source, const void* SourceAddress)
{
	// The option's unset state is intrusive on the Verse side of an object and a flag on the UE side, which is why the
	// two layouts of such an option differ at all; IsSet and MarkSet read and write either.
	const FOptionalProperty* DestinationOption = CastFieldChecked<FOptionalProperty>(Destination);
	const FOptionalProperty* SourceOption = CastFieldChecked<FOptionalProperty>(Source);
	if (SourceOption->IsSet(SourceAddress))
	{
		void* DestinationValue = DestinationOption->MarkSetAndGetInitializedValuePointerToReplace(DestinationAddress);
		ConvertValue(DestinationOption->GetValueProperty(), DestinationValue, SourceOption->GetValueProperty(), SourceOption->GetValuePointerForRead(SourceAddress));
	}
	else
	{
		DestinationOption->MarkUnset(DestinationAddress);
	}
}

void FSolarisReflectedTypeConversions::ConvertSet(const FProperty* Destination, void* DestinationAddress, const FProperty* Source, const void* SourceAddress)
{
	// The Verse side of a set is a map of its elements to the empty tuple, whose value is never read.
	if (const FSetProperty* SourceSet = CastField<FSetProperty>(Source))
	{
		const FMapProperty* DestinationMap = CastFieldChecked<FMapProperty>(Destination);
		FScriptMapHelper DestinationPairs(DestinationMap, DestinationAddress);
		FScriptSetHelper SourceElements(SourceSet, SourceAddress);
		DestinationPairs.EmptyValues(SourceElements.Num());
		FDefaultConstructedPropertyElement Key(DestinationMap->KeyProp);
		FDefaultConstructedPropertyElement Value(DestinationMap->ValueProp);
		for (int32 Index = 0; Index < SourceElements.GetMaxIndex(); ++Index)
		{
			if (SourceElements.IsValidIndex(Index))
			{
				ConvertValue(DestinationMap->KeyProp, Key.GetObjAddress(), SourceSet->ElementProp, SourceElements.GetElementPtr(Index));
				DestinationPairs.AddPair(Key.GetObjAddress(), Value.GetObjAddress());
			}
		}
		return;
	}

	const FSetProperty* DestinationSet = CastFieldChecked<FSetProperty>(Destination);
	const FMapProperty* SourceMap = CastFieldChecked<FMapProperty>(Source);
	FScriptSetHelper DestinationElements(DestinationSet, DestinationAddress);
	FScriptMapHelper SourcePairs(SourceMap, SourceAddress);
	DestinationElements.EmptyElements(SourcePairs.Num());
	FDefaultConstructedPropertyElement Element(DestinationSet->ElementProp);
	for (int32 Index = 0; Index < SourcePairs.GetMaxIndex(); ++Index)
	{
		if (SourcePairs.IsValidIndex(Index))
		{
			ConvertValue(DestinationSet->ElementProp, Element.GetObjAddress(), SourceMap->KeyProp, SourcePairs.GetKeyPtr(Index));
			DestinationElements.AddElement(Element.GetObjAddress());
		}
	}
}

DEFINE_FUNCTION(USolarisUtilLibrary::execConvertReflectedContainer)
{
	P_GET_OBJECT(FProperty, SourceProperty); // This is really an FProperty

	Stack.MostRecentProperty = nullptr;
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.MostRecentPropertyContainer = nullptr;
	Stack.StepCompiledIn<FProperty>(nullptr);
	FProperty* DestinationProperty = Stack.MostRecentProperty;
	uint8* Destination = RESULT_PARAM ? static_cast<uint8*>(RESULT_PARAM) : Stack.MostRecentPropertyAddress;

	// The source is evaluated into a value of its own type, so a literal or call result serves as well as a local.
	void* SourceValue = FMemory_Alloca_Aligned(SourceProperty->GetSize(), SourceProperty->GetMinAlignment());
	SourceProperty->InitializeValue(SourceValue);
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.MostRecentPropertyContainer = nullptr;
	Stack.StepCompiledIn<FProperty>(SourceValue);
	P_FINISH;

	P_NATIVE_BEGIN;
	if (ensureMsgf(DestinationProperty && Destination, TEXT("ConvertReflectedContainer needs a destination local.")))
	{
		FSolarisReflectedTypeConversions::ConvertValue(DestinationProperty, Destination, SourceProperty, SourceValue);
	}
	Stack.MostRecentProperty = DestinationProperty;
	Stack.MostRecentPropertyAddress = Destination;
	Stack.MostRecentPropertyContainer = nullptr;
	P_NATIVE_END;
	SourceProperty->DestroyValue(SourceValue);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execCallFunction)
{
	// Evaluate the callee.
	FVerseFunction Callee(EDefaultConstructVerseFunction::UnsafeDoNotUse);
	Stack.Step(Stack.Object, &Callee);

	if (Stack.bAbortingExecution)
	{
		return;
	}

	EnsureValidFunction(Callee, Stack);

	// Call the function, passing this function's arguments through.

	UFunction* Function = Callee.FindFunction();
	if (!Function)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(
			Verse::ERuntimeDiagnostic::ErrRuntime_Internal,
			VERSE_FUNCTION_AMBIGUOUS_ERROR_TEXT);
		return;
	}
	Callee.GetUObject()->CallFunction(Stack, RESULT_PARAM, Function);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execCallFinalFunctionWithContext)
{
	P_GET_OBJECT(UObject, Self);
	P_GET_OBJECT(UFunction, SuperFunction);
	Self->CallFunction(Stack, RESULT_PARAM, SuperFunction);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execInstanceFunction)
{
	P_GET_OBJECT(UObject, SelfObject);
	if (SelfObject == nullptr)
	{
		// if we are already aborting, it is because we've hit an runtime error elsewhere, so we don't raise one here.
		if (!Stack.bAbortingExecution)
		{
			RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, TEXT("Attempting to call function from null object"));
			return;
		}
	}

	P_GET_PROPERTY(FNameProperty, FunctionName);
	if (FunctionName == NAME_None)
	{
		if (!Stack.bAbortingExecution)
		{
			RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, TEXT("Could not get name of function being called"));
			return;
		}
	}

	P_FINISH;
	*((FVerseFunction*)RESULT_PARAM) = FVerseFunction(SelfObject, FunctionName);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execUnboundFunction)
{
	FBlueprintExceptionInfo ExceptionInfo(
		EBlueprintExceptionType::FatalError,
		NSLOCTEXT("ScriptUtils", "UnboundFunction", "Executing unbound script function.")
	);
	FBlueprintCoreDelegates::ThrowScriptException(P_THIS_OBJECT, Stack, ExceptionInfo);

	ensureAlwaysMsgf(false, TEXT("Executing an unbound script function -- attempting to recover..."));

	// Skip through the byte-code concerning the params for whatever function this was supposed to be.
	int32 NestedCallCounter = 1;
	while (Stack.Code && NestedCallCounter && *Stack.Code != EX_EndOfScript)
	{
		// Nested function calls would also have their own EX_EndFunctionParms op-code.
		if (*Stack.Code == EX_VirtualFunction ||
			*Stack.Code == EX_CallMath ||
			*Stack.Code == EX_FinalFunction)
		{
			++NestedCallCounter;
		}
		else if (*Stack.Code == EX_EndFunctionParms)
		{
			--NestedCallCounter;
		}

		++Stack.Code;
	}
}

namespace {
void StepUntilEndFunctionParms(FFrame& Stack)
{
	MS_ALIGN(16) uint8 Buffer[MAX_SIMPLE_RETURN_VALUE_SIZE] GCC_ALIGN(16);
	while (!Stack.bAbortingExecution && *Stack.Code != EX_EndFunctionParms)
	{
		Stack.Step(Stack.Object, Buffer);
	}
}

bool IsPersistable(const UClass* Class)
{
	const UVerseClass* VerseClass = Cast<UVerseClass>(Class);
	if (!VerseClass)
	{
		return false;
	}
	if (!VerseClass->IsPersistable())
	{
		return false;
	}
	return true;
}

UObject* GetInstantiationOuter(const ISolarisRuntime& Runtime, const UClass* Class)
{
#if WITH_SERVER_CODE
	return Verse::bPersistableObjectTransientPackageOuter && IsPersistable(Class)? GetTransientPackage() : Runtime.GetInstantiationOuter();
#else
	return Runtime.GetInstantiationOuter();
#endif
}

using FObjectInstancingGraphProperty = FUInt64Property;
}

DEFINE_FUNCTION(USolarisUtilLibrary::execInstantiateObject)
{
	P_GET_OBJECT(UClass, Class);

	if (!Class)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, TEXT("Attempted to instantiate a null class."));
		return;
	}

	if (Class->HasAnyClassFlags(CLASS_Abstract))
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, TEXT("Attempted to instantiate abstract class `%s`."), *Class->GetPathName());
		return;
	}

	// Address to point to `InstancingGraph` for use when walking code until
	// `EX_EndFunctionParms`.
	Stack.StepCompiledIn<FObjectInstancingGraphProperty>(nullptr);
	FObjectInstancingGraph** InstancingGraphAddress = reinterpret_cast<FObjectInstancingGraph**>(Stack.MostRecentPropertyAddress);

	static const TWeakPtr<ISolarisRuntime> WeakRuntime = ISolarisModule::Get().GetRuntime();
	TSharedPtr<ISolarisRuntime> Runtime = WeakRuntime.Pin();
	check(Runtime.IsValid());

	FStaticConstructObjectParameters Parameters(Class);
	FObjectInstancingGraph InstancingGraph;
	*InstancingGraphAddress = &InstancingGraph;
	Parameters.InstanceGraph = &InstancingGraph;
	Parameters.Outer = GetInstantiationOuter(*Runtime, Class);
	Parameters.SetFlags = Runtime->GetInstantiationFlags();
	Parameters.PropertyInitCallback = [&Stack] { StepUntilEndFunctionParms(Stack); };

	// If we detect that we are running out of `UObject` indices to be able to allocate, we throw a runtime error.
	// This is because we would otherwise trigger an assert that checks the `UObject` limit.
	if (!verse::CanAllocateUObjects())
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_MemoryLimitExceeded, TEXT("Ran out of memory for allocating `UObject`s while attempting to construct a Verse object: %s!"), *Class->GetFName().ToString());
		return;
	}

	StaticConstructObject_Internal(Parameters);
	check(Stack.bAbortingExecution || *Stack.Code == EX_EndFunctionParms);

	P_FINISH;
}

DEFINE_FUNCTION(USolarisUtilLibrary::execAddPropertyToSubobjectExclusionList)
{
	Stack.StepCompiledIn<FObjectInstancingGraphProperty>(nullptr);
	FObjectInstancingGraph* InstancingGraph = *reinterpret_cast<FObjectInstancingGraph**>(Stack.MostRecentPropertyAddress);
	PARAM_PASSED_BY_VAL_ZEROED(Property, FPropertyProperty, FProperty*);
	P_FINISH;
	InstancingGraph->AddPropertyToSubobjectExclusionList(Property);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execObjectHasNoFlags)
{
	P_GET_OBJECT(UObject, Object);
	P_GET_PROPERTY(FIntProperty, Flags);
	P_FINISH;
	*static_cast<bool*>(RESULT_PARAM) = !Object->HasAnyFlags(static_cast<EObjectFlags>(Flags));
}

DEFINE_FUNCTION(USolarisUtilLibrary::execDebugReportFunction)
{
	P_GET_PROPERTY(FNameProperty, FuncName);
	P_GET_PROPERTY(FNameProperty, FuncQualifier);
	P_FINISH;
	IVerseNativeModule::Get().RuntimeFunctionReport.ReportFunction(FuncName, FuncQualifier);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execCheckFunctionReportCVar)
{
	P_FINISH;

	if (!RESULT_PARAM)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal,
			TEXT("Failed attempting to find RESULT_PARAM address in execCheckFunctionReportCVar"));
		return;
	}

	*static_cast<bool*>(RESULT_PARAM) = Verse::CVarLogEpicAuthoredVerseAPICalls->GetBool();
}

UObject* USolarisUtilLibrary::GetCurrentlyInstantiatedObject()
{
	FUObjectThreadContext& ThreadContext = FUObjectThreadContext::Get();
	FObjectInitializer& Initializer = ThreadContext.TopInitializerChecked();
	return Initializer.GetObj();
}

UObject* USolarisUtilLibrary::GetWorldContext()
{
	// The scope's instantiation outer: an actor, a world or an island, anything GEngine->GetWorldFromContextObject resolves.
	return const_cast<UObject*>(Verse::FallbackContentScope::GetActiveOrFallbackScope()->GetWorldContext());
}

void USolarisUtilLibrary::CheckAllocateVar(FName PropertyName)
{
	if (Verse::FInstantiationScope::Context.bModuleTopLevel)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_UnimplementedGlobalVariable, TEXT("Allocating a local mutable variable (%s) during module instantiation is not yet implemented."), *PropertyName.ToString());
		return;
	}
}

DEFINE_FUNCTION(USolarisUtilLibrary::execCheckNativeInitializerConflict)
{
	FProperty* DataMemberProperty = nullptr;
	Stack.StepCompiledIn<FProperty>(&DataMemberProperty);
	void* Value = DataMemberProperty->ContainerPtrToValuePtr<void>(Stack.Object);

	check(Stack.Object->HasAllFlags(RF_ClassDefaultObject));
	UObject* Defaults = Stack.Object->GetArchetype();
	// Note: UE-266713 means that this may return a pointer into the trailing padding of the superclass CDO.
	// The cast to uint8* disables a check that DataMemberProperty is actually owned by that superclass.
	// This is unfortunately necessary to match unversioned property serialization, until UE-266713 is fixed.
	void* DefaultValue = DataMemberProperty->ContainerPtrToValuePtrForDefaults<void>(Defaults->GetClass(), (uint8*)Defaults);

	// True if unversioned serialization would skip this property based on the value set by the C++ constructor.
	bool bNativeDefaultValue = DataMemberProperty->Identical(Value, DefaultValue);

	StepUntilEndFunctionParms(Stack);

	// True if unversioned serialization would skip this property based on the value set by Verse.
	bool bVerseDefaultValue = DataMemberProperty->Identical(Value, DefaultValue);

	// This check will fail if the C++ constructor sets the property to something non-default, but
	// Verse overwrites it back to something considered default. In this situation, a cooked build
	// will incorrectly see the value set by C++.
	if (bVerseDefaultValue)
	{
		ensureAlwaysMsgf(bNativeDefaultValue, TEXT("Property %s is initialized inconsistently by C++ and Verse."), *DataMemberProperty->GetPathName());
	}

	P_FINISH;
}

#endif // WITH_VERSE_BPVM
