// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Algo/Transform.h"
#include "Concepts/ScopedEnum.h"
#include "Internationalization/Text.h"
#include "MetasoundLog.h"
#include "MetasoundPolymorphic.h"
#include "Misc/Optional.h"
#include "Templates/UnrealTypeTraits.h"
#include "UObject/NameTypes.h"

#include <type_traits>

#define UE_API METASOUNDFRONTEND_API

// NOTE: Metasound Enum types are defined outside of Engine so can't use the UENUM type reflection here.
// Basic reflection is provides using template specialization and Macros defined below.

// Example usage:
//
// 1. Declare an Enum class.
// enum class EMyOtherTestEnum : int32
// {
//		Alpha = 500,
//		Beta = -666,
//		Gamma = 333
// };

// 2. Declare its wrapper types using the DECLARE_METASOUND_ENUM macro.
// DECLARE_METASOUND_ENUM(EMyOtherTestEnum, EMyOtherTestEnum::Gamma, METASOUNDSTANDARDNODES_API, FMyOtherTestEnumTypeInfo, FMyOtherTestEnumReadRef, FMyOtherTestEnumWriteRef)

// 3. Define it using the BEGIN/ENTRY/END macros
// DEFINE_METASOUND_ENUM_BEGIN(EMyOtherTestEnum)
// 		DEFINE_METASOUND_ENUM_ENTRY(EMyOtherTestEnum::Alpha, "AlphaDescription", "Alpha", "AlphaDescriptionTT", "Alpha tooltip"),
// 		DEFINE_METASOUND_ENUM_ENTRY(EMyOtherTestEnum::Beta, "BetaDescription", "Beta", "BetaDescriptioTT", "Beta tooltip"),
// 		DEFINE_METASOUND_ENUM_ENTRY(EMyOtherTestEnum::Gamma, "GammaDescription", "Gamma", "GammaDescriptionTT", "Gamma tooltip")
// DEFINE_METASOUND_ENUM_END()

namespace Metasound
{
	class FOperatorSettings;

	// Struct to hold each of the entries of the Enum.
	struct FEnumEntry
	{
		int32 Value = 0;
		FName Name;
#if WITH_EDITOR
		FText DisplayName;
		FText Tooltip;
#endif
	};

	template<typename T>
	using TEnumEntry UE_DEPRECATED(6.0, "Please use Metasound::FEnumEntry instead. Entries are no longer templated on the enum type.") = FEnumEntry;

	/** Metasound Enum Helper
	 */
	template<typename T>
	struct TEnumHelper
	{
		static_assert(std::is_enum_v<T>, "Please define a specialization of this class. The DECLARE_METASOUND_ENUM macros will do this for you");
	};

	/** Deprecated compatibility shim. TEnumHelper carries GetNamespace and GetAllEntries, but not
	 *  the three conversion helpers this type used to inherit, so it cannot be a plain alias without
	 *  hard-breaking callers of ToName, FromName and GetAllNames.
	 */
	template<typename T>
	struct UE_DEPRECATED(6.0, "Use Metasound::TEnumHelper for GetNamespace and GetAllEntries; for conversions use FEnumBase or TEnum<>, which resolve through the polymorphic base rather than per enum type.")
	TEnumStringHelper : TEnumHelper<T>
	{
		static TOptional<FName> ToName(T InValue)
		{
			for (const FEnumEntry& Entry : TEnumHelper<T>::GetAllEntries())
			{
				if (Entry.Value == static_cast<int32>(InValue))
				{
					return Entry.Name;
				}
			}
			return {};
		}

		static TOptional<T> FromName(const FName InName)
		{
			for (const FEnumEntry& Entry : TEnumHelper<T>::GetAllEntries())
			{
				if (Entry.Name == InName)
				{
					return static_cast<T>(Entry.Value);
				}
			}
			return {};
		}

		static TArray<FName> GetAllNames()
		{
			TArray<FName> Names;
			for (const FEnumEntry& Entry : TEnumHelper<T>::GetAllEntries())
			{
				Names.Emplace(Entry.Name);
			}
			return Names;
		}
	};

