// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsTypes.h"
#include "PlainPropsBind.h"
#include "PlainPropsBuild.h"
#include "PlainPropsLoadMember.h"
#include "PlainPropsSave.h"

namespace PlainProps 
{

// TMemberSerializer helper
template<typename T>
struct TStructSerializer
{
	static constexpr EMemberKind Kind = EMemberKind::Struct;

	template<class Ids>
	TStructSerializer(TCustomInit<Ids> Init, TConstArrayView<FMemberId> Names, FDualStructSchemaId Dual = GetStructDualId<Ids, T>())
	: BindId(Dual.BindId)
	{
		Init.RegisterInnerStruct(Dual, Names);
	}

	FTypedValue SaveMember(const T& Value, const FSaveContext& Ctx) const
	{
		FMemberSchema Schema = { DefaultStructType, DefaultStructType, 0, BindId, nullptr};
		return { Schema, {.Struct = SaveItem(Value, Ctx)} };
	}

	void LoadMember(T& Dst, /* in-out */ FMemberLoader& Src) const
	{
		LoadStruct(&Dst, Src.GrabStruct());
	}

	void ConstructAndLoadMember(T& Dst, /* in-out */ FMemberLoader& Src) const
	{
		if constexpr (std::is_default_constructible_v<T>)
		{
			LoadMember(*new (&Dst) T, Src);
		}
		else
		{
			static_assert(!std::is_void_v<CustomBind<T>>, "Non-default constructible types must load via custom bindings");
			ConstructAndLoadStruct(&Dst, Src.GrabStruct());
		}
	}

	////////// TRangeSaver API //////////
	
	using BuiltItemType = FBuiltStruct*;

	FBuiltStruct* SaveItem(const T& Value, const FSaveContext& Ctx) const
	{
		return SaveStruct(&Value, BindId, Ctx);
	}

	FMemberSchema MakeMemberRangeSchema(ERangeSizeType MaxSize) const
	{
		return { FMemberType(MaxSize), DefaultStructType, 1, BindId, nullptr };
	}

	const FStructSchemaId BindId;
};

//////////////////////////////////////////////////////////////////////////

template<typename T>
inline constexpr FMemberType ReflectInnermostType()
{
	return DefaultStructType;
}

template<Arithmetic T>
inline constexpr FMemberType ReflectInnermostType()
{
	return ReflectArithmetic<T>.Pack();
}
template<Enumeration T>
inline constexpr FMemberType ReflectInnermostType()
{
	return ReflectEnum<T>.Pack();
}

// TRangeSerializer constructor helper, FMemberBindType isn't default-constructible 
union FMemberBindTypeInitializer
{
	FMemberBindTypeInitializer() : Unused() {}
	uint8_t			Unused;
	FMemberBindType Value;
};

// TMemberSerializer helper
template<typename T, typename RangeBinding>
struct TRangeSerializer
{
	static constexpr EMemberKind	Kind = EMemberKind::Range;
	static constexpr uint16			NumRanges = CountRangeBindings<RangeBinding>();
	static constexpr uint16			NumTypes = NumRanges + 1;

	FRangeBinding const* const		Bindings = nullptr;
	FOptionalSchemaId				InnermostSchema;
	FMemberBindTypeInitializer		BindTypes[NumTypes];
	FMemberType						Types[NumTypes];

	template<class Ids>
	TRangeSerializer(TCustomInit<Ids> Init, TConstArrayView<FMemberId> Names)
	: Bindings(GetRangeBindings<RangeBinding, Ids, NumRanges>().GetData())
	{
		for (uint16 Idx = 0; Idx < NumRanges; ++Idx)
		{
			ERangeSizeType MaxSize = Bindings[Idx].GetSizeType();
			Types[Idx] = FMemberType(MaxSize);
			BindTypes[Idx].Value = FMemberBindType(MaxSize);
		}

		using InnermostType = typename TInnermostType<RangeBinding, NumRanges>::Type;
		Types[NumRanges] = ReflectInnermostType<InnermostType>();
		BindTypes[NumRanges].Value = BindInnermostType<InnermostType, Ids>(/* out */ InnermostSchema);
		

		if constexpr (!LeafType<InnermostType>)
		{			
			FDualStructSchemaId Id = {static_cast<FStructSchemaId>(InnermostSchema.Get()), GetStructDeclId<Ids, InnermostType>()};
			Init.RegisterInnerStruct(Id, Names);
		}
	}

