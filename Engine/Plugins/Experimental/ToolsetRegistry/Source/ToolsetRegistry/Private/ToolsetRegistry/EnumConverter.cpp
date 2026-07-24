// Copyright Epic Games, Inc. All Rights Reserved.

#include "EnumConverter.h"

#include "Dom/JsonValue.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "Math/UnrealMathUtility.h"
#include "ToolsetRegistry/RaiseScriptError.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

namespace UE::ToolsetRegistry
{
	namespace
	{
		// Returns the UEnum backing an enum property (FEnumProperty or an enum-typed FByteProperty),
		// or nullptr for any other property.
		const UEnum* GetPropertyEnum(const FProperty* Property)
		{
			if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
			{
				return EnumProperty->GetEnum();
			}
			if (const FByteProperty* ByteProperty = CastField<FByteProperty>(Property))
			{
				return ByteProperty->Enum;
			}
			return nullptr;
		}

		// The numeric property to write the resolved enum value through: the underlying property for
		// an FEnumProperty, or the FByteProperty itself (which is an FNumericProperty).
		FNumericProperty* GetEnumUnderlyingNumeric(FProperty* Property)
		{
			if (FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
			{
				return EnumProperty->GetUnderlyingProperty();
			}
			return CastField<FByteProperty>(Property);
		}

		// True when Value is the enum's trailing MAX sentinel. UHT appends (or the author writes) a
		// MAX entry as the last enumerator; ContainsExistingMax() reports its presence. It passes
		// IsValidEnumValue but isn't a real value and is the one most likely to fall into a
		// default-less switch. Detecting it by position (rather than a "_MAX" name suffix) avoids
		// false-rejecting a legitimately-authored value whose name merely ends in "_MAX".
		bool IsMaxSentinel(const UEnum* Enum, int64 Value)
		{
			const int32 Num = Enum->NumEnums();
			return Enum->ContainsExistingMax() && Num > 0 && Value == Enum->GetValueByIndex(Num - 1);
		}

		// Whether the enumerator at Index is marked UMETA(Hidden) -- an editor-only convention for a
		// value that is not user-selectable (excluded from combo boxes). Hidden is WITH_METADATA
		// metadata, so this is always false in non-editor builds (where it can't be detected).
		bool IsHiddenEnumerator(const UEnum* Enum, int32 Index)
		{
#if WITH_METADATA
			return Enum->HasMetaData(TEXT("Hidden"), Index);
#else
			return false;
#endif
		}

		// Whether Value maps to a Hidden enumerator. INDEX_NONE (value not a defined enumerator) is
		// not hidden -- range validation handles that case.
		bool IsHiddenValue(const UEnum* Enum, int64 Value)
		{
			const int32 Index = Enum->GetIndexByValue(Value);
			return Index != INDEX_NONE && IsHiddenEnumerator(Enum, Index);
		}

		// "0=Off, 1=On" for rejection messages; skips the trailing MAX sentinel and Hidden enumerators,
		// matching the (non-hidden) values the agent is actually allowed to set.
		FString ValidValues(const UEnum* Enum)
		{
			FString Result;
			const int32 Count = Enum->NumEnums() - (Enum->ContainsExistingMax() ? 1 : 0);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				if (IsHiddenEnumerator(Enum, Index))
				{
					continue;
				}
				Result += FString::Printf(TEXT("%s%lld=%s"),
					Result.IsEmpty() ? TEXT("") : TEXT(", "),
					Enum->GetValueByIndex(Index), *Enum->GetNameStringByIndex(Index));
			}
			return Result;
		}

		// The bitwise OR of every settable flag value: defined flags, excluding the trailing MAX
		// sentinel and any Hidden enumerator (so a bit reachable only through a hidden flag is not
		// settable). A bit shared by a hidden composite flag and a visible single flag stays settable
		// because the visible flag contributes it. Hidden is editor-only, so in non-editor this is the
		// full set of defined bits (nothing is stripped).
		int64 SettableFlagBits(const UEnum* Enum)
		{
			int64 Bits = 0;
			const int32 Count = Enum->NumEnums() - (Enum->ContainsExistingMax() ? 1 : 0);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				if (IsHiddenEnumerator(Enum, Index))
				{
					continue;
				}
				Bits |= Enum->GetValueByIndex(Index);
			}
			return Bits;
		}

		// Whether Value is acceptable for this enum, honoring bitmask semantics:
		//  - UENUM(Flags) (runtime flag, all builds): the engine's bitfield-aware validator, further
		//    restricted so no bit reachable only through a Hidden flag can be set.
		//  - UENUM(meta=(Bitflags)) (editor only): every set bit must belong to a settable (defined,
		//    non-Hidden) flag.
		//  - plain enum: a single defined enumerator that isn't the trailing MAX sentinel or Hidden.
		bool IsAcceptableEnumValue(const UEnum* Enum, int64 Value)
		{
			if (Enum->HasAnyEnumFlags(EEnumFlags::Flags))
			{
				return Enum->IsValidEnumValueOrBitfield(Value) && (Value & ~SettableFlagBits(Enum)) == 0;
			}
#if WITH_METADATA
			if (Enum->HasMetaData(TEXT("Bitflags")))
			{
				return (Value & ~SettableFlagBits(Enum)) == 0;
			}
#endif
			return Enum->IsValidEnumValue(Value) && !IsMaxSentinel(Enum, Value) && !IsHiddenValue(Enum, Value);
		}

