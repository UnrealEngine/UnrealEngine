// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePredictsFieldLayout.h"

#include "Algo/Reverse.h"
#include "Algo/Sort.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Crc.h"
#if UE_WITH_IRIS
#include "Iris/Serialization/ReplicatedPropertiesChecksum.h"
#endif
#include "Serialization/Archive.h"
#include "UObject/EnumProperty.h"
#include "UObject/ObjectKey.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UnrealType.h"
#if WITH_VERSE_VM
#include "UObject/VerseValueProperty.h"
#include "VerseVM/VVMExecutionContext.h"
#endif
#include "VersePredictsLogging.h"
#include "VersePredictsModuleHooks.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseStruct.h"

namespace VersePredictsNet
{
#if !UE_BUILD_SHIPPING
	static int32 GFieldLayoutSkew = 0;
	static FAutoConsoleVariableRef CVarFieldLayoutSkew(
		TEXT("Verse.Predicts.Debug.FieldLayoutSkew"),
		GFieldLayoutSkew,
		TEXT("Server, for tests: make the field layout the server sends differ from the client's, as two versions of a class would. ")
		TEXT("0 = off; 1 = index fields in reverse order; 2 = as 1, and send the first wire field under a name no client has; 3 = as 1, and send the first wire field with another type."),
		ECVF_Cheat);

	static TMap<TObjectKey<UVerseClass>, FClassFieldLayout> GSkewedFieldLayouts;
#endif

	static TMap<TObjectKey<UVerseClass>, FClassFieldLayout> GClassFieldLayouts;
	// Views point to the array's members, which stay in place when serializing a nested struct grows the map.
	static TMap<TObjectKey<UVerseStruct>, TArray<FStructField>> GStructFieldLayouts;

#if UE_WITH_IRIS
	static uint32 GetEnumValuesHash(const UEnum* Enum)
	{
		uint32 Hash = 0;
		for (int32 Index = 0; Enum && Index < Enum->NumEnums(); ++Index)
		{
			Hash = HashCombine(Hash, HashCombine(FCrc::StrCrc32(*Enum->GetNameStringByIndex(Index)), ::GetTypeHash(Enum->GetValueByIndex(Index))));
		}
		return Hash;
	}

	static const FProperty* ResolveLegacyProperty(const FProperty* Property)
	{
#if WITH_VERSE_VM
		if (const FVRestValueProperty* RestValueProperty = CastField<FVRestValueProperty>(Property))
		{
			// TODO: FSubclassOfTraits::FetchData(const VType*) does not yet unwrap VConcreteType / VCastableType or ensure an
			// unreflected bound class's UClass exists, so concrete_subtype, castable_subtype and uninstantiated subtype bounds
			// still produce a different legacy property here than on BPVM.
			return AutoRTFM::Open([RestValueProperty]() -> const FProperty*
			{
				Verse::FRunningContext Context = Verse::FRunningContextPromise{};
				return const_cast<FVRestValueProperty*>(RestValueProperty)->GetOrCreateLegacyProperty(Context);
			});
		}
#endif
		return Property;
	}
#endif

