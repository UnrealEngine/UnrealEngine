// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "VerseVM/LegacyFunctionProperty.h"

BEGIN_DEFINE_SPEC(FVerseFunctionPropertyTestFixture,
	"VerseVMFunctionProperty",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FVerseFunctionPropertyTestFixture)

// Round trips a pair through the property, the way an asset holds one. Objects and names go through
// the proxy archive as strings, so the pair that comes back was resolved from what was written
// rather than copied.
static Verse::FLegacyFunction SerializeThroughProperty(const FVerseFunctionProperty& Property, const Verse::FLegacyFunction& Source)
{
	TArray<uint8> Buffer;
	{
		Verse::FLegacyFunction Written = Source;
		FMemoryWriter Writer(Buffer);
		FObjectAndNameAsStringProxyArchive Objects(Writer, /*bInLoadIfFindFails*/ false);
		FStructuredArchiveFromArchive Adapter(Objects);
		Property.SerializeItem(Adapter.GetSlot(), &Written, nullptr);
	}

	Verse::FLegacyFunction Read;
	FMemoryReader Reader(Buffer);
	FObjectAndNameAsStringProxyArchive Objects(Reader, /*bInLoadIfFindFails*/ false);
	FStructuredArchiveFromArchive Adapter(Objects);
	Property.SerializeItem(Adapter.GetSlot(), &Read, nullptr);
	return Read;
}

void FVerseFunctionPropertyTestFixture::Define()
{
	Describe("A Verse function property", [this]() {
		It("round trips the object and function name it was given", [this]() {
			// The on-disk layout is what BPVM wrote, and VerseVM has to keep reading it, so the pair
			// surviving a write and a read unchanged is the property's whole contract.
			TUniquePtr<FVerseFunctionProperty> Property =
				MakeUnique<FVerseFunctionProperty>(GetTransientPackage(), TEXT("FunctionUnderTest"));

			const Verse::FLegacyFunction Source(GetTransientPackage(), FName(TEXT("SomeMangledFunctionName")));
			const Verse::FLegacyFunction Read = SerializeThroughProperty(*Property, Source);

			TestTrue(TEXT("the pair survived the round trip"), Read == Source);
			TestEqual(TEXT("the object was resolved back"), Read.GetUObject(), (UObject*)GetTransientPackage());
			TestEqual(TEXT("the function name was preserved"), Read.GetFunctionName().ToString(), Source.GetFunctionName().ToString());
		});

		It("round trips a pair that names nothing", [this]() {
			// BPVM wrote an empty pair for a function field with no initializer, so this is a value
			// the format has to carry, not a degenerate case.
			TUniquePtr<FVerseFunctionProperty> Property =
				MakeUnique<FVerseFunctionProperty>(GetTransientPackage(), TEXT("FunctionUnderTest"));

			const Verse::FLegacyFunction Read = SerializeThroughProperty(*Property, Verse::FLegacyFunction());

			TestTrue(TEXT("the empty pair survived the round trip"), Read == Verse::FLegacyFunction());
			TestNull(TEXT("no object"), Read.GetUObject());
			TestTrue(TEXT("no function name"), Read.GetFunctionName().IsNone());
		});

		It("compares a pair against an absent default by its function name alone", [this]() {
			// Identical is called with a null B to mean "is this the default value", which decides
			// whether the field is written at all.
			TUniquePtr<FVerseFunctionProperty> Property =
				MakeUnique<FVerseFunctionProperty>(GetTransientPackage(), TEXT("FunctionUnderTest"));

			const Verse::FLegacyFunction Empty;
			const Verse::FLegacyFunction Named(GetTransientPackage(), FName(TEXT("SomeMangledFunctionName")));
			const Verse::FLegacyFunction Other(GetTransientPackage(), FName(TEXT("AnotherMangledFunctionName")));

			TestTrue(TEXT("an empty pair matches an absent default"), Property->Identical(&Empty, nullptr, PPF_None));
			TestFalse(TEXT("a named pair does not"), Property->Identical(&Named, nullptr, PPF_None));
			TestTrue(TEXT("a pair matches itself"), Property->Identical(&Named, &Named, PPF_None));
			TestFalse(TEXT("pairs naming different functions differ"), Property->Identical(&Named, &Other, PPF_None));
		});

		It("preserves the signature from generated property params", [this]() {
			UECodeGen_Private::FVerseFunctionPropertyParams Params{};
			Params.NameUTF8 = "FunctionUnderTest";
			Params.Flags = UECodeGen_Private::EPropertyGenFlags::VerseFunction;
			Params.ArrayDim = 1;
			Params.SignatureFunctionFunc = [](ETypeConstructPhase Phase) -> UFunction* {
				return Phase == ETypeConstructPhase::Outer ? NewObject<UFunction>(UObject::StaticClass()) : nullptr;
			};
			UFunction* Owner = NewObject<UFunction>(UObject::StaticClass());
			FVerseFunctionProperty* WithSignature = new FVerseFunctionProperty(Owner, Params);

			Params.NameUTF8 = "FunctionWithoutSignature";
			Params.SignatureFunctionFunc = nullptr;
			FVerseFunctionProperty* WithoutSignature = new FVerseFunctionProperty(Owner, Params);

			if (TestFalse(TEXT("properties with different signatures have different types"), WithSignature->SameType(WithoutSignature)))
			{
				TestEqual(TEXT("a property with a signature has a C++ type"), WithSignature->GetCPPType(nullptr, 0), FString(TEXT("FVerseFunction")));
			}
		});

		It("reports the object it holds to the garbage collector", [this]() {
			// The pair owns a strong reference; missing it would let the bound object be collected
			// out from under a loaded field.
			TUniquePtr<FVerseFunctionProperty> Property =
				MakeUnique<FVerseFunctionProperty>(GetTransientPackage(), TEXT("FunctionUnderTest"));

			TArray<const FStructProperty*> EncounteredStructProps;
			TestTrue(TEXT("contains a strong reference"),
				Property->ContainsObjectReference(EncounteredStructProps, EPropertyObjectReferenceType::Strong));
		});

		It("resolves nothing from a pair that names only half a function", [this]() {
			// Half a pair names nothing findable, and must not be mistaken for a resolvable function.
			const Verse::FLegacyFunction WithoutName(GetTransientPackage(), NAME_None);
			const Verse::FLegacyFunction WithoutObject(nullptr, FName(TEXT("SomeMangledFunctionName")));

			TestNull(TEXT("no function without a name"), WithoutName.FindFunction());
			TestNull(TEXT("no function without an object"), WithoutObject.FindFunction());
			TestFalse(TEXT("half a pair is not valid"), WithoutName.IsValid());
			TestFalse(TEXT("half a pair is not valid"), WithoutObject.IsValid());
		});
	});
}
