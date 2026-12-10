// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessDeclare.h"
#include "NessDeepMemberType.h"
#include "NessReflectLeaf.h"
#include "NessTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Memory/MemoryView.h"
#include "Templates/UniquePtr.h"

#define UE_API NESSCORE_API

namespace Ness
{

struct FBuiltMember;
struct FBuiltStruct;
struct FBuiltRange;
struct FUnpackedLeafType;

//////////////////////////////////////////////////////////////////////////

/// Single-threaded scratch allocator for intermediate built representation
class FScratchAllocator
{
	struct FPage
	{
		FPage*			PrevPage;
		uint8			Data[0];
	};

	static constexpr uint32 PageSize = 65536;
	static constexpr uint32 DataSize = PageSize - offsetof(FPage, Data);
	
	uint8*					Cursor = nullptr;
	uint8*					PageEnd = nullptr;
	FPage*					LastPage = nullptr;

	UE_API uint8* AllocateInNewPage(SIZE_T Size, uint32 Alignment);

public:
	UE_NONCOPYABLE(FScratchAllocator);
	FScratchAllocator() = default;
	~FScratchAllocator() { Reset(); }

	inline void* Allocate(SIZE_T Size, uint32 Alignment)
	{
		Size = Align(Size, Alignment);
		uint8* Out = Align(Cursor, Alignment);
		if (Out + Size <= PageEnd)
		{
			Cursor = Out + Size;
			return Out;
		}

		return AllocateInNewPage(Size, Alignment);
	}

	inline void* AllocateZeroed(SIZE_T Size, uint32 Alignment)
	{
		void* Out = Allocate(Size, Alignment);
		FMemory::Memzero(Out, Size);
		return Out;
	}

	template<typename T>
	inline T* AllocateUninitialized(uint64 Num)
	{
		return static_cast<T*>(Allocate(Num * sizeof(T), alignof(T)));
	}

	// todo: rename CreateItems / CloneItems

	template<typename T, typename... Ts>
	inline T* AllocateArray(uint64 Num, Ts... ConstructorParams)
	{
		T* Out = AllocateUninitialized<T>(Num);
		for (uint64 Idx = 0; Idx < Num; ++Idx)
		{
			new (Out + Idx) T(ConstructorParams...);
		}
		return Out;
	}
	
	template<typename T>
	inline T* CloneArray(uint64 Num, const T* In)
	{
		T* Out = AllocateUninitialized<T>(Num);
		for (uint64 Idx = 0; Idx < Num; ++Idx)
		{
			new (Out + Idx) T(In[Idx]);
		}
		return Out;
	}

