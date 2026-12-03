// Copyright Epic Games, Inc. All Rights Reserved.

// Must include its own header first
#include "SolarisUtilLibrary.h"
#include "VerseContentScope.h"
#include "VerseFallbackContentScope.h"
#include "VerseVM/VVMContentScope.h"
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

static FORCENOINLINE void CallClassVarProxyGetterWithProxy(void* const Result, CVerseClassVarProxy* Proxy, void* PropAddr)
{
	Proxy->MapTo(PropAddr);
	if (!Proxy->Invoke())
	{
		CVerseClassVarProxy::Delete(Proxy);
		return;
	}

	if (Result)
	{
		Proxy->CopyResultTo(Result);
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

	CallClassVarProxyGetterWithProxy(RESULT_PARAM, Proxy, PropAddr);
}

static FORCENOINLINE void CallClassVarProxySetterWithProxy(FFrame& Stack, void* const Result, CVerseClassVarProxy* Proxy, FProperty* RHSType, void* PropAddr)
{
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

	if (Result)
	{
		Proxy->CopyResultTo(Result);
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

	CallClassVarProxySetterWithProxy(Stack, RESULT_PARAM, Proxy, RHSType, PropAddr);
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

// Defined with the other call-site caches below.
static FProperty* FindPredictsVarProperty(const uint8* CallSiteAddress, UClass* Class, const verse::string& FieldName);

static void PredictsGetVar(FFrame& Stack, RESULT_DECL, const bool bIsRef)
{
	const uint8* CallSiteAddress = Stack.Code;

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

#if WITH_ENGINE
	const UObject* WorldContext = verse::FContentScopeGuard::GetActiveScope()->GetWorldContext();
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
#else
	UWorld* World = nullptr;
#endif
	VersePredicts().ServerMarkObjectFieldDirty(World, Self, *FieldName);

	FProperty* Prop = FindPredictsVarProperty(CallSiteAddress, Self->GetClass(), *FieldName);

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

namespace
{
	// Two-way set-associative call-site cache with FIFO replacement.
	// A zeroed key must never match a lookup, because Empty() zeroes every entry.
	// Arguments after the key go to the slow path only, so the value must follow from the key alone.
	template<typename KeyType, typename ValueType, auto SlowPathFunc, int32 NumSets>
	class TCallSiteCache
	{
		static_assert(FMath::IsPowerOfTwo(NumSets));

	public:
		template<typename... SlowPathArgTypes>
		FORCEINLINE const ValueType& FindOrAdd(const uint8* CallSiteAddress, const KeyType& Key, SlowPathArgTypes&&... SlowPathArgs)
		{
			const uint64 SetIndex = GetCacheBucketIndex(CallSiteAddress);
			FEntry* Set = Sets[SetIndex];
			for (int32 EntryIndex = 0; EntryIndex < Ways; ++EntryIndex)
			{
				if (Set[EntryIndex].Key == Key)
				{
					return Set[EntryIndex].Value;
				}
			}

			return Add(SetIndex, Key, Forward<SlowPathArgTypes>(SlowPathArgs)...);
		}

		void Empty()
		{
			if (!bEmpty)
			{
				FMemory::Memzero(Sets);
				bEmpty = true;
			}
		}

	private:
		static constexpr int32 Ways = 2;
		static constexpr int32 SetIndexBits = FMath::ConstExprCeilLogTwo(NumSets);

		static FORCEINLINE uint64 GetCacheBucketIndex(const uint8* CallSiteAddress)
		{
			const uint64 Hash = static_cast<uint64>(UPTRINT(CallSiteAddress)) * 0x9E3779B97F4A7C15ull;
			return Hash >> (64 - SetIndexBits);
		}

		struct FEntry
		{
			KeyType Key;
			ValueType Value;
		};

		template<typename... SlowPathArgTypes>
		FORCENOINLINE const ValueType& Add(uint64 SetIndex, const KeyType& Key, SlowPathArgTypes&&... SlowPathArgs)
		{
			FEntry* Set = Sets[SetIndex];
			for (int32 EntryIndex = Ways - 1; EntryIndex > 0; --EntryIndex)
			{
				Set[EntryIndex] = Set[EntryIndex - 1];
			}
			Set[0].Key = Key;
			Set[0].Value = SlowPathFunc(Key, Forward<SlowPathArgTypes>(SlowPathArgs)...);
			bEmpty = false;
			return Set[0].Value;
		}

		FEntry Sets[NumSets][Ways];
		bool bEmpty = true;
	};

	struct FClassVarKey
	{
		UClass* ObjectClass;
		FProperty* OperandProperty;
		FName VarName;

		bool operator==(const FClassVarKey&) const = default;
	};

	struct FClassVar
	{
		FProperty* Property;
		const FVerseClassVarAccessors* Accessors;
	};
}

static FClassVar FindClassVarInClass(const FClassVarKey& Key)
{
	// When the class is a Blueprint-generated subclass of a UVerseClass (e.g. an entity prefab whose parent is an
	// asset-reflected umg_widget_entity subclass), Obj->GetClass() is a UBlueprintGeneratedClass, not a UVerseClass.
	// Walk up the super chain to find the UVerseClass that owns the accessor table.
	UVerseClass* Class = nullptr;
	for (UClass* ClassCandidate = Key.ObjectClass; ClassCandidate; ClassCandidate = ClassCandidate->GetSuperClass())
	{
		Class = Cast<UVerseClass>(ClassCandidate);
		if (Class)
		{
			break;
		}
	}
	if (!Class)
	{
		return FClassVar();
	}

	FProperty* VarProp = Key.OperandProperty;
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

	const FVerseClassVarAccessors* Accessors = Class->FindAccessors(Key.VarName);
	return FClassVar(VarProp, Accessors);
}

// The property and accessors change only when the class is garbage collected or the compiler destroys its properties
// or adds accessors, all of which clear the cache.
static TCallSiteCache<FClassVarKey, FClassVar, FindClassVarInClass, 2048> ClassVarCache;

namespace
{
	struct FPredictsVarKey
	{
		UClass* Class;
		const uint8* CallSite;

		bool operator==(const FPredictsVarKey&) const = default;
	};
}

static FProperty* FindPredictsVarInClass(const UClass* ObjectClass, const FAnsiString& FieldName)
{
	const UVerseClass* Class = CastChecked<UVerseClass>(ObjectClass);
	const FPredictsVarInfo* VarInfo = Class->FindPredictsVar(FieldName);
	checkf(VarInfo, TEXT("missing FProperty for <predicts> field `%hs` for class `%s`"), *FieldName, *Class->GetPathName());
	FProperty* Prop = Class->FindPropertyByName(VarInfo->PropertyName);
	check(Prop);
	return Prop;
}

// A call site always reads the same field: the compiler passes the field's own name to the <predicts> var intrinsics as a
// string literal. The bytecode at a call site and the property change only when the function or class is garbage
// collected or the compiler destroys its properties, all of which clear the cache.
static TCallSiteCache<FPredictsVarKey, FProperty*, [](const FPredictsVarKey& Key, const verse::string& FieldName) { return FindPredictsVarInClass(Key.Class, FAnsiString{*FieldName}); }, 1024> PredictsVarCache;

static FProperty* FindPredictsVarProperty(const uint8* CallSiteAddress, UClass* Class, const verse::string& FieldName)
{
	return PredictsVarCache.FindOrAdd(CallSiteAddress, FPredictsVarKey{Class, CallSiteAddress}, FieldName);
}

// The accessor branches of the class var thunks stay out of line so the storage branch, which is what runs when the var
// has no accessors, is the whole thunk body.
static FORCENOINLINE CVerseClassVarProxy* MakeClassVarProxyForAccessors(UObject* Obj, FProperty* VarProp, const FVerseClassVarAccessors* Accessors, bool bSetter)
{
	TWeakPtr<CVerseClassVarProxy, ESPMode::NotThreadSafe> SharedProxy = CVerseClassVarProxy::New(Obj, VarProp, bSetter ? &Accessors->Setters : &Accessors->Getters);
	CVerseClassVarProxy* Proxy = SharedProxy.Pin().Get();
	Proxy->MapTo(Proxy->GetResultAddress());

	if (!AutoRTFM::IsTransactional())
	{
		::Verse::Stm::OnRollback([SharedProxy] { CVerseClassVarProxy::Delete(SharedProxy.Pin().Get()); });
	}
	return Proxy;
}

static FORCENOINLINE void ReadClassVarViaAccessors(FFrame& Stack, void* const Result, UObject* Obj, FProperty* VarProp, const FVerseClassVarAccessors* Accessors)
{
	TWeakPtr<CVerseClassVarProxy, ESPMode::NotThreadSafe> SharedProxy = CVerseClassVarProxy::New(Obj, VarProp, &Accessors->Getters);
	CVerseClassVarProxy* Proxy = SharedProxy.Pin().Get();
	if (!Proxy->Invoke())
	{
		CVerseClassVarProxy::Delete(Proxy);
		return;
	}

	// A failed fallible getter leaves the proxy's default-initialized result, which is what the destination receives.
	if (Result)
	{
		Proxy->CopyResultTo(Result);
	}
	Stack.MostRecentProperty = VarProp;
	Stack.MostRecentPropertyAddress = reinterpret_cast<uint8*>(Result);
	Stack.MostRecentPropertyContainer = nullptr;

	CVerseClassVarProxy::Delete(Proxy);
}

static FORCENOINLINE void SetClassVarViaAccessors(FFrame& Stack, UObject* Obj, FProperty* VarProp, const FVerseClassVarAccessors* Accessors, FProperty* RHSType)
{
	CVerseClassVarProxy* Proxy = MakeClassVarProxyForAccessors(Obj, VarProp, Accessors, true);

	void* RHSData = Proxy->SetSetterRHS(RHSType);
	Stack.Step(Stack.Object, RHSData);
	P_FINISH;

	Proxy->Invoke();
	CVerseClassVarProxy::Delete(Proxy);
}

static FORCENOINLINE void WriteClassVarViaAccessors(FFrame& Stack, UObject* Obj, FProperty* VarProp, const FVerseClassVarAccessors* Accessors)
{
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

DEFINE_FUNCTION(USolarisUtilLibrary::execMakeClassVarProxy)
{
	const uint8* CallSiteAddress = Stack.Code;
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

	const FClassVar& ClassVar = ClassVarCache.FindOrAdd(CallSiteAddress, FClassVarKey(Obj->GetClass(), VarProp, VarName));
	if (!ClassVar.Property)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarRead, TEXT("Attempt to access a `var` on an object whose class chain contains no UVerseClass."));
		return;
	}
	VarProp = ClassVar.Property;
	const FVerseClassVarAccessors* Accessors = ClassVar.Accessors;

	CVerseClassVarProxy* Proxy = Accessors ? MakeClassVarProxyForAccessors(Obj, VarProp, Accessors, bSetter != 0) : nullptr;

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

// A whole read in one call: the getter, when there is one, is invoked and its proxy deleted before returning, so no
// proxy outlives the call. Emitted only where the read is not followed by further proxy operations.
DEFINE_FUNCTION(USolarisUtilLibrary::execReadClassVar)
{
	const uint8* CallSiteAddress = Stack.Code;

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

	const FClassVar& ClassVar = ClassVarCache.FindOrAdd(CallSiteAddress, FClassVarKey(Obj->GetClass(), VarProp, VarName));
	if (!ClassVar.Property)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarRead, TEXT("Attempt to access a `var` on an object whose class chain contains no UVerseClass."));
		return;
	}
	VarProp = ClassVar.Property;

	if (!ClassVar.Accessors)
	{
		Stack.MostRecentProperty = VarProp;
		Stack.MostRecentPropertyAddress = VarProp->ContainerPtrToValuePtr<uint8>(Obj);
		Stack.MostRecentPropertyContainer = reinterpret_cast<uint8*>(Obj);
		if (RESULT_PARAM)
		{
			VarProp->CopyCompleteValueToScriptVM(RESULT_PARAM, Stack.MostRecentPropertyAddress);
		}
		return;
	}

	ReadClassVarViaAccessors(Stack, RESULT_PARAM, Obj, VarProp, ClassVar.Accessors);
}

// A whole write in one call, for a `set` whose target is the var itself. The assignment's value is the RHS, which the
// generator stores separately, so this thunk produces no result.
DEFINE_FUNCTION(USolarisUtilLibrary::execSetClassVar)
{
	const uint8* CallSiteAddress = Stack.Code;

	P_GET_OBJECT(UObject, Obj);
	if (!Obj)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarWrite, TEXT("Attempt to write a `var` of a NULL object."));
		return;
	}

	FName VarName;
	Stack.Step(Stack.Object, &VarName);
	if (VarName == FName{})
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarWrite, TEXT("Attempt to write a `var` with an empty FName."));
		return;
	}

	FProperty* VarProp = nullptr;
	Stack.Step(Stack.Object, &VarProp);
	if (!VarProp)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarWrite, TEXT("Attempt to write a `var` of a NULL `FProperty*`."));
		return;
	}

	FProperty* RHSType = nullptr;
	Stack.Step(Stack.Object, &RHSType);

	const FClassVar& ClassVar = ClassVarCache.FindOrAdd(CallSiteAddress, FClassVarKey(Obj->GetClass(), VarProp, VarName));
	if (!ClassVar.Property)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarWrite, TEXT("Attempt to write a `var` of an object whose class chain contains no UVerseClass."));
		return;
	}
	VarProp = ClassVar.Property;

	if (!ClassVar.Accessors)
	{
		Stack.MostRecentProperty = VarProp;
		Stack.MostRecentPropertyAddress = VarProp->ContainerPtrToValuePtr<uint8>(Obj);
		Stack.MostRecentPropertyContainer = reinterpret_cast<uint8*>(Obj);

		::Verse::Stm::StmSave(VarProp, Stack.MostRecentPropertyAddress, false);

		Stack.Step(Stack.Object, Stack.MostRecentPropertyAddress);
		P_FINISH;
		return;
	}

	SetClassVarViaAccessors(Stack, Obj, VarProp, ClassVar.Accessors, RHSType);
}

