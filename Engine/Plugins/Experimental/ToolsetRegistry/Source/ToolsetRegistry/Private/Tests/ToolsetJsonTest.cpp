// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetJsonTest.h"

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Misc/AutomationTest.h"

#include "Dom/JsonValue.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/JsonSchema.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "ToolsetRegistry/ToolsetJson.h"
#include "ToolsetRegistry/ToolCallAsyncResultString.h"
#include "Tests/ToolCallAsyncResultTest.h"

#if WITH_EDITOR

void UToolsetContainerTestObject::PostEditChangeChainProperty(FPropertyChangedChainEvent& Event)
{
	Super::PostEditChangeChainProperty(Event);

	FRecordedChangeEvent& Rec = RecordedNotifications.Emplace_GetRef();
	Rec.ChangeType = Event.ChangeType;

	if (const TDoubleLinkedList<FProperty*>::TDoubleLinkedListNode* ActiveNode =
		Event.PropertyChain.GetActiveNode())
	{
		if (FProperty* Prop = ActiveNode->GetValue())
		{
			Rec.ActivePropertyName = Prop->GetName();
		}
	}
	if (const TDoubleLinkedList<FProperty*>::TDoubleLinkedListNode* MemberNode =
		Event.PropertyChain.GetActiveMemberNode())
	{
		if (FProperty* Prop = MemberNode->GetValue())
		{
			Rec.MemberPropertyName = Prop->GetName();
		}
	}

	// Collect element index for each property node in the chain.
	for (const TDoubleLinkedList<FProperty*>::TDoubleLinkedListNode* Node =
		Event.PropertyChain.GetHead(); Node != nullptr; Node = Node->GetNextNode())
	{
		if (FProperty* Prop = Node->GetValue())
		{
			const int32 Idx = Event.GetArrayIndex(Prop->GetName());
			if (Idx != INDEX_NONE)
			{
				Rec.ElementIndices.Add(Prop->GetName(), Idx);
			}
		}
	}
}

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	TSharedPtr<FJsonObject> TestHasObjectField(
		FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema,
		const FString& RootObjectName, const TArrayView<FString>& FieldPath)
	{
		const TSharedPtr<FJsonObject>* MaybeObjectField = nullptr;
		TSharedPtr<FJsonObject> OutputObject;
		verify(FieldPath.Num() > 0);
		FString FieldName = FieldPath[0];
		FString ParentName =
			FieldPath.Num() > 1
			? FString::Printf(TEXT("%s.%s"), *RootObjectName, *FieldName)
			: RootObjectName;
		if (Schema.IsValid() &&
			Test.TestTrue(
				FString::Printf(TEXT("%s has field %s"), *ParentName, *FieldName),
				Schema->TryGetObjectField(*FieldName, MaybeObjectField) &&
				MaybeObjectField && MaybeObjectField->IsValid()) &&
			MaybeObjectField)
		{
			OutputObject =
				FieldPath.Num() > 1
				? TestHasObjectField(
					Test, *MaybeObjectField, ParentName, FieldPath.Right(FieldPath.Num() - 1))
				: *MaybeObjectField;
		}
		return OutputObject;
	}
}