	UE_API void Reset();
};

//////////////////////////////////////////////////////////////////////////

template<Arithmetic T>
inline T Normalize(T Value)					{ return Value; }
inline float Normalize(float Value)			{ return Value; } // todo
inline double Normalize(double Value)		{ return Value; } // todo

//////////////////////////////////////////////////////////////////////////

inline uint64 ValueCast(bool Value)			{ return static_cast<uint64>(Value); }
inline uint64 ValueCast(int8 Value)			{ return static_cast<uint8>(Value); }
inline uint64 ValueCast(int16 Value)		{ return static_cast<uint16>(Value); }
inline uint64 ValueCast(int32 Value)		{ return static_cast<uint32>(Value); }
inline uint64 ValueCast(int64 Value)		{ return static_cast<uint64>(Value); }
inline uint64 ValueCast(uint8 Value)		{ return Value; }
inline uint64 ValueCast(uint16 Value)		{ return Value; }
inline uint64 ValueCast(uint32 Value)		{ return Value; }
inline uint64 ValueCast(uint64 Value)		{ return Value; }
UE_API uint64 ValueCast(float Value);
UE_API uint64 ValueCast(double Value);
inline uint64 ValueCast(char Value)			{ return static_cast<uint8>(Value); }
inline uint64 ValueCast(char8_t Value)		{ return static_cast<uint8>(Value); }
inline uint64 ValueCast(char16_t Value)		{ return static_cast<uint16>(Value); }
inline uint64 ValueCast(char32_t Value)		{ return static_cast<uint32>(Value); }

template<Enumeration E>
inline uint64 ValueCast(E Value)			{ return ValueCast(static_cast<__underlying_type(E)>(Value)); }

template<EnumProxy T>
inline uint64 ValueCast(T Value)			{ return ValueCast(static_cast<typename TEnumProxy<T>::Enum>(Value)); }

//////////////////////////////////////////////////////////////////////////

struct FTypedRange
{
	FDeepMemberType DeepType;
	FBuiltRange* Values = nullptr;
};

//////////////////////////////////////////////////////////////////////////

[[nodiscard]] UE_API FBuiltRange* CloneLeaves(FScratchAllocator& Scratch, uint64 Num, const void* Data, SIZE_T LeafSize);

template<Arithmetic T>
[[nodiscard]] FTypedRange BuildLeafRange(FScratchAllocator& Scratch, ESizeType SizeType, const T* Values, uint64 Num)
{
	// todo: detect invalid floats
	return { MakeLeafRangeType<T>(SizeType), CloneLeaves(Scratch, Num, Values, sizeof(T)) };
}

template<Arithmetic T, typename SizeType>
[[nodiscard]] FTypedRange BuildLeafRange(FScratchAllocator& Scratch, const T* Values, SizeType Num)
{
	return BuildLeafRange(Scratch, RangeSizeOf(SizeType{}), Values, Num);
}

template<Arithmetic T>
[[nodiscard]] FTypedRange BuildLeafRange(FScratchAllocator& Scratch, ESizeType SizeType, TConstArrayView<T> Values)
{
	return BuildLeafRange(Scratch, SizeType, Values.GetData(), Values.Num());
}

template<Arithmetic T, typename SizeType>
[[nodiscard]] FTypedRange BuildLeafRange(FScratchAllocator& Scratch, TConstArrayView<T, SizeType> Values)
{
	return BuildLeafRange(Scratch, RangeSizeOf(SizeType{}), Values.GetData(), Values.Num());
}

template<UnsignedIntegral T, typename SizeType>
[[nodiscard]] FTypedRange BuildHexRange(FScratchAllocator& Scratch, TConstArrayView<T, SizeType> Values)
{
	return { MakeHexRangeType<T>(RangeSizeOf(SizeType{})), CloneLeaves(Scratch, Values.Num(), Values.GetData(), sizeof(T)) };
}

template<UnsignedIntegral T>
[[nodiscard]] FTypedRange BuildHexRange(FScratchAllocator& Scratch, ESizeType SizeType, TConstArrayView<T> Values)
{
	return { MakeHexRangeType<T>(SizeType), CloneLeaves(Scratch, Values.Num(), Values.GetData(), sizeof(T)) };
}

template<EnumLeaf T, typename SizeType>
[[nodiscard]] FTypedRange BuildEnumRange(FScratchAllocator& Scratch, FEnumId Enum, TConstArrayView<T, SizeType> Values)
{
	return { MakeEnumRangeType<T, SizeType>(Enum), CloneLeaves(Scratch, Values.Num(), Values.GetData(), sizeof(T)) };
}

template<UnsignedIntegral T>
[[nodiscard]] FTypedRange BuildEnumRange(FScratchAllocator& Scratch, FEnumId Enum, ESizeType SizeType, TConstArrayView<T> Values)
{
	return { MakeEnumRangeType<T>(Enum, SizeType), CloneLeaves(Scratch, Values.Num(), Values.GetData(), sizeof(T)) };
}

[[nodiscard]] inline FTypedRange MakeStructRange(FStructId Id, ESizeType SizeType, FBuiltRange* Values )
{
	return { MakeStructRangeType(SizeType, Id), Values };
}

//////////////////////////////////////////////////////////////////////////

union FBuiltValue
{
	uint64			Leaf;
	FBuiltStruct*	Struct;
	FBuiltRange*	Range;
};

struct FTypedValue
{
	FDeepMemberType	DeepType;
	FBuiltValue			Value;
};

struct FBuiltMember
{
	FBuiltMember(FMemberId InName, FTypedValue In) : FBuiltMember(InName, In.DeepType, In.Value) {}
	FBuiltMember(FOptionalMemberId N, FDeepMemberType S, FBuiltValue V) : Name(N), DeepType(MoveTemp(S)), Value(V) {}
	UE_API FBuiltMember(FMemberId Name, FUnpackedLeafType Leaf, FOptionalEnumId Id, uint64 Value);
	UE_API FBuiltMember(FMemberId Name, FTypedRange Range);
	UE_API FBuiltMember(FMemberId Name, FStructId Id, FBuiltStruct* Value);
	UE_API static FBuiltMember MakeSuper(FStructId Id, FBuiltStruct* Value);

	FOptionalMemberId		Name;
	FDeepMemberType		DeepType;
	FBuiltValue				Value;
};

//////////////////////////////////////////////////////////////////////////

// Builds an ordered list of properties to be saved
class FMemberBuilder
{
public:
	template<Arithmetic T>
	void Add(FMemberId Name, T Value)
	{
		AddLeaf(Name, ReflectArithmetic<T>, NoId, ValueCast(Value));
	}

	template<EnumLeaf T>
	void AddEnum(FMemberId Name, FEnumId Id, T Value)
	{
		AddLeaf(Name, ReflectEnum<T>, ToOptional(Id), ValueCast(Value));
	}
	
