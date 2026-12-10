// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Iris/Serialization/ReplicatedPropertiesChecksum.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Iris/Core/IrisLog.h"
#include "Iris/Core/IrisProfiler.h"
#include "Iris/Serialization/InternalReplicatedPropertiesChecksum.h"
#include "Misc/ByteSwap.h"
#include "Misc/Char.h"
#include "Misc/StringBuilder.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/Field.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UnrealType.h"

namespace UE::Net::Private
{

static void UpdateChecksumWithNestedStruct(FReplicatedPropertiesChecksumContext& Context, const UStruct* Struct);

static void AppendDetailsIndent(const FReplicatedPropertiesChecksumContext& Context)
{
	constexpr int32 SpacesPerLevel = 2;
	Context.DetailsText->Appendf(UTF8TEXT("%*s"), Context.Depth * SpacesPerLevel, UTF8TEXT(""));
}

void UpdateChecksumWithUint32(FXxHash64Builder& Builder, uint32 Value)
{
	const uint32 LittleEndianValue = INTEL_ORDER32(Value);
	Builder.Update(&LittleEndianValue, sizeof(LittleEndianValue));
}

void UpdateChecksumWithUint64(FXxHash64Builder& Builder, uint64 Value)
{
	const uint64 LittleEndianValue = INTEL_ORDER64(Value);
	Builder.Update(&LittleEndianValue, sizeof(LittleEndianValue));
}

void UpdateChecksumWithTag(FXxHash64Builder& Builder, EReplicatedPropertiesChecksumTag Tag)
{
	const uint8 TagValue = static_cast<uint8>(Tag);
	Builder.Update(&TagValue, sizeof(TagValue));
}

void UpdateChecksumWithName(FXxHash64Builder& Builder, FName Name)
{
	TUtf8StringBuilder<FName::StringBufferSize> NameText;
	Name.ToString(NameText);

	// FNames are case insensitive in the sense that they will store whatever the first encountered string casing is
	// and do case-insensitive string compares to see if an existing FName matches or not.
	for (TArrayView<UTF8CHAR> NameChars = MakeArrayView(NameText.GetData(), NameText.Len()); UTF8CHAR& NameChar : NameChars)
	{
		NameChar = TChar<UTF8CHAR>::ToLower(NameChar);
	}

	// Length prefixed so that ("ab", "c") cannot fold to the same bytes as ("a", "bc").
	UpdateChecksumWithUint32(Builder, static_cast<uint32>(NameText.Len()));
	Builder.Update(NameText.GetData(), static_cast<uint64>(NameText.Len()));
}

void UpdateChecksumWithEnum(FXxHash64Builder& Builder, const UEnum* Enum)
{
	if (!Enum)
	{
		UpdateChecksumWithTag(Builder, EReplicatedPropertiesChecksumTag::NoEnum);
		return;
	}

	UpdateChecksumWithTag(Builder, EReplicatedPropertiesChecksumTag::Enum);
	UpdateChecksumWithName(Builder, Enum->GetFName());
}

bool ShouldChecksumProperty(const FReplicatedPropertiesChecksumContext& Context, const FProperty* Property)
{
	if (!Property)
	{
		return false;
	}

	// UHT emits editor only properties only when WITH_EDITORONLY_DATA is set, so they are absent from
	// reflection data in a cooked build. Including them would give the same struct two different checksums.
	if (EnumHasAnyFlags(Property->PropertyFlags, CPF_EditorOnly))
	{
		return false;
	}

	if (EnumHasAnyFlags(Property->PropertyFlags, CPF_RepSkip) && !EnumHasAnyFlags(Context.Flags, EReplicatedPropertiesChecksumFlags::IncludeNotReplicatedProperties))
	{
		return false;
	}

	return true;
}

/** Describes an enum the caller has already folded. */
static void AppendEnumDetail(const FReplicatedPropertiesChecksumContext& Context, FUtf8StringBuilderBase& OutDetailText, const UEnum* Enum)
{
	if (!Context.DetailsText)
	{
		return;
	}

	if (Enum)
	{
		OutDetailText.Appendf(UTF8TEXT(" (enum %ls)"), *Enum->GetName());
	}
	else
	{
		OutDetailText << UTF8TEXT(" (no enum)");
	}
}

/** Describes a class reference the caller has already folded. Label says which kind of reference it is. */
static void AppendClassDetail(const FReplicatedPropertiesChecksumContext& Context, FUtf8StringBuilderBase& OutDetailText, const UTF8CHAR* Label, const UClass* Class)
{
	if (!Context.DetailsText)
	{
		return;
	}

	if (Class)
	{
		OutDetailText.Appendf(UTF8TEXT(" (%s %ls)"), Label, *Class->GetName());
	}
	else
	{
		OutDetailText.Appendf(UTF8TEXT(" (%s <none>)"), Label);
	}
}

void UpdateChecksumWithProperty(FReplicatedPropertiesChecksumContext& Context, const FProperty* Property)
{
	FXxHash64Builder& Builder = Context.Builder;

	UpdateChecksumWithTag(Builder, EReplicatedPropertiesChecksumTag::Property);
	UpdateChecksumWithName(Builder, Property->GetFName());

	UpdateChecksumWithName(Builder, Property->GetClass()->GetFName());
	UpdateChecksumWithUint32(Builder, static_cast<uint32>(Property->ArrayDim));
	UpdateChecksumWithUint64(Builder, static_cast<uint64>(Property->PropertyFlags & ChecksummedPropertyFlags));

	// One dispatch folds the value that tells this property's type apart and describes it, so the breakdown
	// cannot end up describing something other than what was hashed. Nested members are walked after the
	// line is written, which is also the order they have to be folded in.
	TUtf8StringBuilder<128> TypeDetailText;
	const FProperty* NestedProperty = nullptr;
	const UStruct* NestedStruct = nullptr;
	bool bHasNestedStruct = false;

	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
	{
		// Distinguishes bool from uint8:1
		const bool bIsNativeBool = BoolProperty->IsNativeBool();
		UpdateChecksumWithUint32(Builder, bIsNativeBool ? 1U : 0U);
		if (Context.DetailsText)
		{
			TypeDetailText << (bIsNativeBool ? UTF8TEXT(" (native bool)") : UTF8TEXT(" (bitfield)"));
		}
	}
	else if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
	{
		const UEnum* Enum = EnumProperty->GetEnum();
		UpdateChecksumWithEnum(Builder, Enum);
		AppendEnumDetail(Context, TypeDetailText, Enum);
		NestedProperty = EnumProperty->GetUnderlyingProperty();
	}
	else if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property))
	{
		// Non-null only for a FByteProperty backed by a UEnum.
		if (const UEnum* NumericEnum = NumericProperty->GetIntPropertyEnum())
		{
			UpdateChecksumWithEnum(Builder, NumericEnum);
			AppendEnumDetail(Context, TypeDetailText, NumericEnum);
		}
	}
	else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
	{
		// A null struct still folds a reference to NAME_None, so this cannot be driven off NestedStruct alone.
		NestedStruct = StructProperty->Struct;
		bHasNestedStruct = true;
	}
	else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
	{
		NestedProperty = ArrayProperty->Inner;
	}
	else if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
	{
		NestedProperty = OptionalProperty->GetValueProperty();
	}
	else if (const FClassProperty* ClassProperty = CastField<FClassProperty>(Property))
	{
		UpdateChecksumWithName(Builder, ClassProperty->MetaClass ? ClassProperty->MetaClass->GetFName() : NAME_None);
		AppendClassDetail(Context, TypeDetailText, UTF8TEXT("meta class"), ClassProperty->MetaClass);
	}
	else if (const FSoftClassProperty* SoftClassProperty = CastField<FSoftClassProperty>(Property))
	{
		UpdateChecksumWithName(Builder, SoftClassProperty->MetaClass ? SoftClassProperty->MetaClass->GetFName() : NAME_None);
		AppendClassDetail(Context, TypeDetailText, UTF8TEXT("meta class"), SoftClassProperty->MetaClass);
	}
	else if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
	{
		// Catches TObjectPtr<AActor> becoming TObjectPtr<APawn> for example.
		UpdateChecksumWithName(Builder, ObjectProperty->PropertyClass ? ObjectProperty->PropertyClass->GetFName() : NAME_None);
		AppendClassDetail(Context, TypeDetailText, UTF8TEXT("class"), ObjectProperty->PropertyClass);
	}
	else if (const FInterfaceProperty* InterfaceProperty = CastField<FInterfaceProperty>(Property))
	{
		// Catches TScriptInterface<IFoo> becoming TScriptInterface<IBar>.
		UpdateChecksumWithName(Builder, InterfaceProperty->InterfaceClass ? InterfaceProperty->InterfaceClass->GetFName() : NAME_None);
		AppendClassDetail(Context, TypeDetailText, UTF8TEXT("interface"), InterfaceProperty->InterfaceClass);
	}

	if (Context.DetailsText)
	{
		AppendDetailsIndent(Context);
		Context.DetailsText->Appendf(UTF8TEXT("%ls %ls"), *Property->GetClass()->GetName(), *Property->GetName());
		if (Property->ArrayDim > 1)
		{
			Context.DetailsText->Appendf(UTF8TEXT("[%d]"), Property->ArrayDim);
		}
		const uint64 FoldedFlags = static_cast<uint64>(Property->PropertyFlags & ChecksummedPropertyFlags);
		if (FoldedFlags != 0)
		{
			Context.DetailsText->Appendf(UTF8TEXT(" flags=0x%016llx"), FoldedFlags);
		}
		*Context.DetailsText << TypeDetailText << UTF8TEXT("\n");
	}

	if (bHasNestedStruct)
	{
		UpdateChecksumWithNestedStruct(Context, NestedStruct);
	}
	else if (NestedProperty)
	{
		UpdateChecksumWithProperty(Context, NestedProperty);
	}
}

