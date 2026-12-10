// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaData/Rules/EntityMetaDataPayloadMapping.h"

#if WITH_EDITORONLY_DATA

#include "Entity.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsPrivate.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "MetaData/Tests/EntityMetaDataTestHooks.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidationPrivate.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/ObjectKey.h"
#include "UObject/UnrealType.h"

namespace UE::EntityMetaData
{

/** Mappings by name, each allocated once so the pointers FindPayloadMapping returns stay valid as others are added. */
static TMap<FName, TUniquePtr<Rules::FPayloadMapping>>& GetRegisteredMappings()
{
	static TMap<FName, TUniquePtr<Rules::FPayloadMapping>> Mappings;
	return Mappings;
}

/**
 * IsPayloadMappingUsable, per mapping name, once decided. Game thread only. Only registered mappings are decided: a name with no mapping is
 * asked again each time, so a mapping registered after the first question is found.
 *
 * When emptied: when the generated structs are dropped (FollowGeneratedStructs).
 *
 * Why: a rebuild that replaces a mapping's source class can change the answer.
 */
static TMap<FName, bool>& GetUsableMappings()
{
	static TMap<FName, bool> Usable;
	return Usable;
}

/**
 * Incremented on every reset of the usable mappings. Game thread only.
 *
 * Why: an answer is kept only if no reset came in while deciding it, since it may have come from a class the reset's rebuild replaced.
 */
static uint32& GetUsableGeneration()
{
	static uint32 Generation = 0;
	return Generation;
}

/** The mappings IsPayloadMappingUsable reported not usable this session: each is reported once. Game thread only. */
static TSet<FName>& GetReportedUnusable()
{
	static TSet<FName> Names;
	return Names;
}

/**
 * Binds the reset of the usable mappings to OnGeneratedStructsInvalidated, once.
 *
 * When:
 *   - called where mappings are registered (static initialization or the game thread, the delegate's own thread);
 *   - the reset runs from the broadcast, on the game thread.
 */
static void FollowGeneratedStructs()
{
	static const FDelegateHandle InvalidatedHandle = Generated::Private::OnGeneratedStructsInvalidated().AddLambda([]()
	{
		check(IsInGameThread());
		GetUsableMappings().Reset();
		++GetUsableGeneration();
	});
}

/**
 * The integer an enum value held as InProperty is stored as.
 *
 * Results:
 *   - an FEnumProperty: its underlying property;
 *   - a byte property with an enum: InProperty itself;
 *   - any other property: null.
 */
static const FNumericProperty* GetEnumValueProperty(const FProperty& InProperty)
{
	if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(&InProperty))
	{
		return EnumProperty->GetUnderlyingProperty();
	}
	const FNumericProperty* Numeric = CastField<FNumericProperty>(&InProperty);
	return Numeric != nullptr && Numeric->IsEnum() ? Numeric : nullptr;
}

/** The enum of an enum-valued property (GetEnumValueProperty): an FEnumProperty's, or a byte property's. Null for any other property. */
static const UEnum* GetEnumOf(const FProperty& InProperty)
{
	if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(&InProperty))
	{
		return EnumProperty->GetEnum();
	}
	const FNumericProperty* Numeric = CastField<FNumericProperty>(&InProperty);
	return Numeric != nullptr ? Numeric->GetIntPropertyEnum() : nullptr;
}

/** Whether InDestination is an integer that is not an enum: the destination an enum's value is copied into (AreCopyCompatible). */
static bool IsPlainInteger(const FProperty& InDestination)
{
	const FNumericProperty* Numeric = CastField<FNumericProperty>(&InDestination);
	return Numeric != nullptr && Numeric->IsInteger() && !Numeric->IsEnum();
}

/** Whether InProperty holds an unsigned integer (uint8, uint16, uint32 or uint64); FNumericProperty has no signedness query. */
static bool IsUnsignedInteger(const FNumericProperty& InProperty)
{
	return InProperty.IsA<FByteProperty>() || InProperty.IsA<FUInt16Property>() || InProperty.IsA<FUInt32Property>() || InProperty.IsA<FUInt64Property>();
}