	template<UnsignedIntegral T>
	void AddEnum(FMemberId Name, FEnumId Id, T Value)
	{
		AddLeaf(Name, {ELeafType::Enum, ReflectArithmetic<T>.Width}, ToOptional(Id), Value);
	}
	
	template<UnsignedIntegral T>
	void AddHex(FMemberId Name, T Value)
	{
		AddLeaf(Name, {ELeafType::Hex, ReflectArithmetic<T>.Width}, NoId, Value);
	}

	void AddLeaf(FMemberId Name, FUnpackedLeafType Leaf, FOptionalEnumId Enum, uint64 Value)	{ Members.Emplace(Name, Leaf, Enum, Value); }
	void AddRange(FMemberId Name, FTypedRange Range)											{ Members.Emplace(Name, Range); }
	// Add already built nested struct, must not be null
	void AddStruct(FMemberId Name, FStructId Id, FBuiltStruct* Struct)							{ check(Struct); Members.Emplace(Name, Id, Struct); }
	void Add(FMemberId Name, FTypedValue TypedValue)											{ Members.Emplace(Name, TypedValue); }

	// Add already built super struct, must not be null and must be the first member added
	UE_API void AddSuperStruct(FStructId SuperSchema, FBuiltStruct* SuperStruct);
	
	// Build members into a single nested super struct member, no-op if no non-super members has been added
	UE_API void BuildSuperStruct(FScratchAllocator&	Scratch, const FStructDeclaration& Super, const FDebugIds& Debug);

	[[nodiscard]] UE_API FBuiltStruct* BuildAndReset(FScratchAllocator& Scratch, const FStructDeclaration& Declared, const FDebugIds& Debug);

	bool IsEmpty() const { return Members.IsEmpty(); }

private:
	using FBuiltMemberArray = TArray<FBuiltMember, TInlineAllocator<16>>;
	
	FBuiltMemberArray		Members;
	
	//template<typename T>
	//void NormalizeLeafRange(T*, uint64) {}
	//UE_API void NormalizeLeafRange(float*, uint64 Num);
	//UE_API void NormalizeLeafRange(double*, uint64 Num);
};

// Rough API draft
struct FDenseMemberBuilder
{
	FScratchAllocator& Scratch;
	const FDebugIds& Debug;

	template<typename T, typename... Ts>
	[[nodiscard]] FBuiltStruct* BuildHomogeneous(const FStructDeclaration& Declaration, T Head, Ts... Tail) const
	{
		// Todo: Handle enums, ranges and structs
		FBuiltValue Values[] = { {.Leaf = ValueCast(Head)}, {.Leaf = (ValueCast(Tail))}...  };
		return BuildHomo(Declaration, FMemberType(ReflectArithmetic<T>.Pack()), Values);
	}

private:
	[[nodiscard]] UE_API FBuiltStruct* BuildHomo(const FStructDeclaration& Declaration, FMemberType Leaf, TConstArrayView<FBuiltValue> Values) const;
};

// Helper class for building struct ranges
class FStructRangeBuilder
{
public:
	FStructRangeBuilder(uint64 Num, ESizeType InSizeType)
	: SizeType(InSizeType)
	{
		Structs.SetNum(Num);
	}

	template<typename IntType>
	explicit FStructRangeBuilder(IntType Num)
	: FStructRangeBuilder(static_cast<uint64>(Num), RangeSizeOf(Num))
	{}
	 
	FMemberBuilder& operator[](uint64 Idx) { return Structs[Idx]; }

	FTypedRange BuildAndReset(FScratchAllocator& Scratch, const FStructDeclaration& Declared, const FDebugIds& Debug);

private:
	TArray64<FMemberBuilder> Structs; 
	ESizeType SizeType;
};


// Helper class for building nested ranges
class FNestedRangeBuilder
{
public:
	FNestedRangeBuilder(FDeepMemberType InMember, int64 InitialReserve)
	: Member(InMember)
	{
		Ranges.Reserve(InitialReserve);
	}

	~FNestedRangeBuilder();

	void Add(FTypedRange Range)
	{
		check(Range.Values == nullptr || Range.DeepType == Member);
		Ranges.Add(Range.Values);
	}

	[[nodiscard]] FTypedRange BuildAndReset(FScratchAllocator& Scratch, ESizeType SizeType);

private:
	TArray64<FBuiltRange*> Ranges; 
	FDeepMemberType Member;
};

} // namespace Ness


inline void* operator new(std::size_t Size, Ness::FScratchAllocator& Scratch)
{
	return Scratch.Allocate(Size, MIN_ALIGNMENT);
}

inline void* operator new(std::size_t Size, std::align_val_t Align, Ness::FScratchAllocator& Scratch)
{
	return Scratch.Allocate(Size, static_cast<uint32>(Align));
}

#undef UE_API