void UpdateChecksumWithStruct(FReplicatedPropertiesChecksumContext& Context, const UStruct* Struct)
{
	UpdateChecksumWithTag(Context.Builder, EReplicatedPropertiesChecksumTag::StructBegin);

	// Folding the type name keeps two structs with identical members from sharing a checksum.
	UpdateChecksumWithName(Context.Builder, Struct->GetFName());

	if (Context.DetailsText)
	{
		AppendDetailsIndent(Context);
		Context.DetailsText->Appendf(UTF8TEXT("%ls\n"), *Struct->GetName());
	}

	// Base struct first. This is deliberately not TFieldIterator's own IncludeSuper order.
	TArray<const UStruct*, TInlineAllocator<8>> StructChain;
	for (const UStruct* Current = Struct; Current; Current = Current->GetSuperStruct())
	{
		StructChain.Insert(Current, 0);
	}

	++Context.Depth;
	for (const UStruct* Current : StructChain)
	{
		for (TFieldIterator<FProperty> PropertyIt(Current, EFieldIteratorFlags::ExcludeSuper); PropertyIt; ++PropertyIt)
		{
			const FProperty* Property = *PropertyIt;
			if (ShouldChecksumProperty(Context, Property))
			{
				UpdateChecksumWithProperty(Context, Property);
			}
		}
	}
	--Context.Depth;

	UpdateChecksumWithTag(Context.Builder, EReplicatedPropertiesChecksumTag::StructEnd);
}