/**
 * Whether InSource and InDestination are the same property type and, for enum-valued properties, hold the same enum: a value of one is copied as is
 * into the other.
 *
 * Results:
 *   - two FEnumProperty of the same enum: true (FEnumProperty::SameType compares the enums);
 *   - two byte properties of the same enum (TEnumAsByte): true;
 *   - two byte properties of different enums, or a plain byte and an enum's byte: false. FByteProperty does not override SameType, which
 *     compares only the property classes (FProperty::SameType), so the enums are compared here;
 *   - the same enum held two ways (an FEnumProperty and a TEnumAsByte): false, its value is copied by value (GetEnumValueDestination).
 */
static bool IsSameTypeAndEnum(const FProperty& InSource, const FProperty& InDestination)
{
	return InSource.SameType(&InDestination) && GetEnumOf(InSource) == GetEnumOf(InDestination);
}

/**
 * The integer property an enum-valued InSource's value is copied into by value (CopyValue).
 *
 * Results:
 *   - InDestination is a plain integer: InDestination's;
 *   - InDestination is enum-valued and not the same enum held the same way (IsSameTypeAndEnum): its integer. Includes two TEnumAsByte of
 *     different enums, which FProperty::SameType alone takes for the same type;
 *   - null when InSource is not enum-valued, when InDestination is neither, or for the same enum held the same way (copied as is).
 *
 * Picks the property only: whether the destination enum has the value is checked by CopyValue, which writes nothing otherwise (OutOfRange).
 */
static const FNumericProperty* GetEnumValueDestination(const FProperty& InSource, const FProperty& InDestination)
{
	const FNumericProperty* SourceEnumValue = GetEnumValueProperty(InSource);
	if (SourceEnumValue == nullptr || !SourceEnumValue->IsInteger())
	{
		return nullptr;
	}
	if (IsPlainInteger(InDestination))
	{
		return CastField<FNumericProperty>(&InDestination);
	}
	const FNumericProperty* DestinationEnumValue = GetEnumValueProperty(InDestination);
	return DestinationEnumValue != nullptr && DestinationEnumValue->IsInteger() && !IsSameTypeAndEnum(InSource, InDestination) ? DestinationEnumValue : nullptr;
}

/**
 * Whether a value held as InSource can be copied as is into InDestination.
 *
 * Results, true for:
 *   - the same kind of value: integers and floating point numbers of any width convert within their kind;
 *   - an enum into the same enum held the same way (IsSameTypeAndEnum), as is;
 *   - an enum's value into a plain integer or another enum, by value (CopyValue checks the destination enum has it), the enums compared
 *     by GetEnumValueDestination: a TEnumAsByte into a TEnumAsByte of another enum is a copy by value, not as is;
 *   - a struct only into the same struct;
 *   - a C static array only into one of the same size and type (of the same enum, for an array of TEnumAsByte).
 *
 * False for a plain integer into an enum: nothing would check the value is one of the enum's.
 *
 * Example: mesh_component's DetailMode, of the Verse enum detail_mode (Low 0 to Epic 3), is copied into FEntityMetaDataMeshComponentValues's
 * DetailMode, an EDetailMode (DM_Low 0 to DM_Epic 3), because a struct field cannot have a Verse enum's type.
 */
