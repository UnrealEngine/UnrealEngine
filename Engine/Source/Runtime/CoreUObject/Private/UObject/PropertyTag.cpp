// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/PropertyTag.h"

#include "Misc/AsciiSet.h"
#include "Serialization/ArchiveUObjectFromStructuredArchive.h"
#include "Serialization/SerializedPropertyScope.h"
#include "String/ParseTokens.h"
#include "String/Split.h"
#include "UObject/BlueprintsObjectVersion.h"
#include "UObject/DebugSerializationFlags.h"
#include "UObject/InstanceDataObjectUtils.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/OverriddenObjectsExternalHandler.h"
#include "UObject/Package.h"
#include "UObject/PropertyHelper.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectThreadContext.h"

#ifndef UE_ENABLE_SERIALIZE_TAGGED_PROPERTY_TRACING
#define UE_ENABLE_SERIALIZE_TAGGED_PROPERTY_TRACING 0
#endif

#if UE_ENABLE_SERIALIZE_TAGGED_PROPERTY_TRACING
#include "Trace/Trace.inl"
#endif

/** Flags used for serialization of FPropertyTag. DO NOT EDIT THESE VALUES! */
enum class EPropertyTagFlags : uint8
{
	None						= 0x00,
	HasArrayIndex				= 0x01,
	HasPropertyGuid				= 0x02,
	HasPropertyExtensions		= 0x04,
	HasBinaryOrNativeSerialize	= 0x08,
	BoolTrue					= 0x10,
	SkippedSerialize			= 0x20,
};

ENUM_CLASS_FLAGS(EPropertyTagFlags);

/**
 * Enum flags that indicate that additional data was serialized for that property tag.
 * Registered flags should be serialized in ascending order.
 */
enum class EPropertyTagExtension : uint8
{
	NoExtension					= 0x00,
	ReserveForFutureUse			= 0x01, // Can be used to add a next group of extensions

	////////////////////////////////////////////////
	// First extension group
	OverridableInformation		= 0x02,
	HasExternalsObjects			= 0x04,

	//
	// Add more extensions for the first group here
	//
};

ENUM_CLASS_FLAGS(EPropertyTagExtension);

thread_local FPropertyTagScope::FState FPropertyTagScope::State;

/*-----------------------------------------------------------------------------
FPropertyTag
-----------------------------------------------------------------------------*/
FPropertyTag::FPropertyTag()
	: OverrideOperation(EOverriddenPropertyOperation::None)
{
}

FPropertyTag::FPropertyTag(FProperty* Property, int32 InIndex, uint8* Value)
	: Prop(Property)
	, Name(Property->GetFName())
	, ArrayIndex(InIndex)
	, OverrideOperation(EOverriddenPropertyOperation::None)
{
	SetType(UE::FPropertyTypeName(Property));

	if (FBoolProperty* Bool = CastField<FBoolProperty>(Property))
	{
		BoolVal = Bool->GetPropertyValue(Value);
	}
}

void FPropertyTag::SetProperty(FProperty* Property)
{
	Prop = Property;
}

void FPropertyTag::SetPropertyGuid(const FGuid& InPropertyGuid)
{
	HasPropertyGuid = InPropertyGuid.IsValid();
	PropertyGuid = InPropertyGuid;
}

void FPropertyTag::SetType(UE::FPropertyTypeName InFullType)
{
	TypeName = InFullType;
	Type = TypeName.GetName();
}