DEFINE_FUNCTION(USolarisUtilLibrary::execWriteClassVar)
{
	const uint8* CallSiteAddress = Stack.Code;
	P_GET_OBJECT(UObject, Obj);
	if (!Obj)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarWrite,
																		 TEXT("Attempt to write a `var` of a NULL object."));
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

	const FClassVar& ClassVar = ClassVarCache.FindOrAdd(CallSiteAddress, FClassVarKey(Obj->GetClass(), VarProp, VarName));
	if (!ClassVar.Property)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidVarWrite, TEXT("Attempt to write a `var` of an object whose class chain contains no UVerseClass."));
		return;
	}
	const FVerseClassVarAccessors* Accessors = ClassVar.Accessors;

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

	WriteClassVarViaAccessors(Stack, Obj, VarProp, Accessors);
}

namespace
{
	struct FCallKey
	{
		UClass* Class;
		FName FunctionName;
		uint32 FunctionMapGeneration;

		bool operator==(const FCallKey&) const = default;
	};
}

static TCallSiteCache<FCallKey, UFunction*, [](const FCallKey& Key) { return FVerseFunctionRef::FindFunction(Key.Class, Key.FunctionName); }, 2048> CallCache;

UFunction* USolarisUtilLibrary::FindConversionFunction(const Verse::BPVerseInterop::FTypeConversion& Conversion, bool bToVerse)
{
	using EKind = Verse::BPVerseInterop::ETypeConversionKind;
	FName Name;
	switch (Conversion.Kind)
	{
	case EKind::String:    Name = bToVerse ? GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertFStringToVerseString) : GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertVerseStringToFString); break;
	case EKind::Int32:     Name = bToVerse ? GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertI32ToI64)             : GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertI64ToI32);             break;
	case EKind::Int8:      Name = bToVerse ? GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertI8ToI64)              : GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertI64ToI8);              break;
	case EKind::Byte:      Name = bToVerse ? GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertByteToI64)            : GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertI64ToByte);            break;
	case EKind::Float:     Name = bToVerse ? GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertF32ToF64)             : GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertF64ToF32);             break;
	case EKind::EnumInt32: Name = bToVerse ? GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertI32ToByte)            : GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertByteToI32);            break;
	case EKind::EnumInt64: Name = bToVerse ? GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertI64ToByte)            : GET_FUNCTION_NAME_CHECKED(USolarisUtilLibrary, ConvertByteToI64);            break;
	default:
		return nullptr;
	}
	return StaticClass()->FindFunctionByName(Name);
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
		Verse::BPVerseInterop::ConvertValue(DestinationProperty, Destination, SourceProperty, SourceValue);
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