static bool AreCopyCompatible(const FProperty& InSource, const FProperty& InDestination)
{
	// A C static array (ArrayDim above 1) is copied whole (CopyCompleteValue copies ArrayDim elements), so only from one of the same size: a
	// larger destination would read past the source's elements. And only of the same type: the conversions below copy a single element.
	// IsSameTypeAndEnum is SameType for any property that is not an enum, and also compares the enums of two TEnumAsByte
	if (InSource.ArrayDim != InDestination.ArrayDim)
	{
		return false;
	}
	if (InDestination.ArrayDim != 1)
	{
		return IsSameTypeAndEnum(InSource, InDestination);
	}

	if (InSource.IsA<FBoolProperty>() || InDestination.IsA<FBoolProperty>())
	{
		return InSource.IsA<FBoolProperty>() && InDestination.IsA<FBoolProperty>();
	}

	if (GetEnumValueDestination(InSource, InDestination) != nullptr)
	{
		return true;
	}

	const FNumericProperty* SourceNumeric = CastField<FNumericProperty>(&InSource);
	const FNumericProperty* DestinationNumeric = CastField<FNumericProperty>(&InDestination);
	if (SourceNumeric != nullptr || DestinationNumeric != nullptr)
	{
		// An enum on either side that GetEnumValueDestination did not take: copied as is only into the same enum held the same way. Not a plain
		// byte into a TEnumAsByte, which FProperty::SameType alone would take (both FByteProperty) with no check of the value against the enum
		if (SourceNumeric == nullptr || DestinationNumeric == nullptr || SourceNumeric->IsEnum() || DestinationNumeric->IsEnum())
		{
			return IsSameTypeAndEnum(InSource, InDestination);
		}
		return (SourceNumeric->IsInteger() && DestinationNumeric->IsInteger()) || (SourceNumeric->IsFloatingPoint() && DestinationNumeric->IsFloatingPoint());
	}

	return InSource.SameType(&InDestination);
}

namespace Rules
{

/** What CopyValue did. */
enum class ECopyResult : uint8
{
	Copied,
	/** The types are not compatible (AreCopyCompatible): nothing written. */
	Incompatible,
	/** A number out of the destination's range: nothing written. */
	OutOfRange,
};

} // namespace Rules

/** Whether InValue fits a floating point InDestination: any value for a double; for a float, a non-finite value or one within a float's range. */
static bool CanHoldFloatingPoint(const FNumericProperty& InDestination, double InValue)
{
	return InDestination.GetElementSize() >= int32(sizeof(double)) || !FMath::IsFinite(InValue) || FMath::Abs(InValue) <= double(TNumericLimits<float>::Max());
}

/**
 * Copies a value held as InSource into InDestination, as AreCopyCompatible allows.
 *
 * Edge cases:
 *   - a number the destination cannot hold (an integer out of its range, a floating point number beyond a float's) is not written: a
 *     narrowing the mapping did not compute would silently wrap.
 */