static EPropertyTagExtension CalculatePropertyExtensionFlags(FArchive& UnderlyingArchive, FPropertyTag& Tag)
{
	EPropertyTagExtension PropertyTagExtensions = EPropertyTagExtension::NoExtension;

	if (UnderlyingArchive.IsSaving())
	{
		if(FOverridableSerializationLogic::IsEnabled())
		{
			Tag.OverrideOperation = FOverridableSerializationLogic::GetOverriddenPropertyOperation(UnderlyingArchive, Tag.GetProperty());
			PropertyTagExtensions |= EPropertyTagExtension::OverridableInformation;
		}
		else
		{
			Tag.OverrideOperation = EOverriddenPropertyOperation::None;
		}

		if (Tag.GetProperty()->HasAnyPropertyFlags(CPF_ExperimentalOverridableLogic))
		{
			Tag.bExperimentalOverridableLogic = true;
			PropertyTagExtensions |= EPropertyTagExtension::OverridableInformation;
		}
		else
		{
			Tag.bExperimentalOverridableLogic = false;
		}
		
		Tag.bExperimentalExternalObjects = false;
#if WITH_EDITOR
		if (Tag.GetProperty()->HasAllPropertyFlags(CPF_ExperimentalOverridableLogic|CPF_ExperimentalExternalObjects) && !UnderlyingArchive.IsCooking())
		{
			FUObjectSerializeContext* Context = FUObjectThreadContext::Get().GetSerializeContext();
			if (Context->SerializedObject)
			{
				Tag.bExperimentalExternalObjects = FPropertyArrayExternalObjectHandler::Get().IsSavingExternal(Context->SerializedObject, Tag.GetProperty());
			}
			
			PropertyTagExtensions |= EPropertyTagExtension::HasExternalsObjects;
		}		
#endif // WITH_EDITOR
	}

	return PropertyTagExtensions;
}

static void SerializePropertyExtensions(FStructuredArchive::FSlot Slot, EPropertyTagExtension PropertyTagExtensions, FPropertyTag& Tag)
{
	// Serialize tag extensions, consider doing an init function and context as `EClassSerializationControlExtension` if we add more extensions
	if (Slot.GetArchiveState().IsTextFormat())
	{
		Slot << SA_OPTIONAL_ATTRIBUTE(TEXT("PropertyExtensions"), PropertyTagExtensions, EPropertyTagExtension::NoExtension);
	}
	else
	{
		Slot << SA_ATTRIBUTE(TEXT("PropertyExtensions"), PropertyTagExtensions);
	}

	// OverridableInformation
	if (EnumHasAnyFlags(PropertyTagExtensions, EPropertyTagExtension::OverridableInformation))
	{
		Slot << SA_ATTRIBUTE(TEXT("OverriddenPropertyOperation"), Tag.OverrideOperation);
		Slot << SA_ATTRIBUTE(TEXT("ExperimentalOverridableLogic"), Tag.bExperimentalOverridableLogic);
	}

	if (EnumHasAnyFlags(PropertyTagExtensions, EPropertyTagExtension::HasExternalsObjects))
	{
		bool bValue = Tag.bExperimentalExternalObjects.Get(false);
		Slot << SA_ATTRIBUTE(TEXT("ExperimentalExternalObjects"), bValue);
		Tag.bExperimentalExternalObjects = bValue;
	}
}

static void ParsePathName(FStringView Path, UE::FPropertyTypeNameBuilder& Builder)
{
	FStringView OuterChain;
	FStringView ObjectName;
	if (UE::String::SplitLastOfAnyChar(Path, {TEXT('.'), TEXT(':')}, OuterChain, ObjectName))
	{
		Builder.AddName(FName(ObjectName));
		Builder.BeginParameters();
		UE::String::ParseTokensMultiple(OuterChain, {TEXT('.'), TEXT(':')}, [&Builder](FStringView Outer)
		{
			Builder.AddName(FName(Outer));
		});
		Builder.EndParameters();
	}
	else
	{
		Builder.AddName(FName(Path));
	}
}