void USolarisUtilLibrary::FlushCallSiteCaches()
{
	ClassVarCache.Empty();
	PredictsVarCache.Empty();
	CallCache.Empty();
}

DEFINE_FUNCTION(USolarisUtilLibrary::execCallFunctionByName)
{
	const uint8* CallSiteAddress = Stack.Code;
	P_GET_OBJECT(UObject, SelfObject);
	P_GET_PROPERTY(FNameProperty, FunctionName);
	if (Stack.bAbortingExecution)
	{
		return;
	}
	if (SelfObject == nullptr)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, TEXT("Attempting to call function from null object"));
		return;
	}
	if (FunctionName == NAME_None)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, TEXT("Could not get name of function being called"));
		return;
	}

	uint32 Generation = 0;
	UE_AUTORTFM_OPEN
	{
		Generation = UClass::FunctionMapGeneration.load(std::memory_order_relaxed);
	};
	UFunction* Function = CallCache.FindOrAdd(CallSiteAddress, FCallKey(SelfObject->GetClass(), FunctionName, Generation));
	if (!Function)
	{
		EnsureValidFunction(FVerseFunction(SelfObject, FunctionName), Stack);
		return;
	}
	SelfObject->CallFunction(Stack, RESULT_PARAM, Function);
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
	FVerseFunctionReport::GetRuntime().ReportFunction(FuncName, FuncQualifier);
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

	*static_cast<bool*>(RESULT_PARAM) = FVerseFunctionReport::CheckFunctionReportCVar();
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