	/** Static per-enum-type data, one instance per TEnum<> specialization.
	 *
	 * FEnumBase holds a pointer to this rather than reaching for a virtual, for two reasons:
	 * identity has to be readable from a base reference (see CHasPolymorphicTypeFunctions, which
	 * FChannelAgnosticType satisfies the same way), and the entry table has to be readable from
	 * inside FEnumBase's constructor, where a virtual would still resolve to the base.
	 */
	struct FEnumTypeDesc
	{
		FName TypeName = NAME_None;					// Registered MetaSound data type, e.g. "Enum:InterpMethod".
		const void* TypeId = nullptr;
		TArrayView<const FEnumEntry> Entries;
		int32 DefaultValue = 0;						// Fallback when a literal does not name an entry.
	};

	/** True when DECLARE_METASOUND_DATA_REFERENCE_TYPES has been seen for T. Enums declared through
	 *  DECLARE_METASOUND_ENUM always have it; a bare TEnum<> alias (as used in tests) does not.
	 */
	template<typename T>
	concept CHasDataReferenceTypeInfo = requires { TDataReferenceTypeInfo<T>::TypeName; };

	// Base type of all enums.
	// To minimize FName bloat we'll use TCHAR* internally
	// To minimize code bloat try and do as much as possible here to avoid TEnum specialization.
	class FEnumBase
	{
	public:
		virtual ~FEnumBase() = default;

		/** Constructs the abstract base itself, which has no entry table of its own.
		 *  This is what an unconnected "Enum" pin resolves to: the value is whatever the literal
		 *  said, and ToName() has nothing to resolve it against. Concrete enums go through the
		 *  protected constructors below, which validate against their entry table.
		 */
		explicit FEnumBase(const int32 InValue = 0)
			: EnumValue(InValue)
		{
		}

		// Metasound polymorphic type Id + Name (required for intrusive data references to resolve).
		UE_API const FName& GetDataTypeName() const;
		UE_API const void* GetDataTypeId() const;

		static const FEnumEntry* FindEntryByKey(const FName InKey, const TArrayView<const FEnumEntry> Entries)
		{
			return Entries.FindByPredicate([InKey](const FEnumEntry& InEnumEntry) -> bool { return InEnumEntry.Name == InKey; });
		}

		static const FEnumEntry* FindEntryByKey(const TCHAR* InString, const TArrayView<const FEnumEntry> Entries)
		{
			// FNAME_Find so that a graph carrying a bad literal does not intern it on every parse.
			const FName Key(InString, FNAME_Find);
			return Key.IsNone() ? nullptr : FindEntryByKey(Key, Entries);
		}
		static const FEnumEntry* FindEntryByValue(const int32 InValue, const TArrayView<const FEnumEntry> Entries)
		{
			return Entries.FindByPredicate([InValue](const FEnumEntry& InEntry) -> bool { return InEntry.Value == InValue; });
		}

		/** All entries of the concrete enum this instance was constructed as. Empty for the base. */
		TArrayView<const FEnumEntry> GetAllEntries() const
		{
			return TypeDesc ? TypeDesc->Entries : TArrayView<const FEnumEntry>();
		}

		bool FromString(const TCHAR* InString)
		{
			if (const FEnumEntry* Found = FindEntryByKey(InString, GetAllEntries()))
			{
				EnumValue = Found->Value;
				return true;
			}
			return false;
		}

		bool FromInt(const int32 InValue)
		{
			if (FindEntryByValue(InValue, GetAllEntries()))
			{
				EnumValue = InValue;
				return true;
			}
			return false;
		}

		bool FromName(const FName InName)
		{
			if (const FEnumEntry* Found = FindEntryByKey(InName, GetAllEntries()))
			{
				EnumValue = Found->Value;
				return true;
			}
			return false;
		}

		/** The value this enum falls back to. Zero for the abstract base, which has no entries. */
		int32 GetDefaultValue() const
		{
			return TypeDesc ? TypeDesc->DefaultValue : 0;
		}

		void SetToDefault()
		{
			EnumValue = GetDefaultValue();
		}

		int32 ToInt() const
		{
			return EnumValue;
		}

		TOptional<FName> ToName() const
		{
			return ToName(EnumValue, GetAllEntries());
		}

	protected:
		/** Constructors used by TEnum<>. The descriptor is passed in rather than fetched through a
		 *  virtual because during FEnumBase's constructor the vtable is still FEnumBase's.
		 */
		FEnumBase(const int32 InValue, const FEnumTypeDesc& InDesc)
			: TypeDesc(&InDesc)
			, EnumValue(InDesc.DefaultValue)
		{
			if (const FEnumEntry* Found = FindEntryByValue(InValue, InDesc.Entries))
			{
				EnumValue = Found->Value;
			}
			else
			{
				LogWarningOnFailedConversion(FString::FromInt(InValue), TEXT("Value"), InDesc);
			}
		}