FORCENOINLINE void LoadPropertyTagNoFullType(FStructuredArchive::FSlot Slot, FPropertyTag& Tag)
{
	const auto AddEnumPath = [](UE::FPropertyTypeNameBuilder& Builder, FName EnumName)
	{
		TStringBuilder<256> EnumPath(InPlace, EnumName);
		if (FAsciiSet::HasNone(EnumPath.ToView(), ".:"))
		{
			Builder.AddName(EnumName);
		}
		else
		{
			ParsePathName(EnumPath, Builder);
		}
	};

	FArchive& UnderlyingArchive = Slot.GetUnderlyingArchive();
	const bool bIsTextFormat = UnderlyingArchive.IsTextFormat();
	const FPackageFileVersion Version = UnderlyingArchive.UEVer();

	check(UnderlyingArchive.IsLoading());

	if (!bIsTextFormat)
	{
		Slot << SA_ATTRIBUTE(TEXT("Name"), Tag.Name);
		if (Tag.Name.IsNone())
		{
			return;
		}
	}

	Slot << SA_ATTRIBUTE(TEXT("Type"), Tag.Type);

	if (!bIsTextFormat)
	{
		Slot << SA_ATTRIBUTE(TEXT("Size"), Tag.Size);
		Slot << SA_ATTRIBUTE(TEXT("ArrayIndex"), Tag.ArrayIndex);
	}

	if (Tag.Type.GetNumber() == NAME_NO_NUMBER_INTERNAL)
	{
		// Build Tag.TypeName from the partial type name that was saved in older versions.
		UE::FPropertyTypeNameBuilder TypeBuilder;
		TypeBuilder.AddName(Tag.Type);

		const FNameEntryId TagType = Tag.Type.GetComparisonIndex();

		// only need to serialize this for structs
		if (TagType == NAME_StructProperty)
		{
			TypeBuilder.BeginParameters();
			FName StructName;
			FGuid StructGuid;
			Slot << SA_ATTRIBUTE(TEXT("StructName"), StructName);
			TypeBuilder.AddName(StructName);
			if (Version >= VER_UE4_STRUCT_GUID_IN_PROPERTY_TAG)
			{
				if (bIsTextFormat)
				{
					Slot << SA_OPTIONAL_ATTRIBUTE(TEXT("StructGuid"), StructGuid, FGuid());
				}
				else
				{
					Slot << SA_ATTRIBUTE(TEXT("StructGuid"), StructGuid);
				}
				if (StructGuid.IsValid())
				{
					TypeBuilder.AddGuid(StructGuid);
				}
			}
			TypeBuilder.EndParameters();
		}
		// only need to serialize this for bools
		else if (TagType == NAME_BoolProperty && !UnderlyingArchive.IsTextFormat())
		{
			if (UnderlyingArchive.IsSaving())
			{
				FSerializedPropertyScope SerializedProperty(UnderlyingArchive, Tag.GetProperty());
				Slot << SA_ATTRIBUTE(TEXT("BoolVal"), Tag.BoolVal);
			}
			else
			{
				Slot << SA_ATTRIBUTE(TEXT("BoolVal"), Tag.BoolVal);
			}
		}
		// only need to serialize this for bytes/enums
		else if (TagType == NAME_ByteProperty)
		{
			FName EnumName;
			if (UnderlyingArchive.IsTextFormat())
			{
				Slot << SA_OPTIONAL_ATTRIBUTE(TEXT("EnumName"), EnumName, NAME_None);
			}
			else
			{
				Slot << SA_ATTRIBUTE(TEXT("EnumName"), EnumName);
			}
			if (!EnumName.IsNone())
			{
				TypeBuilder.BeginParameters();
				AddEnumPath(TypeBuilder, EnumName);
				TypeBuilder.EndParameters();
			}
		}
		else if (TagType == NAME_EnumProperty)
		{
			FName EnumName;
			Slot << SA_ATTRIBUTE(TEXT("EnumName"), EnumName);
			TypeBuilder.BeginParameters();
			AddEnumPath(TypeBuilder, EnumName);
			TypeBuilder.AddName(NAME_ByteProperty);
			TypeBuilder.EndParameters();
		}
		// need to serialize the InnerType for arrays
		else if (TagType == NAME_ArrayProperty)
		{
			FName InnerType;
			if (Version >= VAR_UE4_ARRAY_PROPERTY_INNER_TAGS)
			{
				Slot << SA_ATTRIBUTE(TEXT("InnerType"), InnerType);
			}
			TypeBuilder.BeginParameters();
			TypeBuilder.AddName(InnerType);
			TypeBuilder.EndParameters();
		}
		// need to serialize the InnerType for optionals.
		else if (TagType == NAME_OptionalProperty)
		{
			FName InnerType;
			Slot << SA_ATTRIBUTE(TEXT("InnerType"), InnerType);
			TypeBuilder.BeginParameters();
			TypeBuilder.AddName(InnerType);
			TypeBuilder.EndParameters();
		}
		else if (Version >= VER_UE4_PROPERTY_TAG_SET_MAP_SUPPORT)
		{
			if (TagType == NAME_SetProperty)
			{
				FName InnerType;
				Slot << SA_ATTRIBUTE(TEXT("InnerType"), InnerType);
				TypeBuilder.BeginParameters();
				TypeBuilder.AddName(InnerType);
				TypeBuilder.EndParameters();
			}
			else if (TagType == NAME_MapProperty)
			{
				FName InnerType;
				FName ValueType;
				Slot << SA_ATTRIBUTE(TEXT("InnerType"), InnerType);
				Slot << SA_ATTRIBUTE(TEXT("ValueType"), ValueType);
				TypeBuilder.BeginParameters();
				TypeBuilder.AddName(InnerType);
				TypeBuilder.AddName(ValueType);
				TypeBuilder.EndParameters();
			}
		}

		Tag.TypeName = TypeBuilder.Build();
	}

	// Property tags to handle renamed blueprint properties effectively.
	if (Version >= VER_UE4_PROPERTY_GUID_IN_PROPERTY_TAG)
	{
		if (bIsTextFormat)
		{
			Slot << SA_OPTIONAL_ATTRIBUTE(TEXT("PropertyGuid"), Tag.PropertyGuid, FGuid());
			Tag.HasPropertyGuid = Tag.PropertyGuid.IsValid();
		}
		else
		{
			Slot << SA_ATTRIBUTE(TEXT("HasPropertyGuid"), Tag.HasPropertyGuid);
			if (Tag.HasPropertyGuid)
			{
				Slot << SA_ATTRIBUTE(TEXT("PropertyGuid"), Tag.PropertyGuid);
			}
		}
	}

	if (Version >= EUnrealEngineObjectUE5Version::PROPERTY_TAG_EXTENSION_AND_OVERRIDABLE_SERIALIZATION)
	{
		EPropertyTagExtension PropertyTagExtensions = CalculatePropertyExtensionFlags(UnderlyingArchive, Tag);
		SerializePropertyExtensions(Slot, PropertyTagExtensions, Tag);
	}

	Tag.SerializeType = EPropertyTagSerializeType::Unknown;
}

