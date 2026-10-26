// Copyright Epic Games, Inc. All Rights Reserved.

// Must include its own header first
#include "VerseDynamicallyTypedValueLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseDynamicallyTypedValueLibrary)

#if WITH_VERSE_BPVM
#include "UObject/PropertyOptional.h"
#include "ULangUEUtils.h"
#include "UObject/DynamicallyTypedValue.h"
#include "UObject/Script.h"
#include "UObject/ScriptMacros.h"
#include "VerseVM/VBPVMDynamicProperty.h"
#include "VerseRuntimeType.h"
#include "VerseRuntimeTypeProperty.h"
#include "VerseValue.h"


#define IMPLEMENT_MAKE_RUNTIME_TYPE(TypeName) \
	DEFINE_FUNCTION(UVerseDynamicallyTypedValueLibrary::execMakeRuntimeType##TypeName) \
	{ \
		P_FINISH; \
		UE::Verse::FRuntimeType** Result = static_cast<UE::Verse::FRuntimeType**>(RESULT_PARAM); \
		*Result = &UE::Verse::FRuntimeType##TypeName::Get(); \
	}

IMPLEMENT_MAKE_RUNTIME_TYPE(Dynamic);
IMPLEMENT_MAKE_RUNTIME_TYPE(Logic);
IMPLEMENT_MAKE_RUNTIME_TYPE(Float);
IMPLEMENT_MAKE_RUNTIME_TYPE(Char8);
IMPLEMENT_MAKE_RUNTIME_TYPE(Char32);
IMPLEMENT_MAKE_RUNTIME_TYPE(Int64);
IMPLEMENT_MAKE_RUNTIME_TYPE(Rational);
IMPLEMENT_MAKE_RUNTIME_TYPE(String);
IMPLEMENT_MAKE_RUNTIME_TYPE(Name);
IMPLEMENT_MAKE_RUNTIME_TYPE(Class);
IMPLEMENT_MAKE_RUNTIME_TYPE(Object);
IMPLEMENT_MAKE_RUNTIME_TYPE(Function);

DEFINE_FUNCTION(UVerseDynamicallyTypedValueLibrary::execMakeRuntimeTypeArray)
{
	P_GET_PROPERTY(FVerseRuntimeTypeProperty, ElementType);
	P_FINISH;

	UE::Verse::FRuntimeType** Result = static_cast<UE::Verse::FRuntimeType**>(RESULT_PARAM);
	*Result = &UE::Verse::FRuntimeTypeArray::Get(*ElementType);
}

DEFINE_FUNCTION(UVerseDynamicallyTypedValueLibrary::execMakeRuntimeTypeMap)
{
	P_GET_PROPERTY(FVerseRuntimeTypeProperty, KeyType);
	P_GET_PROPERTY(FVerseRuntimeTypeProperty, ValueType);
	P_FINISH;

	UE::Verse::FRuntimeType** Result = static_cast<UE::Verse::FRuntimeType**>(RESULT_PARAM);
	*Result = &UE::Verse::FRuntimeTypeMap::Get(*KeyType, *ValueType);
}

DEFINE_FUNCTION(UVerseDynamicallyTypedValueLibrary::execMakeRuntimeTypeOption)
{
	P_GET_PROPERTY(FVerseRuntimeTypeProperty, ValueType);
	P_FINISH;

	UE::Verse::FRuntimeType** Result = static_cast<UE::Verse::FRuntimeType**>(RESULT_PARAM);
	*Result = &UE::Verse::FRuntimeTypeOption::Get(*ValueType);
}

DEFINE_FUNCTION(UVerseDynamicallyTypedValueLibrary::execMakeRuntimeTypeReference)
{
	P_GET_PROPERTY(FVerseRuntimeTypeProperty, ValueType);
	P_FINISH;

	UE::Verse::FRuntimeType** Result = static_cast<UE::Verse::FRuntimeType**>(RESULT_PARAM);
	*Result = &UE::Verse::FRuntimeTypeReference::Get(*ValueType);
}

DEFINE_FUNCTION(UVerseDynamicallyTypedValueLibrary::execMakeRuntimeTypeTuple)
{
	// Read a variable number of UE::FDynamicallyTypedValue arguments.
	TArray<UE::Verse::FRuntimeType*> ElementTypes;
	ElementTypes.Reserve(8);

	while (*Stack.Code != EX_EndFunctionParms)
	{
		UE::Verse::FRuntimeType* ElementType = nullptr;
		Stack.StepCompiledIn<FVerseRuntimeTypeProperty>(&ElementType);
		ElementTypes.Add(ElementType);
	};
	P_FINISH;

	UE::Verse::FRuntimeType* ResultType = nullptr;
	UE_AUTORTFM_OPEN
	{
		TArray<UE::Verse::FRuntimeType*> OutElementTypes = ElementTypes;

		ResultType = &UE::Verse::FRuntimeTypeTuple::Get(MoveTemp(OutElementTypes));
	};

	UE::Verse::FRuntimeType** Result = static_cast<UE::Verse::FRuntimeType**>(RESULT_PARAM);
	*Result = ResultType;
}

DEFINE_FUNCTION(UVerseDynamicallyTypedValueLibrary::execMakeRuntimeTypeStruct)
{
	P_GET_OBJECT(UScriptStruct, Struct);
	P_FINISH;
	UE::Verse::FRuntimeType** Result = static_cast<UE::Verse::FRuntimeType**>(RESULT_PARAM);
	*Result = &UE::Verse::FRuntimeTypeStruct::Get(Struct);
}

DEFINE_FUNCTION(UVerseDynamicallyTypedValueLibrary::execMakeRuntimeTypeEnum)
{
	P_GET_OBJECT(UEnum, Enum);
	P_FINISH;
	UE::Verse::FRuntimeType** Result = static_cast<UE::Verse::FRuntimeType**>(RESULT_PARAM);
	*Result = &UE::Verse::FRuntimeTypeEnum::Get(Enum);
}

DEFINE_FUNCTION(UVerseDynamicallyTypedValueLibrary::execConvertToDynamicallyTypedValue)
{
	UE::FDynamicallyTypedValue* Result = static_cast<UE::FDynamicallyTypedValue*>(RESULT_PARAM);

	P_GET_PROPERTY(FVerseRuntimeTypeProperty, RuntimeType);
	Result->InitializeAsType(*RuntimeType);

	if (UE::Verse::FRuntimeType::EKind::Reference == static_cast<UE::Verse::FRuntimeType&>(Result->GetType()).Kind)
	{
		Stack.MostRecentProperty = nullptr;
		Stack.MostRecentPropertyAddress = nullptr;
		Stack.StepCompiledIn<FProperty>(nullptr);
		auto& RefType = static_cast<UE::Verse::FRuntimeTypeReference&>(Result->GetType());
		RefType.SetRef(Result->GetDataPointer(), Stack.MostRecentProperty, Stack.MostRecentPropertyAddress);
	}
	else
	{
		Stack.StepCompiledIn<FProperty>(Result->GetDataPointer());
	}

	P_FINISH;
}

DEFINE_FUNCTION(UVerseDynamicallyTypedValueLibrary::execConvertFromDynamicallyTypedValue)
{
	P_GET_PROPERTY(FVerseRuntimeTypeProperty, RuntimeType);
	P_GET_PROPERTY_REF(FVerseDynamicProperty, DynamicallyTypedValue);
	P_FINISH;

	RuntimeType->DestroyValue(RESULT_PARAM);
	RuntimeType->InitializeValueFrom(
		RESULT_PARAM,
		DynamicallyTypedValue.GetDataPointer(),
		static_cast<const UE::Verse::FRuntimeType&>(DynamicallyTypedValue.GetType()));
}

DEFINE_FUNCTION(UVerseDynamicallyTypedValueLibrary::execDataOfDynamicallyTypedValue)
{
	P_GET_PROPERTY(FVerseRuntimeTypeProperty, RuntimeType);
	P_GET_PROPERTY_REF(FVerseDynamicProperty, DynamicallyTypedValue);
	P_GET_OBJECT(FProperty, Property);
	P_FINISH;

	if (RuntimeType != &DynamicallyTypedValue.GetType())
	{
		UE::FDynamicallyTypedValue Copy = DynamicallyTypedValue;
		DynamicallyTypedValue.InitializeAsType(*RuntimeType);
		RuntimeType->InitializeValueFrom(
			DynamicallyTypedValue.GetDataPointer(),
			Copy.GetDataPointer(),
			static_cast<const UE::Verse::FRuntimeType&>(Copy.GetType()));
	}

	Stack.MostRecentProperty = Property;
	Stack.MostRecentPropertyAddress = static_cast<uint8*>(DynamicallyTypedValue.GetDataPointer());
	
	if (RESULT_PARAM)
	{
		// This intrinsic is used in the same way that referencing a local may
		// be used - i.e., `MostRecentProperty` and `MostRecentPropertyAddress`
		// must be written to allow lvalue use, but also the `RESULT_PARAM`
		// must be written to allow rvalue use.
		DynamicallyTypedValue.GetType().DestroyValue(RESULT_PARAM);
		DynamicallyTypedValue.GetType().InitializeValueFromCopy(RESULT_PARAM, DynamicallyTypedValue.GetDataPointer());
	}
}

DEFINE_FUNCTION(UVerseDynamicallyTypedValueLibrary::execEqual)
{
	using UE::Verse::FRuntimeType;
	P_GET_PROPERTY_REF(FVerseDynamicProperty, Left);
	FVerseDynamicProperty* LeftProperty = CastFieldChecked<FVerseDynamicProperty>(Stack.MostRecentProperty);
	P_GET_PROPERTY_REF(FVerseDynamicProperty, Right);
	P_FINISH;
	if (!RESULT_PARAM)
	{
		return;
	}
	FOptionalPropertyLayout ResultLayout(LeftProperty);
	if (static_cast<const UE::Verse::FRuntimeType&>(Left.GetType()).AreEquivalent(Left.GetDataPointer(), static_cast<const FRuntimeType&>(Right.GetType()), Right.GetDataPointer()))
	{
		UE::FDynamicallyTypedValue* Result = static_cast<UE::FDynamicallyTypedValue*>(ResultLayout.MarkSetAndGetInitializedValuePointerToReplace(RESULT_PARAM));
		*Result = Left;
	}
	else
	{
		ResultLayout.MarkUnset(RESULT_PARAM);
	}
}

DEFINE_FUNCTION(UVerseDynamicallyTypedValueLibrary::execNotEqual)
{
	using UE::Verse::FRuntimeType;
	P_GET_PROPERTY_REF(FVerseDynamicProperty, Left);
	FVerseDynamicProperty* LeftProperty = CastFieldChecked<FVerseDynamicProperty>(Stack.MostRecentProperty);
	P_GET_PROPERTY_REF(FVerseDynamicProperty, Right);
	P_FINISH;
	if (!RESULT_PARAM)
	{
		return;
	}
	FOptionalPropertyLayout ResultLayout(LeftProperty);
	if (!static_cast<const FRuntimeType&>(Left.GetType()).AreEquivalent(Left.GetDataPointer(), static_cast<const FRuntimeType&>(Right.GetType()), Right.GetDataPointer()))
	{
		UE::FDynamicallyTypedValue* Result = static_cast<UE::FDynamicallyTypedValue*>(ResultLayout.MarkSetAndGetInitializedValuePointerToReplace(RESULT_PARAM));
		*Result = Left;
	}
	else
	{
		ResultLayout.MarkUnset(RESULT_PARAM);
	}
}
#endif