		FEnumBase(const TCHAR* InString, const FEnumTypeDesc& InDesc)
			: TypeDesc(&InDesc)
			, EnumValue(InDesc.DefaultValue)
		{
			if (const FEnumEntry* Found = FindEntryByKey(InString, InDesc.Entries))
			{
				EnumValue = Found->Value;
			}
			else
			{
				LogWarningOnFailedConversion(InString, TEXT("Key"), InDesc);
			}
		}

		static TOptional<FName> ToName(const int32 InValue, const TArrayView<const FEnumEntry> InEntries)
		{
			if (const FEnumEntry* Found = FindEntryByValue(InValue, InEntries))
			{
				return Found->Name;
			}
			return {};
		}

		static UE_API void LogWarningOnFailedConversion(const FString& InValue, const TCHAR* InValueOrKey, const FEnumTypeDesc& InDesc);

		const FEnumTypeDesc* TypeDesc = nullptr;
		int32 EnumValue = 0;
	};

	/** Conceptually abstract, but deliberately not bIsAbstract: that flag means "cannot be
	 *  instantiated, go through CreateNew()", and an unconnected Enum pin needs a real object to
	 *  read. FEnumBase instantiates as an enum with no entries, which reads as 0 and resolves to no
	 *  name. The cost is that "Enum" also gets literal and input nodes registered; connecting one to
	 *  a concrete enum pin will not typecheck, since casts only run derived -> base.
	 */
	template<> struct TPolymorphicTraits<FEnumBase>
	{
		static constexpr bool bIsPolymorphic = true;
		static constexpr bool bIsAbstract = false;
		using BaseType = void;
	};

	/** Metasound Enum Wrapper
	 */
	template<typename EnumType, EnumType DefaultValue>
	class TEnum final : public FEnumBase
	{
	public:
		using Super = FEnumBase;
		using ThisType = TEnum;
		using InnerType = EnumType;
		using SerializedType = int32;
		using UnderlyingType = std::underlying_type_t<EnumType>;
		using PolymorphicTraits = TPolymorphicTraits<ThisType>;

		static constexpr bool EnumTypeIsSupported()
		{
			// make sure this is an enum
			if constexpr (!std::is_enum_v<EnumType>)
			{
				return false;
			}

			// make sure the underlying type is integral
			if constexpr (!std::is_integral_v<UnderlyingType>)
			{
				return false;
			}

			// if this is a scoped enum make sure the underlying type will fit in the serialized type
			if constexpr (UE::CScopedEnum<EnumType>)
			{
				constexpr bool SerializedIsSigned = std::is_signed_v<SerializedType>;
				constexpr bool UnderlyingIsSigned = std::is_signed_v<UnderlyingType>;

				// if the serialized type is signed, the underlying type must be
				// smaller than the serialized type if it is unsigned,
				// or the same size or smaller than the serialized type if it's signed
				if constexpr (SerializedIsSigned)
				{
					return UnderlyingIsSigned
						? sizeof(UnderlyingType) <= sizeof(SerializedType)
						: sizeof(UnderlyingType) < sizeof(SerializedType);
				}

				// otherwise the underlying type must be unsigned and at most the size of the serialized type
				// This is just here in case someone changes the serialized type
				return !UnderlyingIsSigned && sizeof(UnderlyingType) <= sizeof(SerializedType);
			}

			// make an exception for C-style enums so we don't break backward compatibility
			return true;
		}

		static_assert(EnumTypeIsSupported(), "EnumType is not supported for TEnum");

		using Super::ToName;
		using Super::ToInt;
		using Super::FromName;
		using Super::FromString;
		using Super::FromInt;

		/** The static description of this enum. Built on first use so it can safely read the entry
		 *  table and the registered data type name, both of which are themselves lazy statics.
		 */
		static const FEnumTypeDesc& GetTypeDesc()
		{
			static const FEnumTypeDesc Desc = []() -> FEnumTypeDesc
			{
				FEnumTypeDesc Out;
				Out.Entries = TEnumHelper<InnerType>::GetAllEntries();
				Out.DefaultValue = static_cast<int32>(DefaultValue);

				// A TEnum<> that was never run through DECLARE_METASOUND_ENUM has no registered
				// identity. It still converts; it just can't be used as a data reference.
				if constexpr (CHasDataReferenceTypeInfo<ThisType>)
				{
					Out.TypeName = GetMetasoundDataTypeName<ThisType>();
					Out.TypeId = GetMetasoundDataTypeId<ThisType>();
				}
				return Out;
			}();
			return Desc;
		}