FORCENOINLINE void SerializePropertyTagAsText(FStructuredArchive::FSlot Slot, FPropertyTag& Tag)
{
	FArchive& UnderlyingArchive = Slot.GetUnderlyingArchive();

	Slot << SA_ATTRIBUTE(TEXT("Type"), Tag.TypeName);
	if (UnderlyingArchive.IsLoading())
	{
		Tag.SetType(Tag.TypeName);
	}

	bool bHasBinaryOrNativeSerialize = (Tag.SerializeType == EPropertyTagSerializeType::BinaryOrNative);
	bool bSkippedSerialize = (Tag.SerializeType == EPropertyTagSerializeType::Skipped);

	Slot << SA_OPTIONAL_ATTRIBUTE(TEXT("PropertyGuid"), Tag.PropertyGuid, FGuid());
	Slot << SA_OPTIONAL_ATTRIBUTE(TEXT("HasBinaryOrNativeSerialize"), bHasBinaryOrNativeSerialize, false);
	Slot << SA_OPTIONAL_ATTRIBUTE(TEXT("SkippedSerialize"), bSkippedSerialize, false);

	Tag.HasPropertyGuid = Tag.PropertyGuid.IsValid();
	Tag.SerializeType = bSkippedSerialize ? EPropertyTagSerializeType::Skipped
		: (bHasBinaryOrNativeSerialize ? EPropertyTagSerializeType::BinaryOrNative : EPropertyTagSerializeType::Property);

	EPropertyTagExtension PropertyTagExtensions = CalculatePropertyExtensionFlags(UnderlyingArchive, Tag);
	SerializePropertyExtensions(Slot, PropertyTagExtensions, Tag);
}

// Serializer.
FArchive& operator<<(FArchive& Ar, FPropertyTag& Tag)
{
	FStructuredArchiveFromArchive(Ar).GetSlot() << Tag;
	return Ar;
}