static void UpdateChecksumWithNestedStruct(FReplicatedPropertiesChecksumContext& Context, const UStruct* Struct)
{
	if (!Struct)
	{
		UpdateChecksumWithTag(Context.Builder, EReplicatedPropertiesChecksumTag::StructReference);
		UpdateChecksumWithName(Context.Builder, NAME_None);
		return;
	}

	const bool bHitDepthLimit = Context.Depth >= MaxReplicatedPropertiesChecksumDepth;
	const bool bFoldNameOnly =
		EnumHasAnyFlags(Context.Flags, EReplicatedPropertiesChecksumFlags::SkipNestedStructMembers)
		|| bHitDepthLimit
		|| Context.StructsOnStack.Contains(Struct);

	if (bFoldNameOnly)
	{
		if (bHitDepthLimit)
		{
			UE_LOGF(LogIris, Warning, "ComputeReplicatedPropertiesChecksum reached its maximum depth of %d at struct %ls, whose members will not be covered.", MaxReplicatedPropertiesChecksumDepth, ToCStr(Struct->GetName()));
		}

		UpdateChecksumWithTag(Context.Builder, EReplicatedPropertiesChecksumTag::StructReference);
		UpdateChecksumWithName(Context.Builder, Struct->GetFName());

		if (Context.DetailsText)
		{
			AppendDetailsIndent(Context);
			Context.DetailsText->Appendf(UTF8TEXT("%ls (reference)\n"), *Struct->GetName());
		}

		return;
	}

	Context.StructsOnStack.Add(Struct);
	UpdateChecksumWithStruct(Context, Struct);
	Context.StructsOnStack.Remove(Struct);
}

static void UpdateChecksumWithHeader(FReplicatedPropertiesChecksumContext& Context)
{
	UpdateChecksumWithUint32(Context.Builder, ReplicatedPropertiesChecksumVersion);
	UpdateChecksumWithUint32(Context.Builder, static_cast<uint32>(Context.Flags));
}