	void LoadMember(T& Dst, /* in-out */ FMemberLoader& Src) const
	{
		LoadRange(&Dst, Src.GrabRange(), MakeArrayView(Bindings, NumRanges));
	}

	FTypedValue	SaveMember(const T& Value, const FSaveContext& Ctx) const
	{
		return { MakeMemberSchema(), {.Range = SaveItem(Value, Ctx)} };
	}
		
	FMemberSchema MakeMemberSchema() const
	{
		return { Types[0], Types[1], NumRanges, InnermostSchema, NumRanges > 1 ? Types + 1 : nullptr };
	}

	////////// TRangeSaver API //////////

	using BuiltItemType = FBuiltRange*;

	FMemberSchema MakeMemberRangeSchema(ERangeSizeType MaxSize) const
	{
		return { FMemberType(MaxSize), Types[0], NumTypes, InnermostSchema, Types };
	}

	FBuiltRange* SaveItem(const T& Item, const FSaveContext& Ctx) const
	{
		if constexpr (std::is_base_of_v<ILeafRangeBinding, RangeBinding>)
		{
			static_assert(NumRanges == 1);
			return SaveLeafRange(&Item, Bindings[0].AsLeafBinding(), Types[1].AsLeaf(), Ctx);
		}
		else
		{
			FRangeMemberBinding MemberBinding = { &BindTypes[1].Value, Bindings, NumRanges, InnermostSchema, /* offset */ 0 };
			return SaveRange(&Item, MemberBinding, Ctx);
		}
	}
};

//////////////////////////////////////////////////////////////////////////

// TMemberSerializer helper
template<typename T>
struct TLeafSerializer
{
	void LoadMember(T& Dst, /* in-out */ FMemberLoader& Src) const
	{
		Dst = Src.GrabLeaf().As<T>();
	}

	void ConstructAndLoadMember(T& Dst, /* in-out */ FMemberLoader& Src) const
	{
		LoadMember(Dst, Src);
	}

	static FTypedValue SaveLeaf(FMemberType Type, FOptionalSchemaId Id, T Value)
	{
		return { {Type, Type, 0, Id, nullptr}, {.Leaf = ValueCast(Value)} };
	}

	////////// TRangeSaver API //////////
	
	using BuiltItemType = T;

	static T SaveItem(T Value, const FSaveContext&) { return Value;}
};

// TMemberSerializer helper
template<Arithmetic T>
struct TArithmeticSerializer : TLeafSerializer<T>
{
	static constexpr FMemberType MemberType = ReflectArithmetic<T>.Pack();

	template<class Ids>
	TArithmeticSerializer(TCustomInit<Ids>, TConstArrayView<FMemberId>)
	{}

	static FTypedValue SaveMember(T Value, const FSaveContext&)
	{
		return SaveLeaf(MemberType, NoId, Value);
	}

	////////// TRangeSaver API //////////

	FMemberSchema MakeMemberRangeSchema(ERangeSizeType MaxSize) const
	{
		return { FMemberType(MaxSize), MemberType, 1, NoId, nullptr };
	}
};

// TMemberSerializer helper
template<Enumeration T>
struct TEnumSerializer : TLeafSerializer<T>
{
	static constexpr FMemberType MemberType = ReflectEnum<T>.Pack();
	
	const FEnumSchemaId Id;

	template<class Ids>
	TEnumSerializer(TCustomInit<Ids>, TConstArrayView<FMemberId>)
	: Id(GetEnumId<Ids, T>())
	{}

	FTypedValue SaveMember(T Value, const FSaveContext& Ctx) const
	{
		return SaveLeaf(MemberType, Id, Value);
	}

	////////// TRangeSaver API //////////