static Rules::ECopyResult CopyValue(const FProperty& InSource, const void* InSourceValue, const FProperty& InDestination, void* OutDestinationValue)
{
	if (!AreCopyCompatible(InSource, InDestination))
	{
		return Rules::ECopyResult::Incompatible;
	}

	// A C static array, of the same size and type (AreCopyCompatible): every element, which the conversions below would not copy
	if (InDestination.ArrayDim != 1)
	{
		InDestination.CopyCompleteValue(OutDestinationValue, InSourceValue);
		return Rules::ECopyResult::Copied;
	}

	// Through the property rather than a memcpy: a destination bool can be a bitfield, and numbers can differ in width.
	if (const FBoolProperty* DestinationBool = CastField<FBoolProperty>(&InDestination))
	{
		DestinationBool->SetPropertyValue(OutDestinationValue, CastField<FBoolProperty>(&InSource)->GetPropertyValue(InSourceValue));
		return Rules::ECopyResult::Copied;
	}

	const FNumericProperty* DestinationNumeric = CastField<FNumericProperty>(&InDestination);
	// An enum's value into a plain integer or into another enum: its stored integer, which the destination must hold, and which must be one
	// of the destination enum's values (its _MAX excluded)
	if (const FNumericProperty* DestinationValue = GetEnumValueDestination(InSource, InDestination))
	{
		const int64 Value = GetEnumValueProperty(InSource)->GetSignedIntPropertyValue(InSourceValue);
		const UEnum* DestinationEnum = GetEnumOf(InDestination);
		const bool bInEnum = DestinationEnum == nullptr || (DestinationEnum->IsValidEnumValue(Value) && !(DestinationEnum->ContainsExistingMax() && Value == DestinationEnum->GetMaxEnumValue()));
		if (!DestinationValue->CanHoldValue(Value) || !bInEnum)
		{
			return Rules::ECopyResult::OutOfRange;
		}
		DestinationValue->SetIntPropertyValue(OutDestinationValue, Value);
		return Rules::ECopyResult::Copied;
	}

	const FNumericProperty* SourceNumeric = CastField<FNumericProperty>(&InSource);
	if (SourceNumeric != nullptr && DestinationNumeric != nullptr && !SourceNumeric->IsEnum())
	{
		if (SourceNumeric->IsInteger())
		{
			// Read and written in the source's signedness: a uint64 above INT64_MAX read as signed is negative. Across signs, a range check
			// first: CanHoldValue converts the value to the destination's type and back, which a 64-bit destination of the other sign
			// survives (a uint64 "holds" -1 as 2^64 - 1, an int64 "holds" 2^64 - 1 as -1)
			const bool bDestinationUnsigned = IsUnsignedInteger(*DestinationNumeric);
			if (IsUnsignedInteger(*SourceNumeric))
			{
				const uint64 Value = SourceNumeric->GetUnsignedIntPropertyValue(InSourceValue);
				if (bDestinationUnsigned ? !DestinationNumeric->CanHoldValue(Value) : (Value > uint64(TNumericLimits<int64>::Max()) || !DestinationNumeric->CanHoldValue(int64(Value))))
				{
					return Rules::ECopyResult::OutOfRange;
				}
				if (bDestinationUnsigned)
				{
					DestinationNumeric->SetIntPropertyValue(OutDestinationValue, Value);
				}
				else
				{
					DestinationNumeric->SetIntPropertyValue(OutDestinationValue, int64(Value));
				}
			}
			else
			{
				const int64 Value = SourceNumeric->GetSignedIntPropertyValue(InSourceValue);
				if (bDestinationUnsigned ? (Value < 0 || !DestinationNumeric->CanHoldValue(uint64(Value))) : !DestinationNumeric->CanHoldValue(Value))
				{
					return Rules::ECopyResult::OutOfRange;
				}
				if (bDestinationUnsigned)
				{
					DestinationNumeric->SetIntPropertyValue(OutDestinationValue, uint64(Value));
				}
				else
				{
					DestinationNumeric->SetIntPropertyValue(OutDestinationValue, Value);
				}
			}
		}
		else
		{
			const double Value = SourceNumeric->GetFloatingPointPropertyValue(InSourceValue);
			if (!CanHoldFloatingPoint(*DestinationNumeric, Value))
			{
				return Rules::ECopyResult::OutOfRange;
			}
			DestinationNumeric->SetFloatingPointPropertyValue(OutDestinationValue, Value);
		}
		return Rules::ECopyResult::Copied;
	}

	InDestination.CopyCompleteValue(OutDestinationValue, InSourceValue);
	return Rules::ECopyResult::Copied;
}

/** Whether a plain copy from InSource into InDestination narrows a number: the same kind of number, in fewer bytes. */
static bool IsNarrowingCopy(const FProperty& InSource, const FProperty& InDestination)
{
	const FNumericProperty* SourceNumeric = CastField<FNumericProperty>(&InSource);
	const FNumericProperty* DestinationNumeric = CastField<FNumericProperty>(&InDestination);
	return SourceNumeric != nullptr && DestinationNumeric != nullptr && !SourceNumeric->IsEnum() && !DestinationNumeric->IsEnum() && AreCopyCompatible(InSource, InDestination) && DestinationNumeric->GetElementSize() < SourceNumeric->GetElementSize();
}