void operator<<(FStructuredArchive::FSlot Slot, FPropertyTag& Tag)
{
	FArchive& UnderlyingArchive = Slot.GetUnderlyingArchive();
	const bool bIsTextFormat = UnderlyingArchive.IsTextFormat();
	const FPackageFileVersion Version = UnderlyingArchive.UEVer();

	check(!UnderlyingArchive.GetArchiveState().UseUnversionedPropertySerialization());
	checkf(!UnderlyingArchive.IsSaving() || Tag.GetProperty(), TEXT("FPropertyTag must be constructed with a valid property when used for saving data!"));

	if (UNLIKELY(Version < EUnrealEngineObjectUE5Version::PROPERTY_TAG_COMPLETE_TYPE_NAME))
	{
		LoadPropertyTagNoFullType(Slot, Tag);
		return;
	}

	if (UnderlyingArchive.IsSaving())
	{
		Tag.SerializeType = Tag.SerializeType == EPropertyTagSerializeType::Skipped ? Tag.SerializeType
			: (Tag.GetProperty()->UseBinaryOrNativeSerialization(UnderlyingArchive)
				? EPropertyTagSerializeType::BinaryOrNative : EPropertyTagSerializeType::Property);
#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
		// A property whose values were loaded as tagged data under a tag flagged as
		// native-serialized is saved under that flag again.
		if (Tag.SerializeType == EPropertyTagSerializeType::Property && UE::IsNativeSerializedTagProperty(Tag.GetProperty()))
		{
			Tag.SerializeType = EPropertyTagSerializeType::BinaryOrNative;
		}
#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
	}

	if (UNLIKELY(bIsTextFormat))
	{
		SerializePropertyTagAsText(Slot, Tag);
		return;
	}

	Slot << SA_ATTRIBUTE(TEXT("Name"), Tag.Name);
	if (Tag.Name.IsNone())
	{
		return;
	}

	Slot << SA_ATTRIBUTE(TEXT("Type"), Tag.TypeName);
	if (UnderlyingArchive.IsLoading())
	{
		Tag.SetType(Tag.TypeName);
	}

	EPropertyTagFlags PropertyTagFlags = EPropertyTagFlags::None;
	EPropertyTagExtension PropertyTagExtensions = CalculatePropertyExtensionFlags(UnderlyingArchive, Tag);

	if (UnderlyingArchive.IsSaving())
	{
		if (Tag.ArrayIndex != 0)
		{
			PropertyTagFlags |= EPropertyTagFlags::HasArrayIndex;
		}
		if (Tag.HasPropertyGuid)
		{
			PropertyTagFlags |= EPropertyTagFlags::HasPropertyGuid;
		}
		if (PropertyTagExtensions != EPropertyTagExtension::NoExtension)
		{
			PropertyTagFlags |= EPropertyTagFlags::HasPropertyExtensions;
		}
		if (Tag.SerializeType == EPropertyTagSerializeType::BinaryOrNative)
		{
			PropertyTagFlags |= EPropertyTagFlags::HasBinaryOrNativeSerialize;
		}
		if (Tag.SerializeType == EPropertyTagSerializeType::Skipped)
		{
			PropertyTagFlags |= EPropertyTagFlags::SkippedSerialize;
		}
		if (Tag.BoolVal && Tag.Type == NAME_BoolProperty)
		{
			PropertyTagFlags |= EPropertyTagFlags::BoolTrue;
		}
	}

	if (UnderlyingArchive.IsSaving())
	{
		// Store the offset of the serialized Size field and the saved flags.
		// These are used by UpdateSavedTag to rewrite the size and flags after serializing the property.
		Tag.SizeOffset = UnderlyingArchive.Tell();
		Tag.SavedTagFlags = uint8(PropertyTagFlags);
	}
	// Size and Flags *must* be written together because UpdateSavedTag depends on it.
	Slot << SA_ATTRIBUTE(TEXT("Size"), Tag.Size);
	Slot << SA_ATTRIBUTE(TEXT("Flags"), PropertyTagFlags);

	if (UnderlyingArchive.IsLoading())
	{
		Tag.HasPropertyGuid = EnumHasAnyFlags(PropertyTagFlags, EPropertyTagFlags::HasPropertyGuid);
		Tag.SerializeType = EnumHasAnyFlags(PropertyTagFlags, EPropertyTagFlags::SkippedSerialize)
			? EPropertyTagSerializeType::Skipped
			: (EnumHasAnyFlags(PropertyTagFlags, EPropertyTagFlags::HasBinaryOrNativeSerialize)
				? EPropertyTagSerializeType::BinaryOrNative : EPropertyTagSerializeType::Property);
		Tag.BoolVal = EnumHasAnyFlags(PropertyTagFlags, EPropertyTagFlags::BoolTrue);
	}

	if (EnumHasAnyFlags(PropertyTagFlags, EPropertyTagFlags::HasArrayIndex))
	{
		Slot << SA_ATTRIBUTE(TEXT("ArrayIndex"), Tag.ArrayIndex);
	}
	else
	{
		Tag.ArrayIndex = 0;
	}

	if (EnumHasAnyFlags(PropertyTagFlags, EPropertyTagFlags::HasPropertyGuid))
	{
		Slot << SA_ATTRIBUTE(TEXT("PropertyGuid"), Tag.PropertyGuid);
	}

	if (EnumHasAnyFlags(PropertyTagFlags, EPropertyTagFlags::HasPropertyExtensions))
	{
		SerializePropertyExtensions(Slot, PropertyTagExtensions, Tag);
	}
}

