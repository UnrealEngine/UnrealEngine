// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConvertOnLoadTests.h"
#include "IVerseNativeModule.h"
#include "Serialization/DuplicatedDataReader.h"
#include "Serialization/DuplicatedDataWriter.h"
#include "Serialization/DuplicatedObject.h"
#include "Serialization/LargeMemoryData.h"
#include "UObject/UObjectAnnotation.h"
#include "UObject/VerseClassProperty.h"
#include "VNITestHelper.h"
#include "VerseRuntimeTests.ConvertOnLoad.gen.h"
#include "VerseRuntimeTests.ConvertOnLoad.gen.ipp"
#include "VerseRuntimeTests.ConvertOnLoad.serialize_me.gen.ipp"
#include "VerseRuntimeTests.ConvertOnLoad.some_class.gen.ipp"
#include "VerseVM/VBPVMDynamicProperty.h"
#include "VerseVM/VBPVMFunctionProperty.h"
#include "VerseVM/VVMEnumeration.h"
#include "VerseVM/VVMFunction.h"
#include "VerseVM/VVMNames.h"

ULANG_THIRD_PARTY_INCLUDES_START
#include "Misc/AutomationTest.h"
ULANG_THIRD_PARTY_INCLUDES_END

namespace verse
{

namespace ConvertOnLoad
{

TOptional<verse::type> AreClassesEqual(verse::type lhs, verse::type rhs)
{
	TOptional<verse::type> Result;
	if (lhs.IsEqualUnsafeDoNotUse(rhs))
	{
		Result = lhs;
	}
	return Result;
}

} // namespace ConvertOnLoad
} // namespace verse

struct FDuplicateDataHelper
{
	FDuplicateDataHelper(UObject* SourceObject, UObject* DestObject, uint32 PortFlags)
		: Writer(
			DuplicatedObjectAnnotation, // Ref: Object annotation which stores the duplicated object for each source object
			ObjectData.Get(),           // Out: Serialized object data
			SourceObject,               // Source object to copy
			DestObject,                 // Destination object to copy into
			RF_NoFlags,                 // Flags to be copied for duplicated objects
			RF_NoFlags,                 // Flags to always set on duplicated objects
			EInternalObjectFlags::None, // Internal Flags to be copied for duplicated objects
			EInternalObjectFlags::None, // Internal Flags to always set on duplicated objects
			&InstanceGraph,             // Instancing graph
			PortFlags,                  // PortFlags
			true)                       // Assign duplicate external packages
		, Reader(
			  DuplicatedObjectAnnotation,
			  ObjectData.Get(),
			  PortFlags,
			  GetTransientPackage())
	{
		InstanceGraph.EnableSubobjectInstancing(false);
	}

	FPooledLargeMemoryData ObjectData;
	FDuplicatedObjectAnnotation DuplicatedObjectAnnotation;
	FObjectInstancingGraph InstanceGraph;

	FDuplicateDataWriter Writer;
	FDuplicateDataReader Reader;
};

//-------------------------------------------------------------------------------------------------
// FVerseVMConvertOnLoadTestFixture
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
//-------------------------------------------------------------------------------------------------

BEGIN_DEFINE_SPEC(FVerseVMConvertOnLoadTestFixture,
	"VerseVMVNI",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FVerseVMConvertOnLoadTestFixture)

