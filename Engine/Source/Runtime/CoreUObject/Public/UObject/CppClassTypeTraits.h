// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Serialization/StructuredArchiveFwd.h"
#include "UObject/ObjectMacros.h"

#include <type_traits>

class FArchive;
class UObject;

namespace UE::CoreUObject::Private
{
/** The UObject::Serialize overloads a class declares itself, befriended by DECLARE_CLASS2 to see non-public ones */
struct FSerializerClassTraits
{
	template<typename C> static C* ArchiveOwner(void (C::*)(FArchive&));
	template<typename C> static C* RecordOwner(void (C::*)(FStructuredArchiveRecord));

	template<typename T>
	static constexpr bool DeclaresArchiveSerialize()
	{
		if constexpr (requires { ArchiveOwner(&T::Serialize); })
		{
			return std::is_same_v<decltype(ArchiveOwner(&T::Serialize)), T*>;
		}
		else
		{
			return false;
		}
	}

	template<typename T>
	static constexpr bool DeclaresRecordSerialize()
	{
		if constexpr (requires { RecordOwner(&T::Serialize); })
		{
			return std::is_same_v<decltype(RecordOwner(&T::Serialize)), T*>;
		}
		else
		{
			return false;
		}
	}

	/** UObject declares the base functions, native interface classes are not UObjects */
	template<typename T>
	static constexpr bool HasSerializer()
	{
		return std::is_base_of_v<UObject, T> && !std::is_same_v<T, UObject> && (DeclaresArchiveSerialize<T>() || DeclaresRecordSerialize<T>());
	}

	/** Saving and loading pick either overload and only reach a class through the ones it declares, UHT generates the pair */
	template<typename T>
	static constexpr bool HasMatchedSerializers()
	{
		return !std::is_base_of_v<UObject, T> || DeclaresArchiveSerialize<T>() == DeclaresRecordSerialize<T>();
	}
};
} // namespace UE::CoreUObject::Private


/**
 * Base definition for C++ class type traits, calculated from the type.
 * A UClass only gives access to the enum traits in editor builds, through UClass::GetCppTypeInfo.
 *
 * WithNessCompatibleSerializer: this class's own Serialize implementation can be bypassed for persistence because it
 * adds no data or required save/load behavior beyond the properties of the class. A class with a Ness custom binding
 * does not need the trait, Ness checks for the binding first. Same meaning as the TStructOpsTypeTraits trait of the same
 * name. Base-class serializers are assessed separately.
 * The trait is temporary: it exists only for the ongoing conversion of classes to Ness and will be removed once that
 * work is done. Do not rely on it for anything else.
 */
template<class CPPCLASS>
struct TCppClassTypeTraitsBase
{
	enum
	{
		IsAbstract = std::is_abstract_v<CPPCLASS>,
		WithNessCompatibleSerializer = false
	};

	static_assert(UE::CoreUObject::Private::FSerializerClassTraits::HasMatchedSerializers<CPPCLASS>(),
		"A class declaring one UObject::Serialize overload has to declare the other, see DECLARE_FARCHIVE_SERIALIZER and DECLARE_FSTRUCTUREDARCHIVE_SERIALIZER");

	/** Class flags derived from the C++ type, added at registration to the flags UHT parsed */
	static constexpr EClassFlags ClassFlags = UE::CoreUObject::Private::FSerializerClassTraits::HasSerializer<CPPCLASS>() ? CLASS_HasSerializer : CLASS_None;
	static_assert((ClassFlags & ~CLASS_CppTypeTraits) == CLASS_None, "Class flags derived from the C++ type have to be listed in CLASS_CppTypeTraits");
};


/** Defines traits for specific C++ class types, specialize to override */
template<class CPPCLASS>
struct TCppClassTypeTraits : public TCppClassTypeTraitsBase<CPPCLASS>
{
};