Rules::FPayloadSourceValues::FPayloadSourceValues(const UStruct& InStruct, const void* InMemory)
	: FieldsMemory(InMemory)
{
	// Readers are game thread only, as every reader of entity metadata
	check(IsInGameThread());
	{
		// The fields by Verse name are found once per struct:
		//   - readers make sources for every entity they read, over a handful of structs whose fields never change;
		//   - a generated struct is never changed once made (all are dropped together on OnGeneratedStructsInvalidated); nor is a native one;
		//   - sources are short-lived locals, never alive across a Verse rebuild.
		// Keyed case-sensitively: two Verse fields may differ only by case (TVerseNameKeyFuncs)
		using FFieldsByVerseName = TMap<FName, const FProperty*, FDefaultSetAllocator, TVerseNameKeyFuncs<const FProperty*>>;
		static TMap<TObjectKey<UStruct>, TUniquePtr<FFieldsByVerseName>> FieldsByStruct;
		static const FDelegateHandle InvalidatedHandle = Generated::Private::OnGeneratedStructsInvalidated().AddLambda([]()
		{
			FieldsByStruct.Reset();
		});

		TUniquePtr<FFieldsByVerseName>& Fields = FieldsByStruct.FindOrAdd(&InStruct);
		if (!Fields.IsValid())
		{
			Fields = MakeUnique<FFieldsByVerseName>();
			for (TFieldIterator<FProperty> It(&InStruct); It; ++It)
			{
				Fields->Add(Rules::GetVerseNameOfRecordKey(It->GetFName()), *It);
			}
		}
		SharedFieldsByVerseName = Fields.Get();
	}
}

const FProperty* Rules::FPayloadSourceValues::FindField(FName InVerseName) const
{
	const FProperty* const* Field = FieldsMemory != nullptr && SharedFieldsByVerseName != nullptr ? SharedFieldsByVerseName->Find(InVerseName) : nullptr;
	return Field != nullptr ? *Field : nullptr;
}

const void* Rules::FPayloadSourceValues::GetFieldValue(const FProperty& InField) const
{
	return InField.ContainerPtrToValuePtr<void>(FieldsMemory);
}

Rules::FPayloadMappingApplyResult Rules::FPayloadMapping::ApplyFieldsToStruct(const UStruct& InSourceStruct, const void* InSourceMemory, const UScriptStruct& InDestinationType, void* InOutDestination) const
{
	FPayloadMappingApplyResult Result;
	const UScriptStruct* DestinationStruct = GetDestinationStruct ? GetDestinationStruct() : nullptr;
	if (DestinationStruct == nullptr || InOutDestination == nullptr || InSourceMemory == nullptr)
	{
		Result.bNotApplied = true;
		return Result;
	}

	if (&InDestinationType != DestinationStruct)
	{
		UE_LOGF(LogEntity, Error, "Payload mapping '%ls' fills %ls, not %ls: nothing applied.", *Name.ToString(), *DestinationStruct->GetName(), *InDestinationType.GetName());
		Result.bNotApplied = true;
		return Result;
	}

	const FPayloadSourceValues Sources(InSourceStruct, InSourceMemory);

	for (TFieldIterator<FProperty> It(DestinationStruct); It; ++It)
	{
		const FProperty& Field = **It;
		if (ExcludedFields.Contains(Field.GetFName()))
		{
			continue;
		}

		void* FieldValue = Field.ContainerPtrToValuePtr<void>(InOutDestination);
		const FName SourceName = Field.GetFName();
		const FProperty* SourceField = Sources.FindField(SourceName);
		if (SourceField == nullptr)
		{
			Result.FailedSources.AddUnique(SourceName);
			continue;
		}
		switch (CopyValue(*SourceField, Sources.GetFieldValue(*SourceField), Field, FieldValue))
		{
		case Rules::ECopyResult::Copied:
			++Result.NumFilled;
			break;
		case Rules::ECopyResult::Incompatible:
			UE_LOGF(LogEntity, Warning, "Payload mapping '%ls': the payload holds '%ls' as %ls, which cannot fill %ls.%ls (%ls); the field keeps its seed.", *Name.ToString(), *SourceName.ToString(), *SourceField->GetCPPType(), *DestinationStruct->GetName(), *Field.GetName(), *Field.GetCPPType());
			Result.FailedSources.AddUnique(SourceName);
			break;
		case Rules::ECopyResult::OutOfRange:
			UE_LOGF(LogEntity, Verbose, "Payload mapping '%ls': the value of '%ls' is out of the range of %ls.%ls (%ls); the field keeps its seed.", *Name.ToString(), *SourceName.ToString(), *DestinationStruct->GetName(), *Field.GetName(), *Field.GetCPPType());
			Result.FailedSources.AddUnique(SourceName);
			break;
		}
	}

	return Result;
}