void FVerseVMConvertOnLoadTestFixture::Define()
{
	using namespace Verse;

	Describe("When testing convert-on-load functionality", [this]() {
		It("the code should compile without errors", [this]() {
			FVNITestHelper::Begin();
		});

		It("A BPVM-serialized object should serialize, deserialize, convert-on-load and contain valid values", [this]() {
			FRunningContext Context = FRunningContextPromise{};

			UClass* VerseVMClass = verse::serialize_me::StaticClass();

			// 1) Construct a BPVM-style class
			// Use the VerseVM class as a template
			UClass* BPVMClass = NewObject<UClass>(GetTransientPackage(), TEXT("serialize_me_bpvm"), RF_Public | RF_Transient);
			BPVMClass->SetSuperStruct(UObject::StaticClass());
			BPVMClass->ClassWithin = UObject::StaticClass();
			FField** PrevBPVMProperty = &BPVMClass->ChildProperties;
			for (TFieldIterator<FProperty> VerseVMProperty(VerseVMClass); VerseVMProperty; ++VerseVMProperty)
			{
				FDuplicateDataHelper Helper(VerseVMClass, nullptr, EPropertyPortFlags::PPF_None);

				// Make a copy of each associated native property and attach to the new class
				// All properties MUST be FVRestValuePropertys
				FVRestValueProperty* RestValueProperty = CastFieldChecked<FVRestValueProperty>(*VerseVMProperty);
				FProperty* LegacyProperty = RestValueProperty->GetOrCreateLegacyProperty(Context);
				check(LegacyProperty);
				SerializeSingleField(Helper.Writer, LegacyProperty, VerseVMClass);
				FField* DuplicatedProperty;
				SerializeSingleField(Helper.Reader, DuplicatedProperty, BPVMClass);

				*PrevBPVMProperty = DuplicatedProperty;
				PrevBPVMProperty = &DuplicatedProperty->Next;
			}
			*PrevBPVMProperty = nullptr;
			BPVMClass->StaticLink(true);
			BPVMClass->Bind();
			BPVMClass->GetDefaultObject(); // Create (blank) CDO

			// 2) Create and populate the BPVM-style object
			UObject* BPVMObject = NewObject<UObject>(GetTransientPackage(), BPVMClass, NAME_None);
			// MyFalseLogic
			FBoolProperty* MyFalseLogicProperty = CastFieldChecked<FBoolProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0x6EBBA008_MyFalseLogic")));
			MyFalseLogicProperty->SetPropertyValue_InContainer(BPVMObject, false);
			// MyTrueLogic
			FBoolProperty* MyTrueLogicProperty = CastFieldChecked<FBoolProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0xCF3FDC6B_MyTrueLogic")));
			MyTrueLogicProperty->SetPropertyValue_InContainer(BPVMObject, true);
			// MyInt
			FInt64Property* MyIntProperty = CastFieldChecked<FInt64Property>(BPVMClass->FindPropertyByName(TEXT("__verse_0xD2889702_MyInt")));
			MyIntProperty->SetPropertyValue_InContainer(BPVMObject, 42);
			// MyFloat
			FDoubleProperty* MyFloatProperty = CastFieldChecked<FDoubleProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0x58F4E99E_MyFloat")));
			MyFloatProperty->SetPropertyValue_InContainer(BPVMObject, 4711.0);
			// MyRational
			FStructProperty* MyRationalProperty = CastFieldChecked<FStructProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0x94AA8BAF_MyRational")));
			FInt64Property* MyRationalNumeratorProperty = CastFieldChecked<FInt64Property>(MyRationalProperty->Struct->FindPropertyByName(TEXT("Numerator")));
			FInt64Property* MyRationalDenominatorProperty = CastFieldChecked<FInt64Property>(MyRationalProperty->Struct->FindPropertyByName(TEXT("Denominator")));
			void* MyRationalData = MyRationalProperty->ContainerPtrToValuePtr<void>(BPVMObject);
			MyRationalNumeratorProperty->SetPropertyValue_InContainer(MyRationalData, 66);
			MyRationalDenominatorProperty->SetPropertyValue_InContainer(MyRationalData, 99);
			// MyChar8
			FByteProperty* MyChar8Property = CastFieldChecked<FByteProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0x936A95AB_MyChar8")));
			MyChar8Property->SetPropertyValue_InContainer(BPVMObject, 'V');
			// MyChar32
			FIntProperty* MyChar32Property = CastFieldChecked<FIntProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0xE3F78B81_MyChar32")));
			MyChar32Property->SetPropertyValue_InContainer(BPVMObject, U'😀');
			// MyType
			FObjectProperty* MyTypeProperty = CastFieldChecked<FObjectProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0xB8E86E8D_MyType")));
			MyTypeProperty->SetPropertyValue_InContainer(BPVMObject, VerseVMClass);
			// MyObject
			FObjectProperty* MyObjectProperty = CastFieldChecked<FObjectProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0xD52E97A4_MyObject")));
			verse::some_class* SomeObject = NewObject<verse::some_class>(GetTransientPackage(), NAME_None);
			SomeObject->SomeInt.Init(1234567890, SomeObject);
			MyObjectProperty->SetPropertyValue_InContainer(BPVMObject, SomeObject);
			// MyTuple
			FStructProperty* MyTupleProperty = CastFieldChecked<FStructProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0x174E9182_MyTuple")));
			FInt64Property* Elem0Property = CastFieldChecked<FInt64Property>(MyTupleProperty->Struct->FindPropertyByName(TEXT("__verse_0x18E3F084_Elem0")));
			FDoubleProperty* Elem1Property = CastFieldChecked<FDoubleProperty>(MyTupleProperty->Struct->FindPropertyByName(TEXT("__verse_0x7D844C3C_Elem1")));
			FStructProperty* Elem2Property = CastFieldChecked<FStructProperty>(MyTupleProperty->Struct->FindPropertyByName(TEXT("__verse_0x932BF92E_Elem2")));
			FInt64Property* Elem2NumeratorProperty = CastFieldChecked<FInt64Property>(Elem2Property->Struct->FindPropertyByName(TEXT("Numerator")));
			FInt64Property* Elem2DenominatorProperty = CastFieldChecked<FInt64Property>(Elem2Property->Struct->FindPropertyByName(TEXT("Denominator")));
			void* MyTupleData = MyTupleProperty->ContainerPtrToValuePtr<void>(BPVMObject);
			void* Elem2Data = Elem2Property->ContainerPtrToValuePtr<void>(MyTupleData);
			Elem0Property->SetPropertyValue_InContainer(MyTupleData, 42);
			Elem1Property->SetPropertyValue_InContainer(MyTupleData, 0.25);
			Elem2NumeratorProperty->SetPropertyValue_InContainer(Elem2Data, 1);
			Elem2DenominatorProperty->SetPropertyValue_InContainer(Elem2Data, 7);
			// MyEnum
			FEnumProperty* MyEnumProperty = CastFieldChecked<FEnumProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0x4F65F530_MyEnum")));
			UVerseEnum* VerseEnum = CastChecked<UVerseEnum>(MyEnumProperty->GetEnum());
			Verse::VEnumerator* DeweyEnumerator = VerseEnum->Enumeration->GetEnumerator(Verse::VUniqueString::New(Context, "Dewey"));
			check(DeweyEnumerator);
			FByteProperty* MyEnumUnderlyingProperty = CastFieldChecked<FByteProperty>(MyEnumProperty->GetUnderlyingProperty());
			MyEnumUnderlyingProperty->SetPropertyValue_InContainer(MyEnumProperty->ContainerPtrToValuePtr<void>(BPVMObject), (uint8)DeweyEnumerator->GetIntValue());
			// MyArray
			FArrayProperty* MyArrayProperty = CastFieldChecked<FArrayProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0x31AED5D9_MyArray")));
			FArrayProperty* MyArrayInnerProperty = CastFieldChecked<FArrayProperty>(MyArrayProperty->Inner);
			FInt64Property* MyArrayInnerInnerProperty = CastFieldChecked<FInt64Property>(MyArrayInnerProperty->Inner);
			FScriptArrayHelper MyArray(MyArrayProperty, MyArrayProperty->GetPropertyValuePtr_InContainer(BPVMObject));
			MyArray.AddValues(3);
			for (int32 OuterIndex = 0; OuterIndex < MyArray.Num(); ++OuterIndex)
			{
				FScriptArrayHelper MyInnerArray(MyArrayInnerProperty, MyArrayInnerProperty->GetPropertyValuePtr_InContainer(MyArray.GetElementPtr(OuterIndex)));
				MyInnerArray.AddValues(3);
				for (int32 InnerIndex = 0; InnerIndex < MyInnerArray.Num(); ++InnerIndex)
				{
					const int64 ElemValue = OuterIndex * 3 + InnerIndex + 1;
					MyArrayInnerInnerProperty->SetPropertyValue_InContainer(MyInnerArray.GetElementPtr(InnerIndex), ElemValue);
				}
			}
			// MyString
			FVerseStringProperty* MyStringProperty = CastFieldChecked<FVerseStringProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0x09C4854D_MyString")));
			MyStringProperty->SetPropertyValue_InContainer(BPVMObject, "supercalifragilisticexpialidocious");
			// MyMap
			FMapProperty* MyMapProperty = CastFieldChecked<FMapProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0x5636D357_MyMap")));
			FScriptMapHelper MyMap(MyMapProperty, MyMapProperty->ContainerPtrToValuePtr<void>(BPVMObject));
			int64 Key, Value;
			MyMap.AddPair(&(Key = 1), &(Value = 1));
			MyMap.AddPair(&(Key = 2), &(Value = 4));
			MyMap.AddPair(&(Key = 3), &(Value = 9));
			MyMap.AddPair(&(Key = 4), &(Value = 16));
			// MyVar
			FInt64Property* MyVarProperty = CastFieldChecked<FInt64Property>(BPVMClass->FindPropertyByName(TEXT("__verse_0x2FB75080_MyVar")));
			MyVarProperty->SetPropertyValue_InContainer(BPVMObject, 19);
			// MySetOption
			FOptionalProperty* MySetOptionProperty = CastFieldChecked<FOptionalProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0xAE42312E_MySetOption")));
			FInt64Property* MySetOptionValueProperty = CastFieldChecked<FInt64Property>(MySetOptionProperty->GetValueProperty());
			void* ValueData = MySetOptionProperty->MarkSetAndGetInitializedValuePointerToReplace(MySetOptionProperty->ContainerPtrToValuePtr<void>(BPVMObject));
			MySetOptionValueProperty->SetPropertyValue_InContainer(ValueData, 6502);
			// MyUnsetOption
			FOptionalProperty* MyUnsetOptionProperty = CastFieldChecked<FOptionalProperty>(BPVMClass->FindPropertyByName(TEXT("__verse_0xD4041FA6_MyUnsetOption")));
			MyUnsetOptionProperty->MarkUnset(MyUnsetOptionProperty->ContainerPtrToValuePtr<void>(BPVMObject));

			// MyScaleFunction, MyCombineFunction, MyConstantFunction
			// BPVM named a function as the object it is bound to plus the mangled name of a UFunction on
			// that object's class; for a module-scoped function that object is the module itself. These
			// name the opposite function of each field's own default, so the checks in IsValid can only
			// pass on a value that was actually converted.
			FString ModulePackagePath = FString(Verse::Names::GetUPackagePathForVni<TCHAR>(TEXT("Engine"), TEXT("VerseRuntimeTests")));
			UPackage* ModulePackage = FindObjectChecked<UPackage>(nullptr, *ModulePackagePath);
			UObject* ConvertOnLoadModule = FindObjectChecked<UClass>(ModulePackage, TEXT("ConvertOnLoad"))->GetDefaultObject();

			auto SetLegacyFunction = [BPVMObject, BPVMClass, ConvertOnLoadModule](const TCHAR* PropertyName, FUtf8StringView DecoratedFunctionName) {
				// The BPVM class's properties carry mangled names, so mangle the Verse name to match.
				FVerseFunctionProperty* Property = CastFieldChecked<FVerseFunctionProperty>(
					BPVMClass->FindPropertyByName(Verse::Names::VersePropToUEFName(PropertyName)));

				const FUtf8StringView ScopePath = UTF8TEXTVIEW("/Verse.org/Tests/VerseRuntimeTests/ConvertOnLoad");
				Property->SetPropertyValue_InContainer(BPVMObject,
					FVerseFunctionRef(
						ConvertOnLoadModule,
						Verse::Names::VerseFuncToUEFName(FString(Verse::Names::GetDecoratedName(ScopePath, DecoratedFunctionName)))));
			};

			SetLegacyFunction(TEXT("MyScaleFunction"), UTF8TEXTVIEW("Negate(:int)"));
			SetLegacyFunction(TEXT("MyCombineFunction"), UTF8TEXTVIEW("Difference(:int,:?int)"));
			// No parentheses: a decorated name only carries a parameter list when there are parameters.
			SetLegacyFunction(TEXT("MyConstantFunction"), UTF8TEXTVIEW("One"));

			auto SetDynamicProperty = [BPVMObject, BPVMClass](const TCHAR* PropertyName, UE::FDynamicallyTypedValueType& Type, const auto& InValue) {
				FVerseDynamicProperty* Property = CastFieldChecked<FVerseDynamicProperty>(BPVMClass->FindPropertyByName(PropertyName));
				UE::FDynamicallyTypedValue DynamicallyTypedValue;
				DynamicallyTypedValue.InitializeAsType(Type);
				Type.InitializeValueFromCopy(DynamicallyTypedValue.GetDataPointer(), &InValue);
				Property->SetPropertyValue_InContainer(BPVMObject, DynamicallyTypedValue);
			};

			SetDynamicProperty(TEXT("__verse_0xD0BFF24B_MyDynamicFalseLogic"), UE::Verse::FRuntimeTypeLogic::Get(), false);
			SetDynamicProperty(TEXT("__verse_0xBE827A4C_MyDynamicTrueLogic"), UE::Verse::FRuntimeTypeLogic::Get(), true);
			SetDynamicProperty(TEXT("__verse_0x976D1A4E_MyDynamicInt"), UE::Verse::FRuntimeTypeInt64::Get(), int64(42));
			SetDynamicProperty(TEXT("__verse_0x2F032191_MyDynamicFloat"), UE::Verse::FRuntimeTypeFloat::Get(), double(4711.0));
			SetDynamicProperty(TEXT("__verse_0x843170EB_MyDynamicRational"), UE::Verse::FRuntimeTypeRational::Get(), FVerseRational{66, 99});
			SetDynamicProperty(TEXT("__verse_0xE49D5DA4_MyDynamicChar8"), UE::Verse::FRuntimeTypeChar8::Get(), verse::char8('V'));
			SetDynamicProperty(TEXT("__verse_0x444A7454_MyDynamicChar32"), UE::Verse::FRuntimeTypeChar32::Get(), verse::char32(U'😀'));
			SetDynamicProperty(TEXT("__verse_0x60B9598D_MyDynamicTuple"),
				UE::Verse::FRuntimeTypeTuple::Get({
					&UE::Verse::FRuntimeTypeInt64::Get(), &UE::Verse::FRuntimeTypeFloat::Get(), &UE::Verse::FRuntimeTypeRational::Get()
            }),
				TTuple<int64, double, FVerseRational>{42, 0.25, FVerseRational{1, 7}});
			SetDynamicProperty(TEXT("__verse_0xB63451C2_MyDynamicEnum"), UE::Verse::FRuntimeTypeEnum::Get(VerseEnum), UE::Verse::EVerseAnyEnum(DeweyEnumerator->GetIntValue()));
			SetDynamicProperty(TEXT("__verse_0x46591DD6_MyDynamicArray"),
				UE::Verse::FRuntimeTypeArray::Get(UE::Verse::FRuntimeTypeArray::Get(UE::Verse::FRuntimeTypeInt64::Get())),
				TArray<TArray<int64>>{
					TArray<int64>{1, 2, 3},
					TArray<int64>{4, 5, 6},
					TArray<int64>{7, 8, 9}
            });
			SetDynamicProperty(TEXT("__verse_0xAE797A98_MyDynamicString"), UE::Verse::FRuntimeTypeString::Get(), verse::string("supercalifragilisticexpialidocious"));
			SetDynamicProperty(TEXT("__verse_0x13D35E1B_MyDynamicMap"),
				UE::Verse::FRuntimeTypeMap::Get(UE::Verse::FRuntimeTypeInt64::Get(), UE::Verse::FRuntimeTypeInt64::Get()),
				TMap<int64, int64>{
					{1,  1},
					{2,  4},
					{3,  9},
					{4, 16}
            });
			SetDynamicProperty(TEXT("__verse_0x6A52DDCC_MyDynamicVar"), UE::Verse::FRuntimeTypeInt64::Get(), int64(19));
			SetDynamicProperty(TEXT("__verse_0xDFFF9709_MyDynamicSetOption"), UE::Verse::FRuntimeTypeOption::Get(UE::Verse::FRuntimeTypeInt64::Get()), TOptional<int64>(6502));
			SetDynamicProperty(TEXT("__verse_0x5DBAE33B_MyDynamicUnsetOption"), UE::Verse::FRuntimeTypeOption::Get(UE::Verse::FRuntimeTypeInt64::Get()), TOptional<int64>());

			// 3) Serialize/deserialize the object
			verse::serialize_me* DeserializedObject = NewObject<verse::serialize_me>(GetTransientPackage(), TEXT("deserialized_versevm"));
			FDuplicateDataHelper Helper(BPVMObject, DeserializedObject, EPropertyPortFlags::PPF_DuplicateForPIE); // PPF_DuplicateForPIE enables property type conversion
			BPVMObject->Serialize(Helper.Writer);
			DeserializedObject->Serialize(Helper.Reader); // The conversion will occur in FVRestValueProperty::ConvertFromType()

			// 4) Validate the object
			TIfNoRuntimeError<TOptional<EVerseTrue>> Result = FDecidesContext::Transact(
				[&](FDecidesContext DecidesContext) -> TOptional<TOptional<EVerseTrue>> {
					return verse::ConvertOnLoad::IsValid(verse::FExecutionContext::GetActiveContext(), DecidesContext, DeserializedObject);
				});
			check(Result.IsSet() && Result->IsSet());

			// 5) Clean up
			DeserializedObject->ClearFlags(RF_NeedPostLoad | RF_NeedPostLoadSubobjects); // Gets set by duplication
		});

		It("VNI test helper should shut down without issue", [this]() {
			FVNITestHelper::End();
		});
	});
}
#endif