#if UE_ENABLE_SERIALIZE_TAGGED_PROPERTY_TRACING
UE_TRACE_EVENT_BEGIN(Cpu, SerializeTaggedProperty, NoSync)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, PropertyName)
UE_TRACE_EVENT_END()
#endif

void FPropertyTag::SerializeTaggedProperty(FStructuredArchive::FSlot Slot, FProperty* Property, uint8* Value, const uint8* Defaults) const
{
#if UE_ENABLE_SERIALIZE_TAGGED_PROPERTY_TRACING
	UE_TRACE_LOG_SCOPED_T(Cpu, SerializeTaggedProperty, CpuChannel)
		<< SerializeTaggedProperty.PropertyName(*WriteToString<256>(Property->GetFName()));
#endif

	FArchive& UnderlyingArchive = Slot.GetUnderlyingArchive();
	const int64 StartOfProperty = UnderlyingArchive.Tell();

#if WITH_EDITOR
	static const FName NAME_SerializeTaggedProperty = FName("SerializeTaggedProperty");
	FArchive::FScopeAddDebugData P(UnderlyingArchive, NAME_SerializeTaggedProperty);
	FArchive::FScopeAddDebugData A(UnderlyingArchive, Property->GetFName());
#endif

	FSerializedPropertyScope SerializedProperty(UnderlyingArchive, Property);
	FPropertyTagScope CurrentPropertyTagScope(UnderlyingArchive, this);

#if UE_INTERNAL_LINKER_BOUNDS
	if (UnderlyingArchive.IsLoading() && UnderlyingArchive.IsCriticalError())
	{
#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
		UE::NoteTaggedPropertyLoadFailed(true);
#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
		return;
	}
	bool bSizeWithinBounds = true;
#endif // UE_INTERNAL_LINKER_BOUNDS

	if (!UnderlyingArchive.IsTextFormat() && Property->GetClass() == FBoolProperty::StaticClass())
	{
		UnderlyingArchive.Serialize(nullptr, 0); 

		FBoolProperty* Bool = (FBoolProperty*)Property;
		if (UnderlyingArchive.IsLoading())
		{
			Bool->SetPropertyValue(Value, BoolVal != 0);
		}

		Slot.EnterStream();	// Effectively discard
	}
	else
	{
#if UE_INTERNAL_LINKER_BOUNDS
		bSizeWithinBounds = UnderlyingArchive.ValidateReadWithinBounds(Size);
		if (bSizeWithinBounds)
#endif // UE_INTERNAL_LINKER_BOUNDS
		{
#if UE_INTERNAL_LINKER_BOUNDS
			// Update archive bounds with tagged property known size:
			FArchiveBoundsScope ArchiveBounds(UnderlyingArchive.SetBounds(Size));
#endif // UE_INTERNAL_LINKER_BOUNDS
			Property->SerializeItem(Slot, Value, Defaults);
		}
	}

	// Ensure that we serialize what we expected to serialize.
	const int64 EndOfProperty = UnderlyingArchive.Tell();
	if ((Size && (EndOfProperty - StartOfProperty != Size))
#if UE_INTERNAL_LINKER_BOUNDS
	|| UnderlyingArchive.IsCriticalError()
#endif//UE_INTERNAL_LINKER_BOUNDS
	)
	{
#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
		UE::NoteTaggedPropertyLoadFailed(UnderlyingArchive.IsLoading());
		// In the universal placeholder environment, speculative loads into the unknown
		// property tree, and loads of loose (unknown) properties into an
		// InstanceDataObject, probe payloads that were saved with a native serializer
		// and are not tagged data; failure there is expected and fully recovered below,
		// so don't report it as an error.
		if (FUObjectThreadContext::Get().GetSerializeContext()->bIsLoadingToUnknownPropertyTree
			|| UE::IsPropertyLoose(Property))
		{
			UE_LOGF(LogClass, Verbose, "Skipped speculative load of tagged %ls. Read %" INT64_FMT "B, expected %dB. Package: %ls", *GetFullNameSafe(Property), EndOfProperty - StartOfProperty, Size, *UnderlyingArchive.GetArchiveName());
		}
		else
#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
		{
			UE_LOGF(LogClass, Error, "Failed loading tagged %ls. Read %" INT64_FMT "B, expected %dB. Package: %ls", *GetFullNameSafe(Property), EndOfProperty - StartOfProperty, Size, *UnderlyingArchive.GetArchiveName());
		}
#if UE_INTERNAL_LINKER_BOUNDS
		if (!bSizeWithinBounds)
		{
			Property->ClearValue(Value);
			return;
		}
#endif // UE_INTERNAL_LINKER_BOUNDS
#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
		// Size itself can be garbage when this tag was speculatively read from a payload
		// that wasn't tagged data (best-effort loose property loads). If it doesn't even
		// land within the archive we can't recover here: keep the critical error set so
		// the enclosing scope recovers at its own trusted size.
		if (Size < 0 || StartOfProperty + Size > UnderlyingArchive.TotalSize())
		{
			UnderlyingArchive.SetCriticalError();
			Property->ClearValue(Value);
			return;
		}
#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
		UnderlyingArchive.Seek(StartOfProperty + Size);
		Property->ClearValue(Value);
#if UE_INTERNAL_LINKER_BOUNDS
		UnderlyingArchive.ClearCriticalError();
#endif//UE_INTERNAL_LINKER_BOUNDS
	}
#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
	else if (UnderlyingArchive.IsLoading())
	{
		UE::NoteTaggedPropertyLoadFailed(false);
	}
#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS

	if (UnderlyingArchive.IsSaving())
	{
		// ConvertFromType overloads call this through a const reference, but are only loading.
		// Callers that save have a mutable reference and the const_cast here is lower-cost than
		// changing a public API.
		FPropertyTag& MutableTag = const_cast<FPropertyTag&>(*this);
		MutableTag.Size = IntCastChecked<int32>(EndOfProperty - StartOfProperty);
		MutableTag.SavedSerializeType = FPropertyTagScope::GetObservedSerializeType();
	}
}

void FPropertyTag::UpdateSavedTag(FArchive& Ar)
{
	if (SizeOffset == INDEX_NONE || !Ar.IsSaving() || Ar.IsTextFormat())
	{
		return;
	}

	bool bSaveTagFlags =
		SavedSerializeType == EPropertyTagSerializeType::Property &&
		SerializeType == EPropertyTagSerializeType::BinaryOrNative;
#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS
	// The flag stays on a property whose values were loaded as tagged data under it.
	if (bSaveTagFlags && UE::IsNativeSerializedTagProperty(GetProperty()))
	{
		bSaveTagFlags = false;
	}
#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS

	if (Size <= 0 && !bSaveTagFlags)
	{
		return;
	}

	const int64 OffsetToRestore = Ar.Tell();
	Ar.Seek(SizeOffset);
	Ar << Size;

	if (bSaveTagFlags)
	{
		uint8 TagFlags = uint8(EPropertyTagFlags(SavedTagFlags) & ~EPropertyTagFlags::HasBinaryOrNativeSerialize);
		Ar << TagFlags;

		SerializeType = EPropertyTagSerializeType::Property;
		SavedTagFlags = TagFlags;
	}

	Ar.Seek(OffsetToRestore);
}