DEFINE_FUNCTION(USolarisUtilLibrary::execInitializerSelf)
{
	// The caller's Self (FCodeGenerator::EmitInvocationIntrinsic). The analyzer already checked the type argument.
	P_GET_OBJECT(UObject, Object);
	P_FINISH;
	check(Object);

	// BPVM runs field initializers to build the CDO, and instances copy their fields from it. Best effort, since this
	// call cannot see the field that receives `Object`: refuse when the class has dynamic subobject instancing off.
	// With verse.UseDynamicSubobjectInstancing off, every package using InitializerSelf fails.
	if (!Object->GetClass()->ShouldUseDynamicSubobjectInstancing())
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal,
			TEXT("`InitializerSelf` needs dynamic subobject instancing, which is off for %s."),
			*GetNameSafe(Object->GetClass()));
		return;
	}

	if (RESULT_PARAM)
	{
		UE::FDynamicallyTypedValue Value;
		Value.InitializeAsType(UE::Verse::FRuntimeTypeObject::Get());
		*static_cast<TObjectPtr<UObject>*>(Value.GetDataPointer()) = Object;
		*static_cast<UE::FDynamicallyTypedValue*>(RESULT_PARAM) = Value;
	}
}

void USolarisUtilLibrary::CheckAllocateVar(FName PropertyName)
{
	if (Verse::FInstantiationScope::Get().bModuleTopLevel)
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