		// Index of the enumerator whose editor-facing DisplayName matches Input (case-insensitive),
		// skipping the trailing MAX sentinel; INDEX_NONE if none. Resolving by index (not value) keeps
		// a legitimately -1-valued enumerator distinguishable from "not found". First match wins on the
		// rare duplicate-DisplayName collision.
		int32 IndexByDisplayName(const UEnum* Enum, const FString& Input)
		{
			const int32 Count = Enum->NumEnums() - (Enum->ContainsExistingMax() ? 1 : 0);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				if (Input.Equals(Enum->GetDisplayNameTextByIndex(Index).ToString(), ESearchCase::IgnoreCase))
				{
					return Index;
				}
			}
			return INDEX_NONE;
		}
	}

	FString FToolsetEnumConverter::GetName() const
	{
		static FString Name(TEXT("EnumConverter"));
		return Name;
	}

	bool FToolsetEnumConverter::CanConvertProperty(TNotNull<const FProperty*> Property)
	{
		const UEnum* Enum = GetPropertyEnum(Property);
		if (!Enum)
		{
			return false;
		}
		// Validate any enum we can classify. UENUM(Flags) sets a runtime flag (visible in every
		// build), so those are validated everywhere (as bitfields). UENUM(meta=(Bitflags)) sets only
		// editor metadata (UHT never maps it to the runtime flag), so in non-editor a non-Flags enum
		// can't be told apart from a plain one -- skip it there and leave the value to the default
		// importer rather than risk rejecting a valid bitmask combination.
		if (Enum->HasAnyEnumFlags(EEnumFlags::Flags))
		{
			return true;
		}
#if WITH_METADATA
		return true;
#else
		return false;
#endif
	}

	TSharedPtr<FJsonObject> FToolsetEnumConverter::PropertyToJsonSchema(
		TNotNull<const FProperty*> Property)
	{
		// Delegate to the engine default enum schema (a name-based string enum whose values are the
		// authored identifiers). The schema generator itself advertises meaningfully-different
		// DisplayNames in the property description. A plain filter (no custom callback) prevents
		// recursing back into this converter.
		FJsonSchemaPropertyFilter Filter;
		TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Property, Filter);

		// Drop Hidden enumerators from the advertised value list so the agent never sees a value it
		// isn't allowed to set (import rejects them too). The engine's shared generator emits every
		// authored name; the filtering is kept local to this converter rather than changing the shape
		// for the generator's other consumers. In non-editor IsHiddenEnumerator is always false, so the
		// list is unchanged there. IndexByNameString(CheckAuthoredName) maps each schema entry (an
		// authored name) back to its enumerator; an unrecognized entry is kept.
		const UEnum* Enum = GetPropertyEnum(Property);
		const TArray<TSharedPtr<FJsonValue>>* EnumArray = nullptr;
		if (Enum && Schema.IsValid() && Schema->TryGetArrayField(TEXT("enum"), EnumArray))
		{
			TArray<TSharedPtr<FJsonValue>> Filtered;
			for (const TSharedPtr<FJsonValue>& Entry : *EnumArray)
			{
				const int32 Index = Enum->GetIndexByNameString(
					Entry->AsString(), EGetByNameFlags::CheckAuthoredName);
				if (Index == INDEX_NONE || !IsHiddenEnumerator(Enum, Index))
				{
					Filtered.Add(Entry);
				}
			}
			Schema->SetArrayField(TEXT("enum"), Filtered);
		}
		return Schema;
	}

	TSharedPtr<FJsonValue> FToolsetEnumConverter::PropertyToDefault(
		TNotNull<const FProperty*> Property, const FString& DefaultString)
	{
		// Match the string-typed schema: emit the default as its enumerator name. CheckAuthoredName
		// mirrors the import path so Blueprint (UUserDefinedEnum) authored names resolve.
		if (const UEnum* Enum = GetPropertyEnum(Property))
		{
			const int64 Value = Enum->GetValueByNameString(DefaultString, EGetByNameFlags::CheckAuthoredName);
			if (Value != INDEX_NONE)
			{
				return MakeShared<FJsonValueString>(Enum->GetNameStringByValue(Value));
			}
		}
		return MakeShared<FJsonValueString>(DefaultString);
	}

	TSharedPtr<FJsonValue> FToolsetEnumConverter::PropertyToJsonData(
		TNotNull<FProperty*> Property, const void* Value)
	{
		// For a runtime Flags enum, emit the "A | B" authored-name bitfield string so a bit
		// combination round-trips; the engine default (GetAuthoredNameStringByValue) returns an empty
		// string for a value that isn't a single enumerator. Every other enum returns null to fall
		// back to the default enum export (the enumerator name string) -- export is otherwise
		// unchanged; only import validation is added.
		const UEnum* Enum = GetPropertyEnum(Property);
		if (Enum && Enum->HasAnyEnumFlags(EEnumFlags::Flags))
		{
			const FNumericProperty* Underlying = GetEnumUnderlyingNumeric(Property);
			// A Flags enum here is always an FEnumProperty or enum FByteProperty, so the underlying
			// numeric is non-null; guard the deref defensively and fall back to the default enum export
			// rather than crash if that ever changes.
			if (!ensure(Underlying))
			{
				return nullptr;
			}
			return MakeShared<FJsonValueString>(
				Enum->GetValueOrBitfieldAsAuthoredNameString(Underlying->GetSignedIntPropertyValue(Value)));
		}
		return nullptr;
	}

	bool FToolsetEnumConverter::JsonDataToProperty(
		const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property,
		void* OutValue, const FToolsetJsonImportContext& Context)
	{
		const UEnum* Enum = GetPropertyEnum(Property);
		FNumericProperty* Underlying = GetEnumUnderlyingNumeric(Property);
		if (!Enum || !Underlying || !JsonValue.IsValid())
		{
			UE::ToolsetRegistry::RaiseScriptError(FString::Printf(
				TEXT("Could not import an enum value for property '%s'."), *Property->GetName()));
			return false;
		}

		int64 EnumValue = 0;
		if (JsonValue->Type == EJson::String)
		{
			const FString StringValue = JsonValue->AsString();
			bool bResolved = false;
			if (Enum->HasAnyEnumFlags(EEnumFlags::Flags))
			{
				// Runtime Flags enum: accept the "A | B" bitfield syntax (and single names), matching
				// the engine's own text/copy-paste round-trip. Returns INDEX_NONE if any token is
				// unknown. CheckAuthoredName matches the authored names the schema advertises.
				EnumValue = Enum->GetValueOrBitfieldFromString(StringValue, EGetByNameFlags::CheckAuthoredName);
				bResolved = EnumValue != INDEX_NONE;
			}
			else
			{
				// Resolve by index, not value: GetValueByNameString returns INDEX_NONE both for an
				// unknown name and for a name that legitimately resolves to the value -1, so it can't
				// tell them apart. CheckAuthoredName matches the authored (display) names the schema
				// and export use, so Blueprint (UUserDefinedEnum) names round-trip like the default.
				const int32 NameIndex = Enum->GetIndexByNameString(
					StringValue, EGetByNameFlags::CheckAuthoredName);
				if (NameIndex != INDEX_NONE)
				{
					EnumValue = Enum->GetValueByIndex(NameIndex);
					bResolved = true;
				}
			}

			// Fall back to an editor-facing DisplayName so a user can refer to a value by the label
			// they see in the UI (the schema advertises meaningfully-different ones). Resolved by index
			// to stay distinct from a -1-valued enumerator.
			if (!bResolved)
			{
				const int32 DisplayIndex = IndexByDisplayName(Enum, StringValue);
				if (DisplayIndex != INDEX_NONE)
				{
					EnumValue = Enum->GetValueByIndex(DisplayIndex);
					bResolved = true;
				}
			}

			if (!bResolved)
			{
				UE::ToolsetRegistry::RaiseScriptError(FString::Printf(
					TEXT("'%s' is not a valid value for enum %s. Valid values: %s"),
					*StringValue, *Enum->GetName(), *ValidValues(Enum)));
				return false;
			}
		}
		else if (JsonValue->Type == EJson::Number)
		{
			// FJsonValue stores every number as a double. Reject a fractional value (avoids silent
			// truncation, e.g. 1.9 -> 1) and an out-of-int64-range value (e.g. 1e300 is
			// integer-valued but casting it to int64 is undefined behavior). 2^63 is the first
			// double above INT64_MAX.
			const double Number = JsonValue->AsNumber();
			constexpr double Int64Limit = 9223372036854775808.0;
			if (Number != FMath::TruncToDouble(Number) || Number >= Int64Limit || Number < -Int64Limit)
			{
				UE::ToolsetRegistry::RaiseScriptError(FString::Printf(
					TEXT("%s is not a valid value for enum %s. Valid values: %s"),
					*FString::SanitizeFloat(Number), *Enum->GetName(), *ValidValues(Enum)));
				return false;
			}
			EnumValue = static_cast<int64>(Number);
		}
		else
		{
			UE::ToolsetRegistry::RaiseScriptError(FString::Printf(
				TEXT("Expected a string or number for enum %s on property '%s'."),
				*Enum->GetName(), *Property->GetName()));
			return false;
		}

		// Range-validate honoring bitmask semantics: bit combinations for Flags/Bitflags enums, a
		// single defined enumerator for a plain enum, and never the trailing MAX sentinel.
		if (!IsAcceptableEnumValue(Enum, EnumValue))
		{
			UE::ToolsetRegistry::RaiseScriptError(FString::Printf(
				TEXT("%lld is not a valid value for enum %s. Valid values: %s"),
				EnumValue, *Enum->GetName(), *ValidValues(Enum)));
			return false;
		}

		Underlying->SetIntPropertyValue(OutValue, EnumValue);
		return true;
	}
}