void Rules::FPayloadMapping::GetSourceProperties(TArray<FName>& OutVerseNames) const
{
	const UScriptStruct* DestinationStruct = GetDestinationStruct ? GetDestinationStruct() : nullptr;
	if (DestinationStruct == nullptr)
	{
		return;
	}

	for (TFieldIterator<FProperty> It(DestinationStruct); It; ++It)
	{
		const FName Field = It->GetFName();
		if (!ExcludedFields.Contains(Field))
		{
			OutVerseNames.AddUnique(Field);
		}
	}
}

void Rules::FPayloadMapping::Validate(TArray<FString>& OutErrors) const
{
	ValidateChecks(/*bReviewChecks*/ true, OutErrors);
}

void Rules::FPayloadMapping::ValidateForReaders(TArray<FString>& OutErrors) const
{
	ValidateChecks(/*bReviewChecks*/ false, OutErrors);
#if WITH_DEV_AUTOMATION_TESTS
	Tests::Hooks::AddForcedPayloadMappingError(Name, OutErrors);
#endif
}

void Rules::FPayloadMapping::ValidateChecks(bool bInReviewChecks, TArray<FString>& OutErrors) const
{
	const UClass* SourceClass = GetSourceClass ? GetSourceClass() : nullptr;
	const UScriptStruct* DestinationStruct = GetDestinationStruct ? GetDestinationStruct() : nullptr;
	if (SourceClass == nullptr || DestinationStruct == nullptr)
	{
		OutErrors.Add(FString::Printf(TEXT("the source class (%s) or the destination struct (%s) is not available"), *GetNameSafe(SourceClass), *GetNameSafe(DestinationStruct)));
		return;
	}

	// What the source class's record rules record (a review check): an unrecorded source is never in a payload, so its field always keeps
	// its seed. Asked of the source class itself; a subclass with rules of its own is not checked
	TArray<const FProperty*> Recorded;
	if (bInReviewChecks)
	{
		Recorded = Generated::GetRecordedProperties(*SourceClass);
	}

	// A source that can be recorded (and, for the review, is recorded by the rules), or an error saying which check it fails.
	auto CheckSource = [&](const FProperty& Source, FName DestinationField) -> const FProperty*
	{
		if (!Generated::CanHoldProperty(*SourceClass, Source))
		{
			OutErrors.Add(FString::Printf(TEXT("%s.%s: source %s.%s (%s) cannot be recorded"), *DestinationStruct->GetName(), *DestinationField.ToString(), *SourceClass->GetName(), *Source.GetName(), *Source.GetCPPType()));
			return nullptr;
		}
		if (bInReviewChecks && !Recorded.Contains(&Source))
		{
			OutErrors.Add(FString::Printf(TEXT("%s.%s: source %s.%s is not recorded by the record rules of %s: the field would always keep its seed"), *DestinationStruct->GetName(), *DestinationField.ToString(), *SourceClass->GetName(), *Source.GetName(), *SourceClass->GetName()));
		}
		return &Source;
	};

	for (const FName Excluded : ExcludedFields)
	{
		if (DestinationStruct->FindPropertyByName(Excluded) == nullptr)
		{
			OutErrors.Add(FString::Printf(TEXT("the mapping excludes '%s', which is not a field of %s"), *Excluded.ToString(), *DestinationStruct->GetName()));
		}
	}

	for (TFieldIterator<FProperty> It(DestinationStruct); It; ++It)
	{
		const FProperty& Field = **It;
		if (ExcludedFields.Contains(Field.GetFName()))
		{
			continue;
		}

		const FProperty* Source = Rules::FindPropertyByVerseName(*SourceClass, Field.GetFName());
		if (Source == nullptr)
		{
			OutErrors.Add(FString::Printf(TEXT("%s.%s has no source: %s has no property of that name, so the mapping must exclude it"), *DestinationStruct->GetName(), *Field.GetName(), *SourceClass->GetName()));
			continue;
		}

		Source = CheckSource(*Source, Field.GetFName());
		if (Source != nullptr && !AreCopyCompatible(*Source, Field))
		{
			OutErrors.Add(FString::Printf(TEXT("%s.%s (%s) cannot be copied from %s.%s (%s): exclude it"), *DestinationStruct->GetName(), *Field.GetName(), *Field.GetCPPType(), *SourceClass->GetName(), *Source->GetName(), *Source->GetCPPType()));
		}
		// Review checks of a copy: no narrowing, and no object reference other than a soft one (the record holds no hard, weak, lazy or
		// interface reference, and a copy would hand one out)
		if (bInReviewChecks && (CastField<FInterfaceProperty>(&Field) != nullptr || (CastField<FObjectPropertyBase>(&Field) != nullptr && CastField<FSoftObjectProperty>(&Field) == nullptr)))
		{
			OutErrors.Add(FString::Printf(TEXT("%s.%s (%s) is an object reference that is not soft (hard, weak, lazy or an interface), which a copy cannot fill: exclude it"), *DestinationStruct->GetName(), *Field.GetName(), *Field.GetCPPType()));
		}
		if (bInReviewChecks && Source != nullptr && IsNarrowingCopy(*Source, Field))
		{
			OutErrors.Add(FString::Printf(TEXT("%s.%s (%s) is smaller than %s.%s (%s): a copy cannot say how a value out of its range converts; widen the field or exclude it"), *DestinationStruct->GetName(), *Field.GetName(), *Field.GetCPPType(), *SourceClass->GetName(), *Source->GetName(), *Source->GetCPPType()));
		}
	}
}