BEGIN_DEFINE_SPEC(FToolsetJsonSpec, "AIAssistant.ToolsetRegistry.ToolsetJsonSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FToolsetJsonSpec)

void FToolsetJsonSpec::Define()
{
	using namespace UE::ToolsetRegistry::Internal;
	using namespace UE::ToolsetRegistry::Internal::ToolsetJson;

	It("Filters user visible properties schema", [this]()
	{
		TSharedPtr<FJsonObject> ClassSchema = StructToJsonSchema(
			UToolsetJsonTestObject::StaticClass(), true);
		if (!TestTrue("TestData", ClassSchema.IsValid())) return;
		const TSharedPtr<FJsonObject>* Properties = nullptr;
		if (!(TestTrue("Properties", ClassSchema->TryGetObjectField(TEXT("properties"), Properties)) &&
			Properties))
		{
			return;
		}
		TestTrue("Visible", Properties->Get()->HasField(TEXT("visibleProperty")));
		TestFalse("Hidden", Properties->Get()->HasField(TEXT("hiddenProperty")));
	});

	It("Filters user visible properties data", [this]()
	{
		TSharedPtr<FJsonObject> TestData = StructToJsonData(
			UToolsetJsonTestObject::StaticClass(), NewObject<UToolsetJsonTestObject>(), true);
		if (!TestTrue("TestData", TestData.IsValid())) return;
		TestTrue("Visible", TestData->HasField(TEXT("visibleProperty")));
		TestFalse("Hidden", TestData->HasField(TEXT("hiddenProperty")));
	});

	// These tests exercise range-checking of non-Flags enums, which the converter can only do where
	// it can classify the enum -- i.e. with the editor-only Bitflags metadata. In non-editor those
	// values are left to the default importer, so there is nothing to assert; the tests are compiled
	// out entirely (not early-returned, which would report a misleading pass).
#if WITH_METADATA
	It(TEXT("Rejects an out-of-range numeric enum value"), [this]()
	{
		// EToolsetEditCondMode has only Off(0)/On(1); 7 is undefined and would otherwise be
		// written to the enum raw by the default numeric import path.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("EnumProp"));
		if (!TestNotNull(TEXT("EnumProp"), Prop)) return;
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		bool bOk = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bOk]()
		{
			bOk = JsonDataToProperty(MakeShared<FJsonValueNumber>(7), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejected"), bOk);
		TestTrue(TEXT("Error names the enum"),
			Handler.GetException().Contains(TEXT("not a valid value for enum")));
		TestEqual(TEXT("Value unchanged on reject"),
			static_cast<int64>(Out.EnumProp), static_cast<int64>(EToolsetEditCondMode::Off));
	});
#endif // WITH_METADATA

	It(TEXT("Accepts a valid numeric enum value"), [this]()
	{
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("EnumProp"));
		if (!TestNotNull(TEXT("EnumProp"), Prop)) return;
		TestTrue(TEXT("Accepted"), JsonDataToProperty(MakeShared<FJsonValueNumber>(1), Prop,
			Prop->ContainerPtrToValuePtr<void>(&Out)));
		TestEqual(TEXT("Value is On"),
			static_cast<int64>(Out.EnumProp), static_cast<int64>(EToolsetEditCondMode::On));
	});

	It(TEXT("Accepts a valid enum name string"), [this]()
	{
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("EnumProp"));
		if (!TestNotNull(TEXT("EnumProp"), Prop)) return;
		TestTrue(TEXT("Accepted"), JsonDataToProperty(MakeShared<FJsonValueString>(TEXT("On")), Prop,
			Prop->ContainerPtrToValuePtr<void>(&Out)));
		TestEqual(TEXT("Value is On"),
			static_cast<int64>(Out.EnumProp), static_cast<int64>(EToolsetEditCondMode::On));
	});

	It(TEXT("Accepts a signed enum name that resolves to -1"), [this]()
	{
		// GetValueByNameString would return -1 (== INDEX_NONE) for this enumerator, so name import
		// must resolve by index to accept it. In editor the converter does this; in non-editor the
		// enum is left to the default importer, which also accepts the name.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("SignedProp"));
		if (!TestNotNull(TEXT("SignedProp"), Prop)) return;
		TestTrue(TEXT("Accepts name"), JsonDataToProperty(MakeShared<FJsonValueString>(TEXT("Invalid")), Prop,
			Prop->ContainerPtrToValuePtr<void>(&Out)));
		TestEqual(TEXT("Value is -1"), static_cast<int64>(Out.SignedProp), static_cast<int64>(-1));
	});

#if WITH_METADATA // DisplayName is editor-only metadata; these assert editor behavior
	It(TEXT("Accepts an enum value by its DisplayName"), [this]()
	{
		// EToolsetJsonDisplay::Ground has UMETA(DisplayName="Walking"); a user referring to the editor
		// label should resolve to Ground.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("DisplayProp"));
		if (!TestNotNull(TEXT("DisplayProp"), Prop)) return;
		TestTrue(TEXT("Accepts DisplayName"), JsonDataToProperty(
			MakeShared<FJsonValueString>(TEXT("Walking")), Prop,
			Prop->ContainerPtrToValuePtr<void>(&Out)));
		TestEqual(TEXT("Value is Ground"), static_cast<int64>(Out.DisplayProp),
			static_cast<int64>(EToolsetJsonDisplay::Ground));
	});

	It(TEXT("Still accepts the identifier for a DisplayName enum"), [this]()
	{
		// The DisplayName fallback must not break identifier resolution.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("DisplayProp"));
		if (!TestNotNull(TEXT("DisplayProp"), Prop)) return;
		TestTrue(TEXT("Accepts identifier"), JsonDataToProperty(
			MakeShared<FJsonValueString>(TEXT("Air")), Prop,
			Prop->ContainerPtrToValuePtr<void>(&Out)));
		TestEqual(TEXT("Value is Air"), static_cast<int64>(Out.DisplayProp),
			static_cast<int64>(EToolsetJsonDisplay::Air));
	});

	It(TEXT("Advertises meaningfully-different DisplayNames in the schema description"), [this]()
	{
		TSharedPtr<FJsonObject> Schema = StructToJsonSchema(FToolsetBScalarStruct::StaticStruct(), false);
		if (!TestTrue(TEXT("Schema"), Schema.IsValid())) return;
		const TSharedPtr<FJsonObject>* Properties = nullptr;
		if (!TestTrue(TEXT("properties"), Schema->TryGetObjectField(TEXT("properties"), Properties)) || !Properties) return;
		const TSharedPtr<FJsonObject>* DisplayField = nullptr;
		if (!TestTrue(TEXT("displayProp"),
			(*Properties)->TryGetObjectField(TEXT("displayProp"), DisplayField)) || !DisplayField) return;
		FString Description;
		(*DisplayField)->TryGetStringField(TEXT("description"), Description);
		TestTrue(TEXT("Mentions Walking"), Description.Contains(TEXT("Walking")));
		TestTrue(TEXT("Mentions Flying"), Description.Contains(TEXT("Flying")));
		// Water is UMETA(Hidden): its DisplayName must not be advertised.
		TestFalse(TEXT("Omits hidden Swimming"), Description.Contains(TEXT("Swimming")));
	});

	It(TEXT("Omits Hidden enumerators from the schema enum value list"), [this]()
	{
		// Water is UMETA(Hidden); the advertised value list must offer only the selectable identifiers
		// so the agent is never shown a value it cannot set.
		TSharedPtr<FJsonObject> Schema = StructToJsonSchema(FToolsetBScalarStruct::StaticStruct(), false);
		if (!TestTrue(TEXT("Schema"), Schema.IsValid())) return;
		const TSharedPtr<FJsonObject>* Properties = nullptr;
		if (!TestTrue(TEXT("properties"), Schema->TryGetObjectField(TEXT("properties"), Properties)) || !Properties) return;
		const TSharedPtr<FJsonObject>* DisplayField = nullptr;
		if (!TestTrue(TEXT("displayProp"),
			(*Properties)->TryGetObjectField(TEXT("displayProp"), DisplayField)) || !DisplayField) return;
		const TArray<TSharedPtr<FJsonValue>>* EnumArray = nullptr;
		if (!TestTrue(TEXT("enum"), (*DisplayField)->TryGetArrayField(TEXT("enum"), EnumArray)) || !EnumArray) return;
		TArray<FString> Names;
		for (const TSharedPtr<FJsonValue>& Entry : *EnumArray)
		{
			Names.Add(Entry->AsString());
		}
		TestTrue(TEXT("Offers Ground"), Names.Contains(TEXT("Ground")));
		TestTrue(TEXT("Offers Air"), Names.Contains(TEXT("Air")));
		TestFalse(TEXT("Omits hidden Water"), Names.Contains(TEXT("Water")));
	});

	It(TEXT("Rejects a Hidden enumerator by identifier"), [this]()
	{
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("DisplayProp"));
		if (!TestNotNull(TEXT("DisplayProp"), Prop)) return;
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		bool bOk = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bOk]()
		{
			bOk = JsonDataToProperty(MakeShared<FJsonValueString>(TEXT("Water")), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejected"), bOk);
		// The rejection message must not advertise the hidden value it just refused.
		TestFalse(TEXT("Error omits Water"), Handler.GetException().Contains(TEXT("Water")));
		TestEqual(TEXT("Value unchanged"),
			static_cast<int64>(Out.DisplayProp), static_cast<int64>(EToolsetJsonDisplay::Ground));
	});

	It(TEXT("Rejects a Hidden enumerator by DisplayName"), [this]()
	{
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("DisplayProp"));
		if (!TestNotNull(TEXT("DisplayProp"), Prop)) return;
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		bool bOk = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bOk]()
		{
			bOk = JsonDataToProperty(MakeShared<FJsonValueString>(TEXT("Swimming")), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejected"), bOk);
		TestEqual(TEXT("Value unchanged"),
			static_cast<int64>(Out.DisplayProp), static_cast<int64>(EToolsetJsonDisplay::Ground));
	});

	It(TEXT("Rejects a Hidden enumerator by number"), [this]()
	{
		// EToolsetJsonDisplay::Water == 2; IsValidEnumValue accepts it, so the Hidden guard is what
		// rejects it.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("DisplayProp"));
		if (!TestNotNull(TEXT("DisplayProp"), Prop)) return;
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		bool bOk = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bOk]()
		{
			bOk = JsonDataToProperty(MakeShared<FJsonValueNumber>(2), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejected"), bOk);
		TestEqual(TEXT("Value unchanged"),
			static_cast<int64>(Out.DisplayProp), static_cast<int64>(EToolsetJsonDisplay::Ground));
	});
#endif // WITH_METADATA

#if WITH_METADATA // non-Flags enum range-checking needs editor-only metadata; skipped otherwise
	It(TEXT("Rejects the auto-generated _MAX enum sentinel"), [this]()
	{
		// EToolsetEditCondMode is {Off=0, On=1}; UHT adds a hidden _MAX=2 that IsValidEnumValue
		// accepts. Without an explicit guard the sentinel would be written -- the value most
		// likely to hit a default-less switch.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("EnumProp"));
		if (!TestNotNull(TEXT("EnumProp"), Prop)) return;
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		bool bOk = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bOk]()
		{
			bOk = JsonDataToProperty(MakeShared<FJsonValueNumber>(2), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejected"), bOk);
		TestEqual(TEXT("Value unchanged"),
			static_cast<int64>(Out.EnumProp), static_cast<int64>(EToolsetEditCondMode::Off));
	});

	It(TEXT("Validates an enum-backed byte (TEnumAsByte) property"), [this]()
	{
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("ByteEnumProp"));
		if (!TestNotNull(TEXT("ByteEnumProp"), Prop)) return;
		TestTrue(TEXT("Accepts valid"), JsonDataToProperty(MakeShared<FJsonValueNumber>(1), Prop,
			Prop->ContainerPtrToValuePtr<void>(&Out)));
		TestEqual(TEXT("Value is Beta"), static_cast<int64>(Out.ByteEnumProp.GetValue()),
			static_cast<int64>(EToolsetJsonByteEnum::Beta));
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		bool bOk = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bOk]()
		{
			bOk = JsonDataToProperty(MakeShared<FJsonValueNumber>(9), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejects out-of-range"), bOk);
	});
#endif // WITH_METADATA

	It(TEXT("Accepts a valid bitflags combination"), [this]()
	{
		// First|Second = 3 is not a single enumerator but is a legal bitflags combination. In editor
		// the converter recognizes the Bitflags metadata and validates it as a bitfield (accepted);
		// in non-editor the enum is unconfirmable and left to the default importer -- accepted either
		// way.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("FlagsProp"));
		if (!TestNotNull(TEXT("FlagsProp"), Prop)) return;
		TestTrue(TEXT("Accepts combination"), JsonDataToProperty(MakeShared<FJsonValueNumber>(3), Prop,
			Prop->ContainerPtrToValuePtr<void>(&Out)));
		TestEqual(TEXT("Value is 3"), static_cast<int64>(Out.FlagsProp), static_cast<int64>(3));
	});

#if WITH_METADATA // meta=(Bitflags) is only recognizable as a bitmask in editor; skipped otherwise
	It(TEXT("Rejects an undefined bit in a bitflags enum"), [this]()
	{
		// EToolsetJsonFlags has settable bits 1 and 2 (First|Second = 3) and a Hidden bit 4; the value
		// 8 sets a bit that belongs to no defined flag and must be rejected even though it looks like a
		// combination.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("FlagsProp"));
		if (!TestNotNull(TEXT("FlagsProp"), Prop)) return;
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		bool bOk = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bOk]()
		{
			bOk = JsonDataToProperty(MakeShared<FJsonValueNumber>(8), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejects undefined bit"), bOk);
	});

	It(TEXT("Rejects a Hidden bit in a bitflags enum"), [this]()
	{
		// EToolsetJsonFlags::Third (bit 4) is UMETA(Hidden): a defined bit that IsValidEnumValueOrBitfield
		// would accept, but the agent must not be able to set it. First|Second (3) stays settable.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("FlagsProp"));
		if (!TestNotNull(TEXT("FlagsProp"), Prop)) return;
		TestTrue(TEXT("Accepts First|Second"), JsonDataToProperty(MakeShared<FJsonValueNumber>(3), Prop,
			Prop->ContainerPtrToValuePtr<void>(&Out)));
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		bool bOk = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bOk]()
		{
			bOk = JsonDataToProperty(MakeShared<FJsonValueNumber>(4), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejects hidden bit"), bOk);
	});
#endif // WITH_METADATA

	It(TEXT("Validates a runtime Flags enum as a bitfield (all builds)"), [this]()
	{
		// UENUM(Flags) sets the runtime EEnumFlags::Flags, so the converter validates it as a
		// bitfield in every build: Alpha|Beta = 3 is accepted, while bit 16 (undefined) is rejected.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("RuntimeFlagsProp"));
		if (!TestNotNull(TEXT("RuntimeFlagsProp"), Prop)) return;
		TestTrue(TEXT("Accepts Alpha|Beta"), JsonDataToProperty(MakeShared<FJsonValueNumber>(3), Prop,
			Prop->ContainerPtrToValuePtr<void>(&Out)));
		TestEqual(TEXT("Value is 3"), static_cast<int64>(Out.RuntimeFlagsProp), static_cast<int64>(3));
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		bool bOk = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bOk]()
		{
			bOk = JsonDataToProperty(MakeShared<FJsonValueNumber>(16), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejects undefined bit 16"), bOk);
	});

#if WITH_METADATA // Hidden is editor-only; in non-editor Delta (bit 8) can't be detected and stays settable
	It(TEXT("Rejects a Hidden bit in a runtime Flags enum"), [this]()
	{
		// EToolsetJsonRuntimeFlags::Delta (bit 8) is UMETA(Hidden): a defined flag the bitfield validator
		// accepts, but not settable by the agent. Rejected by number and by its authored name; visible
		// combinations stay settable.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("RuntimeFlagsProp"));
		if (!TestNotNull(TEXT("RuntimeFlagsProp"), Prop)) return;
		TestTrue(TEXT("Accepts Alpha|Gamma"), JsonDataToProperty(MakeShared<FJsonValueNumber>(5), Prop,
			Prop->ContainerPtrToValuePtr<void>(&Out)));
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		bool bByNumber = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bByNumber]()
		{
			bByNumber = JsonDataToProperty(MakeShared<FJsonValueNumber>(8), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejects hidden bit by number"), bByNumber);
		bool bByName = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bByName]()
		{
			bByName = JsonDataToProperty(MakeShared<FJsonValueString>(TEXT("Delta")), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejects hidden bit by name"), bByName);
	});
#endif // WITH_METADATA

	It(TEXT("Accepts a runtime Flags combination as a bitfield string"), [this]()
	{
		// "Alpha | Beta" is the engine's bitfield text form (as produced by editor copy-paste); a
		// runtime Flags enum accepts it, unlike the default JSON path which only takes a single name.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("RuntimeFlagsProp"));
		if (!TestNotNull(TEXT("RuntimeFlagsProp"), Prop)) return;
		TestTrue(TEXT("Accepts A|B string"), JsonDataToProperty(
			MakeShared<FJsonValueString>(TEXT("Alpha | Beta")), Prop,
			Prop->ContainerPtrToValuePtr<void>(&Out)));
		TestEqual(TEXT("Value is 3"), static_cast<int64>(Out.RuntimeFlagsProp), static_cast<int64>(3));
	});

	It(TEXT("Rejects a bitfield string with an unknown flag"), [this]()
	{
		// One unknown token makes the whole "A | B" string invalid.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("RuntimeFlagsProp"));
		if (!TestNotNull(TEXT("RuntimeFlagsProp"), Prop)) return;
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		bool bOk = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bOk]()
		{
			bOk = JsonDataToProperty(MakeShared<FJsonValueString>(TEXT("Alpha | Bogus")), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejected"), bOk);
	});

	It(TEXT("Exports a runtime Flags combination as a bitfield string"), [this]()
	{
		// The default enum export emits an empty string for a combined value; the converter emits the
		// "A | B" bitfield form so the combination round-trips.
		FToolsetBScalarStruct In;
		In.RuntimeFlagsProp = static_cast<EToolsetJsonRuntimeFlags>(3);
		TSharedPtr<FJsonObject> Data = StructToJsonData(FToolsetBScalarStruct::StaticStruct(), &In);
		if (!TestTrue(TEXT("Data"), Data.IsValid())) return;
		FString FieldValue;
		TestTrue(TEXT("Has runtimeFlagsProp string"),
			Data->TryGetStringField(TEXT("runtimeFlagsProp"), FieldValue));
		TestEqual(TEXT("Round-trips as bitfield string"), FieldValue, FString(TEXT("Alpha | Beta")));
	});

#if WITH_METADATA // non-Flags enum range-checking needs editor-only metadata; skipped otherwise
	It(TEXT("Rejects a fractional numeric enum value"), [this]()
	{
		// 1.9 must not be truncated to 1 (On) and silently accepted.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("EnumProp"));
		if (!TestNotNull(TEXT("EnumProp"), Prop)) return;
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		bool bOk = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bOk]()
		{
			bOk = JsonDataToProperty(MakeShared<FJsonValueNumber>(1.9), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejected"), bOk);
		TestEqual(TEXT("Value unchanged"),
			static_cast<int64>(Out.EnumProp), static_cast<int64>(EToolsetEditCondMode::Off));
	});

	It(TEXT("Rejects an integer-valued number that overflows int64"), [this]()
	{
		// 1e300 is integer-valued (passes the fractional guard) but exceeds INT64_MAX; casting it
		// to int64 would be undefined behavior, so it must be rejected before the cast.
		FToolsetBScalarStruct Out;
		FProperty* Prop = FToolsetBScalarStruct::StaticStruct()->FindPropertyByName(TEXT("EnumProp"));
		if (!TestNotNull(TEXT("EnumProp"), Prop)) return;
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		bool bOk = true;
		Handler.CaptureErrorsIn([&Out, Prop, &bOk]()
		{
			bOk = JsonDataToProperty(MakeShared<FJsonValueNumber>(1e300), Prop,
				Prop->ContainerPtrToValuePtr<void>(&Out));
		});
		TestFalse(TEXT("Rejected"), bOk);
	});
#endif // WITH_METADATA

	It(TEXT("Converts ToolCallAsyncResult return value to JSON schema"), [this]()
	{
		UFunction* Function = UToolCallAsyncResultReturnPropertyTest::FindTestFunction();
		if (!TestTrue(TEXT("Has test function"), Function != nullptr)) return;

		const TSharedPtr<FJsonObject> Schema = StructToJsonSchema(Function);
		const TSharedPtr<FJsonObject> ReturnValueSchema =
			TestHasObjectField(
				*this, Schema, TEXT("Function schema"),
				TArray<FString>{ TEXT("outputSchema"), TEXT("properties"), TEXT("returnValue") });
		if (!ReturnValueSchema) return;

		TestEqual(
			TEXT("Matches expected schema"),
			JsonToString(ReturnValueSchema.ToSharedRef()),
			JsonToString(PropertyToJsonSchema(Function->GetReturnProperty()).ToSharedRef()));
	});

	It(TEXT("Converts ToolCallAsyncResult to JSON"), [this]()
	{
		TObjectPtr<UToolCallAsyncResultString> ToolCallAsyncResult =
			NewObject<UToolCallAsyncResultString>();
		ToolCallAsyncResult->SetValue(TEXT("hello world"));

		FToolsetJsonTest TestIn;
		TestIn.TestToolCallAsyncResult = ToolCallAsyncResult;
		UStruct* Struct = FToolsetJsonTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName(TEXT("TestToolCallAsyncResult"));
		if (!TestTrue(TEXT("Has property"), Property != nullptr)) return;

		TSharedPtr<FJsonValue> JsonValue = PropertyToJsonData(
			Property, &TestIn.TestToolCallAsyncResult);
		if (!TestTrue(TEXT("Converted return value to JSON"), JsonValue.IsValid())) return;

		TestEqual(
			TEXT("Matches value JSON"),
			JsonToString(JsonValue.ToSharedRef()),
			ToolCallAsyncResult->GetValueAsJsonString());
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS

bool UToolsetEditCondTestObject::CanEditChange(const FProperty* InProperty) const
{
	if (InProperty && InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UToolsetEditCondTestObject, GatedByCanEditChange))
	{
		return bGateEnabled;
	}
	return Super::CanEditChange(InProperty);
}

#endif // WITH_EDITOR