	FMemberSchema MakeMemberRangeSchema(ERangeSizeType MaxSize) const
	{
		return { FMemberType(MaxSize), MemberType, 1, Id, nullptr };
	}
};

//////////////////////////////////////////////////////////////////////////

template<typename T>
struct TSelectSerializer
{
	using CustomBinding = CustomBind<T>;
	using RangeBinding = RangeBind<T>;
	static constexpr bool bRange = std::is_void_v<CustomBinding> && !std::is_void_v<RangeBinding>;
	using Type = std::conditional_t<bRange, TRangeSerializer<T, RangeBinding>, TStructSerializer<T>>;
};

template<Arithmetic T>
struct TSelectSerializer<T>
{
	using Type = TArithmeticSerializer<T>;
};

template<Enumeration T>
struct TSelectSerializer<T>
{
	using Type = TEnumSerializer<T>;
};

// Helps templated custom bindings save generic members
template<typename T>
using TMemberSerializer = typename TSelectSerializer<T>::Type;

//////////////////////////////////////////////////////////////////////////

// Helps hide FBuiltRange internals
class FRangeSaverBase
{
public:
	PLAINPROPS_API FRangeSaverBase(FScratchAllocator& Scratch, uint64 Num, SIZE_T ItemSize);

protected:
	template<typename BuiltItemType>
	inline void AddBuiltItem(BuiltItemType Item)
	{
#if DO_CHECK
		check(It < End);
#endif
		reinterpret_cast<BuiltItemType&>(*It) = Item;
		It += sizeof(Item);
	}

	[[nodiscard]] FTypedRange Finalize(FMemberSchema RangeSchema)
	{
#if DO_CHECK
		check(It == End);
#endif
		return { RangeSchema, Range };
	}

	FBuiltRange*				Range;
	uint8*						It;
#if DO_CHECK
	const uint8*				End;
#endif
};

// Saves a range of T without a range binding
template<typename T>
class TRangeSaver : public FRangeSaverBase
{
public:
	using FMemberSerializer = TMemberSerializer<T>;
	using BuiltItemType = typename FMemberSerializer::BuiltItemType;
	static constexpr SIZE_T ItemSize = sizeof(BuiltItemType);

	TRangeSaver(const FSaveContext& InCtx, uint64 Num, const FMemberSerializer& InSchema)
	: FRangeSaverBase(InCtx.Scratch, Num, sizeof(BuiltItemType))
	, Schema(InSchema)
	, Ctx(InCtx)
	{}

	void AddItem(const T& Item)
	{
		FRangeSaverBase::AddBuiltItem(Schema.SaveItem(Item, Ctx));
	}

	[[nodiscard]] FTypedRange Finalize(ERangeSizeType MaxSize)
	{
		return FRangeSaverBase::Finalize(Schema.MakeMemberRangeSchema(MaxSize));
	}

private:	
	const FMemberSerializer&	Schema;
	const FSaveContext&			Ctx;
};

template<Arithmetic LeafType>
class TLeafRangeSaver : public FRangeSaverBase
{
public:
	TLeafRangeSaver(FScratchAllocator& Scratch, uint64 Num) : FRangeSaverBase(Scratch, Num, sizeof(LeafType)) {}
	inline void AddItem(LeafType Item) {FRangeSaverBase::AddBuiltItem(Item); }
	using FRangeSaverBase::Finalize;
};

class FNestedRangeSaver : public FRangeSaverBase
{
public:
	FNestedRangeSaver(FScratchAllocator& Scratch, uint64 Num) : FRangeSaverBase(Scratch, Num, sizeof(FBuiltRange*)) {}
	inline void AddItem(const FBuiltRange* Item) {	FRangeSaverBase::AddBuiltItem(Item); }
	using FRangeSaverBase::Finalize;
};

class FStructRangeSaver : public FRangeSaverBase
{
public:
	FStructRangeSaver(FScratchAllocator& Scratch, uint64 Num) : FRangeSaverBase(Scratch, Num, sizeof(FBuiltStruct*)) {}
	inline void AddItem(const FBuiltStruct* Item) {	FRangeSaverBase::AddBuiltItem(Item); }
	using FRangeSaverBase::Finalize;
};

} // namespace PlainProps