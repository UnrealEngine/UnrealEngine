// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Class.h"
#include "UObject/Object.h"

#if WITH_VERSE_BPVM
#include "UObject/ObjectPtr.h"
#else
#include "VerseVM/VVMClass.h"
#include "VerseVM/VVMWriteBarrier.h"
#endif

namespace Verse
{
class FNativeType;
}

template <>
struct TIsZeroConstructType<Verse::FNativeType>
{
	static constexpr bool Value = true;
};

namespace Verse
{

enum class EDefaultConstructNativeType
{
	UnsafeDoNotUse
}; // So we can construct FNativeTypes

class FNativeTypeBase
{
public:
	FNativeTypeBase() = delete;
	FNativeTypeBase(EDefaultConstructNativeType) {}

#if WITH_VERSE_BPVM
	FNativeTypeBase(UClass* InType)
		: Type(InType)
	{
	}
	bool IsTypeOf(UObject* Obj) const { return Obj->IsA(Type); }
	bool IsNullUnsafeDoNotUse() const { return !Type; }
	bool IsEqualUnsafeDoNotUse(const FNativeTypeBase& Other) const { return Type == Other.Type; }

protected:
	UClass* AsUEClassChecked() const
	{
		check(Type);
		return Type;
	}

	// Do not change, we map this to a `FClassProperty` so it must be bitwise compatible
	TObjectPtr<UClass> Type;
#else
	FNativeTypeBase(FAccessContext Context, VType& InType)
		: Type(Context, InType)
	{
	}
	bool IsTypeOf(UObject* Obj) const { return Obj->IsA(Type->StaticCast<VClass>().GetUETypeChecked<UClass>()); }
	bool IsNullUnsafeDoNotUse() const { return !Type; }
	bool IsEqualUnsafeDoNotUse(const FNativeTypeBase& Other) const { return Type == Other.Type; }

protected:
	UClass* AsUEClassChecked() const
	{
		check(Type && Type->IsA<VClass>());
		return Type->StaticCast<VClass>().GetUETypeChecked<UClass>();
	}

	// Do not change, we map this to a `FVValueProperty` so it must be bitwise compatible
	TWriteBarrier<Verse::VType> Type;
#endif
};


// Opaque wrapper around VM-specific type representation
class FNativeType : public FNativeTypeBase
{
public:
	using FNativeTypeBase::FNativeTypeBase;

	UClass* AsUEClassCheckedUnsafeDoNotUse() const { return FNativeTypeBase::AsUEClassChecked(); }
	bool IsTypeOfUnsafeDoNotUse(UObject* Obj) const { return FNativeTypeBase::IsTypeOf(Obj); }
};

template <class T, class BaseType = FNativeType>
class TNativeSubtype : public BaseType
{
public:
	TNativeSubtype() = delete;
	TNativeSubtype(EDefaultConstructNativeType)
		: BaseType(EDefaultConstructNativeType::UnsafeDoNotUse) {}
	TNativeSubtype(BaseType&& Other)
		: BaseType(MoveTemp(Other)) { CheckValid(); }
	TNativeSubtype(const BaseType& Other)
		: BaseType(Other) { CheckValid(); }
	TNativeSubtype& operator=(BaseType&& Other)
	{
		BaseType::operator=(MoveTemp(Other));
		CheckValid();
		return *this;
	}
	TNativeSubtype& operator=(const BaseType& Other)
	{
		BaseType::operator=(Other);
		CheckValid();
		return *this;
	}

	using BaseType::AsUEClassChecked;
	using BaseType::IsTypeOf;

#if WITH_VERSE_BPVM
	TNativeSubtype(UClass* InType)
		: BaseType(InType)
	{
		CheckValid();
	}
#else
	TNativeSubtype(FAccessContext Context, VType& InType)
		: BaseType(Context, InType)
	{
		CheckValid();
	}
#endif

private:
	void CheckValid() const { check(FNativeTypeBase::AsUEClassChecked()->IsChildOf(T::StaticClass())); }
};

// Support for castable types

class FNativeCastableType : public FNativeType
{
public:
	using FNativeType::FNativeType;
	using FNativeType::IsTypeOf;
};

template <class T>
using TNativeCastableSubtype = TNativeSubtype<T, FNativeCastableType>;

} // namespace Verse