	/** A hash of Property's type, the types it contains and, for structs, their members' names and types; the same in every process. */
	static uint32 GetPropertyTypeHash(const FProperty* Property, int32 Depth = 0)
	{
#if UE_WITH_IRIS
		constexpr int32 MaxDepth = 16;
		Property = ResolveLegacyProperty(Property);
		if (!Property || Depth > MaxDepth)
		{
			return 0;
		}

		// ComputeReplicatedPropertiesChecksum recurses into FArrayProperty and FOptionalProperty without resolving
		// FVRestValueProperty on VerseVM, so hash their shells directly and recurse through GetPropertyTypeHash.
		auto&& HashContainerProperty = [Property, Depth](const FProperty* InnerProperty)
		{
			const uint32 ShellHash = HashCombine(FCrc::Strihash_DEPRECATED(*Property->GetName()), FCrc::Strihash_DEPRECATED(*Property->GetClass()->GetName()));
			return HashCombine(ShellHash, GetPropertyTypeHash(InnerProperty, Depth + 1));
		};
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
		{
			return HashContainerProperty(ArrayProperty->Inner);
		}
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
		{
			return HashContainerProperty(OptionalProperty->GetValueProperty());
		}

		const UVerseStruct* VerseStruct = nullptr;
		UE::Net::EReplicatedPropertiesChecksumFlags ChecksumFlags = UE::Net::EReplicatedPropertiesChecksumFlags::IncludeNotReplicatedProperties;
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			VerseStruct = Cast<UVerseStruct>(StructProperty->Struct);
			// A Verse struct's non-<predicts> members aren't replicated and can differ in FProperty layout across VMs.
			if (VerseStruct && !VerseStruct->PredictsAsNativeValue())
			{
				ChecksumFlags |= UE::Net::EReplicatedPropertiesChecksumFlags::SkipNestedStructMembers;
			}
		}

		// <predicts> vars aren't replicated by the engine, so the RepSkip filter meant for engine replication must not drop them.
		const uint64 Checksum = UE::Net::ComputeReplicatedPropertiesChecksum(MakeArrayView(&Property, 1), ChecksumFlags);
		uint32 Hash = static_cast<uint32>(Checksum);

		// Iris replication has no maps or sets and names enums only, so its checksum leaves out their element types and enumerators.
		if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
		{
			Hash = HashCombine(Hash, HashCombine(GetPropertyTypeHash(MapProperty->KeyProp, Depth + 1), GetPropertyTypeHash(MapProperty->ValueProp, Depth + 1)));
		}
		else if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
		{
			Hash = HashCombine(Hash, GetPropertyTypeHash(SetProperty->ElementProp, Depth + 1));
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			// The <predicts> serializer writes a Verse struct's <predicts> members in layout order, or its native value, not its reflected members.
			if (VerseStruct && !VerseStruct->PredictsAsNativeValue())
			{
				Hash = HashCombine(Hash, 0U);
				for (const FStructField& Field : GetStructFieldLayout(*VerseStruct))
				{
					Hash = HashCombine(Hash, HashCombine(FCrc::StrCrc32(*Field.MemberName), GetPropertyTypeHash(Field.Property, Depth + 1)));
				}
			}
			else
			{
				for (TFieldIterator<FProperty> It(StructProperty->Struct); It; ++It)
				{
					Hash = HashCombine(Hash, GetPropertyTypeHash(*It, Depth + 1));
				}
				if (VerseStruct)
				{
					Hash = HashCombine(Hash, 1U);
				}
			}
		}
		else if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
		{
			Hash = HashCombine(Hash, GetEnumValuesHash(EnumProperty->GetEnum()));
		}
		else if (const FByteProperty* ByteProperty = CastField<FByteProperty>(Property))
		{
			Hash = HashCombine(Hash, GetEnumValuesHash(ByteProperty->Enum));
		}
		return Hash;
#else
		return 0;
#endif
	}

	static void AddField(FClassFieldLayout& Layout, FAnsiString&& Name, uint32 TypeHash)
	{
		Layout.IndexByName.Add(Name, static_cast<uint32>(Layout.FieldNames.Num()) + 1);
		Layout.FieldNames.Add(MoveTemp(Name));
		Layout.FieldTypeHashes.Add(TypeHash);
	}

	static FClassFieldLayout BuildClassFieldLayout(const UVerseClass& Class)
	{
		TArray<const UVerseClass*, TInlineAllocator<8>> Hierarchy;
		Class.ForEachClassInHierarchy([&Hierarchy](const UVerseClass* Declaring)
		{
			Hierarchy.Add(Declaring);
			return true;
		});
		Algo::Reverse(Hierarchy);

		FClassFieldLayout Layout;
		for (const UVerseClass* Declaring : Hierarchy)
		{
			TArray<TPair<FAnsiString, FName>, TInlineAllocator<16>> Vars;
			for (const TPair<FAnsiString, FPredictsVarInfo>& Var : Declaring->PredictsVars)
			{
				if (!Var.Value.bExtern && !Layout.IndexByName.Contains(Var.Key))
				{
					Vars.Emplace(Var.Key, Var.Value.PropertyName);
				}
			}
			Algo::SortBy(Vars, &TPair<FAnsiString, FName>::Key);
			for (TPair<FAnsiString, FName>& Var : Vars)
			{
				AddField(Layout, MoveTemp(Var.Key), GetPropertyTypeHash(Class.FindPropertyByName(Var.Value)));
			}
		}

		Layout.NumFullStateFields = Layout.FieldNames.Num();
		struct FNativeField
		{
			FAnsiString Name;
			FName PropertyName;
			bool bFullState;
		};
		TArray<FNativeField, TInlineAllocator<4>> NativeFields;
		PredictsHooks::ForEachNativeReplicatedField(Class, [&Layout, &NativeFields](const FAnsiString& FieldName, FName PropertyName, bool bFullState)
		{
			if (!Layout.IndexByName.Contains(FieldName) && !NativeFields.ContainsByPredicate([&FieldName](const FNativeField& Field) { return Field.Name == FieldName; }))
			{
				NativeFields.Add({FieldName, PropertyName, bFullState});
			}
		});
		NativeFields.Sort([](const FNativeField& Left, const FNativeField& Right)
		{
			return Left.bFullState != Right.bFullState ? Left.bFullState : Left.Name < Right.Name;
		});
		for (FNativeField& Field : NativeFields)
		{
			AddField(Layout, MoveTemp(Field.Name), GetPropertyTypeHash(Class.FindPropertyByName(Field.PropertyName)));
			Layout.NumFullStateFields += Field.bFullState ? 1 : 0;
		}
		return Layout;
	}