void AppendReplicatedPropertiesChecksumCommandArgs(FStringBuilderBase& OutText, EReplicatedPropertiesChecksumFlags Flags)
{
	if (EnumHasAnyFlags(Flags, EReplicatedPropertiesChecksumFlags::IncludeNotReplicatedProperties))
	{
		OutText.Appendf(TEXT(" %s"), NotReplicatedPropertiesChecksumArg);
	}

	if (EnumHasAnyFlags(Flags, EReplicatedPropertiesChecksumFlags::SkipNestedStructMembers))
	{
		OutText.Appendf(TEXT(" %s"), SkipNestedPropertiesChecksumArg);
	}
}

}

namespace UE::Net
{

uint64 ComputeReplicatedPropertiesChecksum(const UStruct* Struct, EReplicatedPropertiesChecksumFlags Flags)
{
	if (!Struct)
	{
		return 0;
	}

	IRIS_PROFILER_SCOPE(ComputeReplicatedPropertiesChecksum);

	Private::FReplicatedPropertiesChecksumContext Context(Flags);
	Private::UpdateChecksumWithHeader(Context);

	Context.StructsOnStack.Add(Struct);
	Private::UpdateChecksumWithStruct(Context, Struct);

	return Context.Builder.Finalize().Hash;
}

uint64 ComputeReplicatedPropertiesChecksum(TConstArrayView<const FProperty*> Properties, EReplicatedPropertiesChecksumFlags Flags)
{
	IRIS_PROFILER_SCOPE(ComputeReplicatedPropertiesChecksum);

	// No struct tags or type name here, so this can never collide with the UStruct overload.
	// That is what lets a caller compare a specific member list without the owning struct's name confounding the result.
	Private::FReplicatedPropertiesChecksumContext Context(Flags);
	Private::UpdateChecksumWithHeader(Context);

	for (const FProperty* Property : Properties)
	{
		if (Private::ShouldChecksumProperty(Context, Property))
		{
			Private::UpdateChecksumWithProperty(Context, Property);
		}
	}

	return Context.Builder.Finalize().Hash;
}

bool ValidateReplicatedPropertiesChecksum(
	const UStruct* Struct,
	uint64 ExpectedChecksum,
	const UTF8CHAR* Context,
	EReplicatedPropertiesChecksumFlags Flags,
	uint64* OutActualChecksum)
{
	const uint64 ActualChecksum = ComputeReplicatedPropertiesChecksum(Struct, Flags);
	if (OutActualChecksum)
	{
		*OutActualChecksum = ActualChecksum;
	}

	if (ActualChecksum == ExpectedChecksum)
	{
		return true;
	}

	// Printed as a complete C++ literal so it can be pasted straight into the expected value, and logged
	// before returning so that the value survives a caller that is about to raise a fatal error.
	const FString StructName = Struct ? Struct->GetName() : FString(TEXT("<null>"));

	// The flags are part of the checksum, so the suggested command has to carry them or it prints a different value.
	TStringBuilder<64> CommandArgsText;
	Private::AppendReplicatedPropertiesChecksumCommandArgs(CommandArgsText, Flags);

	UE_LOGF(LogIris, Error,
		"%s: the replicated properties of %ls no longer match the expected checksum. Expected 0x%016" UINT64_x_FMT "ULL, actual 0x%016" UINT64_x_FMT "ULL (checksum version %u). "
		"Verify that %s still handles every member of the current %ls, then update the expected value to 0x%016" UINT64_x_FMT "ULL. "
		"Run 'Net.Iris.PrintReplicatedPropertiesChecksum %ls%ls' for a per property breakdown.",
		Context, ToCStr(StructName), ExpectedChecksum, ActualChecksum, ReplicatedPropertiesChecksumVersion,
		Context, ToCStr(StructName), ActualChecksum, ToCStr(StructName), CommandArgsText.ToString());

	return false;
}

void AppendReplicatedPropertiesChecksumDetails(FUtf8StringBuilderBase& OutText, const UStruct* Struct, EReplicatedPropertiesChecksumFlags Flags)
{
	if (!Struct)
	{
		OutText << UTF8TEXT("<null struct>\n");
		return;
	}

	Private::FReplicatedPropertiesChecksumContext Context(Flags);
	Context.DetailsText = &OutText;
	Private::UpdateChecksumWithHeader(Context);

	Context.StructsOnStack.Add(Struct);
	Private::UpdateChecksumWithStruct(Context, Struct);

	OutText.Appendf(UTF8TEXT("Checksum 0x%016llxULL (version %u, flags 0x%08x)\n"), Context.Builder.Finalize().Hash, ReplicatedPropertiesChecksumVersion, static_cast<uint32>(Flags));
}

}