void Rules::RegisterPayloadMapping(FPayloadMapping InMapping)
{
	const FName MappingName = InMapping.Name;
	// Replacing a mapping would free the one FindPayloadMapping gave earlier callers
	if (GetRegisteredMappings().Contains(MappingName))
	{
		UE_LOGF(LogEntity, Error, "Entity metadata: a payload mapping named '%ls' is registered already; the second registration is refused.", *MappingName.ToString());
		return;
	}
	FollowGeneratedStructs();
	GetRegisteredMappings().Add(MappingName, MakeUnique<FPayloadMapping>(MoveTemp(InMapping)));
}

const Rules::FPayloadMapping* Rules::FindPayloadMapping(FName InName)
{
	const TUniquePtr<FPayloadMapping>* Mapping = GetRegisteredMappings().Find(InName);
	return Mapping != nullptr ? Mapping->Get() : nullptr;
}

bool Rules::IsPayloadMappingUsable(FName InName)
{
	check(IsInGameThread());
	if (const bool* Decided = GetUsableMappings().Find(InName))
	{
		return *Decided;
	}
	const uint32 Generation = GetUsableGeneration();
	const FPayloadMapping* Mapping = FindPayloadMapping(InName);
	TArray<FString> Errors;
	if (Mapping != nullptr)
	{
		Mapping->ValidateForReaders(Errors);
	}
	const bool bUsable = Mapping != nullptr && Errors.IsEmpty();
	if (Mapping != nullptr && !bUsable)
	{
		// Reported once per mapping: the readers using the mapping return Unavailable (RecordMappingDrift)
		bool bReported = false;
		GetReportedUnusable().Add(InName, &bReported);
		if (!bReported)
		{
			UE_LOGF(LogEntity, Error, "Payload mapping '%ls' does not fit its source class or destination struct any more (%ls%ls): the entity metadata readers using it return Unavailable.", *InName.ToString(), *Errors[0], Errors.Num() > 1 ? *FString::Printf(TEXT(", and %d more"), Errors.Num() - 1) : TEXT(""));
		}
	}
	// A name with no mapping is not decided, only not registered yet: caching false would keep it unusable after RegisterPayloadMapping
	// adds it (registration only adds names, never replaces a mapping). Asking again costs one map lookup
	if (Mapping != nullptr && GetUsableGeneration() == Generation)
	{
		GetUsableMappings().Add(InName, bUsable);
	}
	return bUsable;
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