#if !UE_BUILD_SHIPPING
	static FClassFieldLayout BuildSkewedFieldLayout(const FClassFieldLayout& Layout)
	{
		FClassFieldLayout Skewed;
		for (int32 Position = Layout.FieldNames.Num() - 1; Position >= 0; --Position)
		{
			AddField(Skewed, FAnsiString(Layout.FieldNames[Position]), Layout.FieldTypeHashes[Position]);
		}
		return Skewed;
	}
#endif

	const FClassFieldLayout& GetClassFieldLayout(const UVerseClass& Class)
	{
		check(IsInGameThread());
		if (const FClassFieldLayout* Cached = GClassFieldLayouts.Find(&Class))
		{
			return *Cached;
		}
		return GClassFieldLayouts.Add(&Class, BuildClassFieldLayout(Class));
	}

	TConstArrayView<FStructField> GetStructFieldLayout(const UVerseStruct& Struct)
	{
		check(IsInGameThread());
		if (const TArray<FStructField>* Cached = GStructFieldLayouts.Find(&Struct))
		{
			return *Cached;
		}

		TArray<FStructField> Members;
		Members.Reserve(Struct.PredictsVars.Num());
		for (const auto& [MemberName, PropertyName] : Struct.PredictsVars)
		{
			FProperty* Property = Struct.FindPropertyByName(PropertyName);
			check(Property);
			Members.Add({MemberName, Property});
		}
		Algo::SortBy(Members, &FStructField::MemberName);
		return GStructFieldLayouts.Add(&Struct, MoveTemp(Members));
	}

	const FClassFieldLayout& GetServerWireFieldLayout(const UVerseClass& Class)
	{
#if !UE_BUILD_SHIPPING
		if (GFieldLayoutSkew != 0)
		{
			if (const FClassFieldLayout* Cached = GSkewedFieldLayouts.Find(&Class))
			{
				return *Cached;
			}
			return GSkewedFieldLayouts.Add(&Class, BuildSkewedFieldLayout(GetClassFieldLayout(Class)));
		}
#endif
		return GetClassFieldLayout(Class);
	}

	void SaveFieldLayout(FArchive& Ar, const UVerseClass* Class)
	{
		check(Ar.IsSaving());
		if (!Class)
		{
			uint16 NoFields = 0;
			Ar << NoFields;
			return;
		}

		const FClassFieldLayout& Layout = GetServerWireFieldLayout(*Class);
		uint16 NumFields = static_cast<uint16>(Layout.FieldNames.Num());
		Ar << NumFields;
		for (uint16 Position = 0; Position < NumFields; ++Position)
		{
			FAnsiString Name = Layout.FieldNames[Position];
			uint32 TypeHash = Layout.FieldTypeHashes[Position];
#if !UE_BUILD_SHIPPING
			if (GFieldLayoutSkew == 2 && Position == 0)
			{
				Name += "_SkewedAway";
			}
			if (GFieldLayoutSkew == 3 && Position == 0)
			{
				TypeHash = ~TypeHash;
			}
#endif
			Ar << Name;
			Ar << TypeHash;
		}
	}

	FReceivedFieldLayout LoadFieldLayout(FArchive& Ar, const UClass* ClientClass)
	{
		check(Ar.IsLoading());
		const UVerseClass* ClientVerseClass = Cast<UVerseClass>(ClientClass);
		const FClassFieldLayout* ClientLayout = ClientVerseClass ? &GetClassFieldLayout(*ClientVerseClass) : nullptr;

		FReceivedFieldLayout Received;
		uint16 NumFields = 0;
		Ar << NumFields;
		for (uint16 Position = 0; Position < NumFields && !Ar.IsError(); ++Position)
		{
			FAnsiString Name;
			uint32 TypeHash = 0;
			Ar << Name;
			Ar << TypeHash;

			const uint32 ClientIndex = ClientLayout ? ClientLayout->FindIndex(Name) : FClassFieldLayout::InvalidIndex;
			if (ClientIndex == FClassFieldLayout::InvalidIndex)
			{
				UE_LOGF(LogVersePredicts, Warning, "%ls.%s: the server replicates a <predicts> var this client's class doesn't have; its values are dropped",
					*GetNameSafe(ClientClass), *Name);
				Received.FieldNames.AddDefaulted();
			}
			else if (ClientLayout->FieldTypeHashes[ClientIndex - 1] != TypeHash)
			{
				UE_LOGF(LogVersePredicts, Warning, "%ls.%s: the server's <predicts> var has another type than this client's; its values are dropped",
					*GetNameSafe(ClientClass), *Name);
				Received.FieldNames.AddDefaulted();
			}
			else
			{
				Received.FieldNames.Add(MoveTemp(Name));
			}
		}
		return Received;
	}

	void ResetFieldLayouts()
	{
		check(IsInGameThread());
		GClassFieldLayouts.Reset();
		GStructFieldLayouts.Reset();
#if !UE_BUILD_SHIPPING
		GSkewedFieldLayouts.Reset();
#endif
	}

	template<typename TypeType, typename LayoutType>
	static void RemoveLayoutsOfDeadTypes(TMap<TObjectKey<TypeType>, LayoutType>& Layouts)
	{
		for (typename TMap<TObjectKey<TypeType>, LayoutType>::TIterator It = Layouts.CreateIterator(); It; ++It)
		{
			if (!It.Key().ResolveObjectPtr())
			{
				It.RemoveCurrent();
			}
		}
	}

	void PruneFieldLayouts()
	{
		check(IsInGameThread());
		RemoveLayoutsOfDeadTypes(GClassFieldLayouts);
		RemoveLayoutsOfDeadTypes(GStructFieldLayouts);
#if !UE_BUILD_SHIPPING
		RemoveLayoutsOfDeadTypes(GSkewedFieldLayouts);
#endif
	}
}