		// Default.
		explicit TEnum(const EnumType InValue = DefaultValue)
			: Super(static_cast<int32>(InValue), GetTypeDesc())
		{}

		// From int32 (the common path from a Literal).
		explicit TEnum(const int32 InValue)
			: Super(InValue, GetTypeDesc())
		{}

		// From a key, e.g. "EMyEnum::One".
		explicit TEnum(const TCHAR* InString)
			: Super(InString, GetTypeDesc())
		{}

		explicit TEnum(const FString& InString)
			: TEnum(*InString)
		{}

		explicit TEnum(const FName InValueName)
			: TEnum(*InValueName.ToString())
		{}

		// Get
		EnumType Get() const
		{
			return static_cast<EnumType>(EnumValue);
		}

		// Conversion operator to automatically convert this to its underlying enum type.
		operator EnumType() const
		{
			return static_cast<EnumType>(EnumValue);
		}

		// Static GetAllEntries.
		static TArrayView<const FEnumEntry> GetAllEntriesStatic()
		{
			return TEnumHelper<InnerType>::GetAllEntries();
		}

		// Typed ToName.
		static TOptional<FName> ToName(const InnerType InValue)
		{
			return Super::ToName(static_cast<int32>(InValue), GetAllEntriesStatic());
		}
	};

	template<typename EnumType, EnumType DefaultValue>
	struct TPolymorphicTraits<TEnum<EnumType, DefaultValue>>
	{
		static constexpr bool bIsPolymorphic = true;
		static constexpr bool bIsAbstract = false;
		using BaseType = FEnumBase;
	};

	template<typename T>
	struct TEnumTraits
	{
		static constexpr bool bIsEnum = false;
		using InnerType = int32;
		static constexpr int32 DefaultValue = 0;
	};

	template<typename T, T D>
	struct TEnumTraits<TEnum<T, D>>
	{
		static constexpr bool bIsEnum = true;
		using InnerType = T;
		static constexpr T DefaultValue = D;
	};
}

// Helper macros: for defining/declaring a new Enum to be used in Metasounds.
// * Declares/defines a typedef FEnum<YourEnum> wrapper around the enum that you pass it
// * Declares/defines a specialization of TEnumHelper which is used to validate and convert between values/names.

// These helps generate a couple of boiler plate functions:
//  - GetNamespace() which will return the name of the Enum "EMyEnum" etc.
//  - GetAllEntries() which returns all posible entries in the enum.

// Definition macros are in MetasoundEnumRegistrationMacro.h

/** DECLARE_METASOUND_ENUM
 * @param ENUMNAME - The typename of your EnumType you want to use for Metasounds. e.g. MyEnum
 * @param DEFAULT - A fully qualified default Enum value. e.g. EMyEnum::One
 * @param API - The module API this is declared inside e.g. METASOUNDSTANDARDNODES_API
 * @param ENUMTYPEDEF - The name of the TEnum<YourType> wrapper type
 * @param TYPEINFO - The name of the TypeInfo type you want to define e.g. FMyEnumTypeInfo
 * @param READREF - The name of the Read Reference type you want to define. e.g FMyEnumReadRef
 * @param WRITEREF -The name of the Write Reference type you want to define e.g. FMyEnumWriteRef
 */
#define DECLARE_METASOUND_ENUM(ENUMNAME, DEFAULT, API, ENUMTYPEDEF, TYPEINFO, READREF, WRITEREF)\
	using ENUMTYPEDEF = Metasound::TEnum<ENUMNAME, DEFAULT>; \
	DECLARE_METASOUND_DATA_REFERENCE_TYPES(ENUMTYPEDEF, API, TYPEINFO, READREF, WRITEREF);\
	template<> struct Metasound::TEnumHelper<ENUMNAME>\
	{\
		static FName GetNamespace()\
		{\
			static const FName ThisName { TEXT(#ENUMNAME) };\
			return ThisName;\
		}\
		static API TArrayView<const Metasound::FEnumEntry> GetAllEntries();\
	};

#undef UE_API
