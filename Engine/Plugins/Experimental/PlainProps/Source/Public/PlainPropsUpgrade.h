// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsTypes.h"
#include "PlainPropsLooseTypes.h"
#include "Containers/BitArray.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"


namespace PlainProps
{
struct FBuiltStruct;
class FCustomBindings;
class FIdIndexerBase;
class FLiteralIndexerBase;
class FSchemaBatchId;
struct FSchemaBatch;
class FSchemaBindings;
class FScratchAllocator;
struct FStructDeclaration;
struct FStructView;
struct FUpgradeBindings;
class FWriter;
struct IDeclarations;

namespace Upgrade
{
class FChronicler;
class FContext;	
class FEnumChronicler;
struct FHistory;
class FIn;
class FInEnum;
class FInEnumerator;
class FInEnumFlags;
class FInStruct;
struct IOps;
class FOut;
class FOutEnum;
class FOutEnumerator;
class FOutEnumFlags;
struct FOutParameter;
class FOutStruct;
class FUpgrades;
template<uint32 N> class TOuts;

using FIns = TConstArrayView<FIn>;
using FOuts = TArrayView<FOut>;
using Op = void (*)(FIns, FOuts, FContext); 
using AddOps = void (*)(IOps& Out); 

////////////////////////////////////////////////////////////////////////////////////////////////

// Mechanism for compiling out old upgrade code and literals
template<Enumeration ReleaseEnum> 
inline constexpr ReleaseEnum OldestRelevant = {};

template<auto Release> 
inline constexpr bool Relevant = Release >= OldestRelevant<decltype(Release)>;

////////////////////////////////////////////////////////////////////////////////////////////////

enum class EAccess : uint8 { WholeValue, AllMembers, SomeMembers }; // todo: could allow leaving taken members too. could have another flag to leave old member

struct FInnermostHandle
{
	FOptionalInnerId	Id;
	uint16				Version;
	uint8				Slice;
	EAccess				Access;
};

struct FParameter
{
	const char*			Name;
	uint32				NameLen;
	uint8				NumRanges;
	bool				bOptional;
	FInnermostType		InnermostType;
	FInnermostHandle	InnermostHandle;

	FParameter operator~() const { return {Name, NameLen, NumRanges, true, InnermostType, InnermostHandle}; }
};

template<Arithmetic T>
constexpr FParameter MakeParam(const char* Name, std::size_t Len)
{
	return { Name, static_cast<uint32>(Len), 0, false, ReflectInnermost<T>, {} };
}

////////////////////////////////////////////////////////////////////////////////////////////////

constexpr FParameter operator ""_B1(const char* Name, std::size_t Len)	{ return MakeParam<bool>(Name, Len); }
constexpr FParameter operator ""_S32(const char* Name, std::size_t Len)	{ return MakeParam<int32>(Name, Len); }
constexpr FParameter operator ""_U32(const char* Name, std::size_t Len)	{ return MakeParam<uint32>(Name, Len); }
constexpr FParameter operator ""_U64(const char* Name, std::size_t Len)	{ return MakeParam<uint64>(Name, Len); }
constexpr FParameter operator ""_F32(const char* Name, std::size_t Len)	{ return MakeParam<float>(Name, Len); }
constexpr FParameter operator ""_F64(const char* Name, std::size_t Len)	{ return MakeParam<double>(Name, Len); }

////////////////////////////////////////////////////////////////////////////////////////////////

struct FMemberLiteral
{
	const char*			Str;
	std::size_t			Len;

	inline constexpr FParameter MakeParam(uint8 NumRanges, FInnermostType InnermostType, FInnermostHandle InnermostHandle) const
	{
		return { Str, static_cast<uint32>(Len), NumRanges, false, InnermostType, InnermostHandle };
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

struct FEnumeratorNames
{
	FEnumId			Id;
	uint8			Slice;
};

struct FEnumFlagNames
{
	FEnumId			Id;
	uint8			Slice;
};

struct FEnumLiteral : FMemberLiteral
{
	inline FParameter operator()(FEnumId Id) const
	{
		return MakeParam(0, InnermostFlatEnum, {FInnerId(Id), 0, 0, EAccess::WholeValue});
	}

	inline FParameter operator()(FEnumeratorNames Enumerators, EAccess Access = EAccess::AllMembers) const
	{
		return MakeParam(0, InnermostFlatEnum, {FInnerId(Enumerators.Id), 0, Enumerators.Slice, Access});
	}

	inline FParameter operator()(FEnumFlagNames Flags, EAccess Access = EAccess::AllMembers) const
	{
		return MakeParam(0, InnermostFlagEnum, {FInnerId(Flags.Id), 0, Flags.Slice, Access});
	}
};
inline constexpr FEnumLiteral operator ""_Enum(const char* Name, std::size_t Len)		{ return { {Name, Len} }; }

////////////////////////////////////////////////////////////////////////////////////////////////

struct FStructMemberNames
{
	FStructId		Id;
	uint8			Slice;
};

struct FStructLiteral : FMemberLiteral
{
	inline FParameter operator()(FStructId Id, uint16 Version = 0) const
	{
		return MakeParam(0, InnermostStaticStruct, {FInnerId(Id), Version, 0, EAccess::WholeValue});
	}

	inline FParameter operator()(FStructMemberNames Members, uint16 Version = 0, EAccess Access = EAccess::AllMembers) const
	{
		return MakeParam(0, InnermostStaticStruct, {FInnerId(Members.Id), Version, Members.Slice, Access});
	}
};
inline constexpr FStructLiteral operator ""_Struct(const char* Name, std::size_t Len)	{ return { Name, Len }; }
inline constexpr FParameter operator ""_AnyStruct(const char* Name, std::size_t Len)	{ return { Name, static_cast<uint32>(Len), 0, false, InnermostDynamicStruct, {} }; }

////////////////////////////////////////////////////////////////////////////////////////////////

struct FRangeLiteral : FMemberLiteral
{
	uint8				NumRanges;

	template<Arithmetic T>
	inline FParameter Of() const
	{
		return Make(ReflectInnermost<T>);
	}

	inline FParameter Of(FEnumId Id) const
	{
		return MakeParam(NumRanges, InnermostFlatEnum, {FInnerId(Id), 0, 0, EAccess::WholeValue});
	}

	inline FParameter Of(FEnumFlagNames Flags, EAccess Access = EAccess::AllMembers) const
	{
		return MakeParam(NumRanges, InnermostFlagEnum, {FInnerId(Flags.Id), 0, Flags.Slice, Access});
	}

	inline FParameter Of(FStructId Id, uint16 Version = 0) const
	{
		return MakeParam(NumRanges, InnermostStaticStruct, {FInnerId(Id), Version, 0, EAccess::WholeValue});
	}

	inline FParameter Of(FStructMemberNames Members, uint16 Version = 0, EAccess Access = EAccess::AllMembers) const
	{
		return MakeParam(NumRanges, InnermostStaticStruct, {FInnerId(Members.Id), Version, Members.Slice, Access});
	}

	inline FParameter OfAny() const
	{
		return MakeParam(NumRanges, InnermostDynamicStruct, {NoId, 0, 0, EAccess::WholeValue});
	}

	inline FRangeLiteral Nest(uint8 NumNested = 1) const
	{
		check(NumRanges == 1);
		check(NumNested > 0 && NumNested < MaxRangeNesting);
		return { {Str, Len}, static_cast<uint8>(NumRanges + NumNested) };
	}
};
consteval FRangeLiteral operator ""_Range(const char* Name, std::size_t Len) { return { {Name, Len}, 1 }; }

////////////////////////////////////////////////////////////////////////////////////////////////

// Used to access inner struct members
template<uint32 N>
class TIns
{
public:
	TIns(const FIn* InIns) : Ins(InIns) { static_assert(N > 1); }
	const FIn& operator[](uint32 Idx) const;
private:
	const FIn* Ins;
};

class FIn : protected FLooseMember
{
public:
	using FLooseMember::FLooseMember;
	using FLooseMember::operator bool;

	bool							Bool() const { return As<bool>(); }
	int32							S32() const { return As<int32>(); }
	uint32							U32() const { return As<uint32>(); }
	uint64							U64() const { return As<uint64>(); }
	float							F32() const { return As<float>(); }
	PLAINPROPS_API FInEnum			Enum() const; 
	PLAINPROPS_API FInEnumerator	Enumerator() const;
	PLAINPROPS_API FInEnumFlags		EnumFlags() const;
	PLAINPROPS_API FInStruct		Struct() const;


	TOptional<bool>					OptBool() const { return AsOpt<bool>(); }
	TOptional<int32>				OptS32() const { return AsOpt<int32>(); }
	TOptional<uint32>				OptU32() const { return AsOpt<uint32>(); }
	TOptional<uint64>				OptU64() const { return AsOpt<uint64>(); }
	TOptional<float>				OptF32() const { return AsOpt<float>(); }
	PLAINPROPS_API FInStruct		OptStruct() const;

	template<uint32 N> TIns<N>		StructMembers() const { return TIns<N>(AsStructMembers(N)); }

private:	
	template<Arithmetic T>
	T								As() const
	{
		check(Type.Compare(ReflectLoose<T>));
		check(Value);
		return ArithmeticCast<T>(Value.Data.Arithmetic);
	}

	template<Arithmetic T>
	TOptional<T>					AsOpt() const
	{
		check(Type.Compare(ReflectLoose<T>));
		check(IsOptional());
		return Value ? TOptional<T>(ArithmeticCast<T>(Value.Data.Arithmetic)) : NullOpt;
	}

	PLAINPROPS_API const FIn*		AsStructMembers(uint32 N) const;
};

template<uint32 N>
const FIn& TIns<N>::operator[](uint32 Idx) const
{
	check(Idx < N);
	return Ins[Idx];
}

// Opaque struct value, assignable to a type-matching FOutStruct
class FInStruct : protected FIn
{
	friend FIn; friend FOutStruct;
};

// Opaque enum value, assignable to a type-matching FOutEnum
class FInEnum : protected FIn
{
	friend FIn; friend FOutEnum;
};

// Enum value represented as enumerator index in NameEnumerators() order
// * Conceptually a string
// * Not assignable to FOutEnumerator, which might use different NameEnumerators() indices
// * Not convertible to FInEnum nor assignable to FOutEnum either
class FInEnumerator
{
	friend FIn;
	uint8 Index;
public:
	explicit FInEnumerator(uint8 Idx) : Index(Idx) {}

	uint8			GetIndex() const { return Index;}
};

// Bitset of enumerator indices in NameEnumFlags() order
// * Conceptually a string set
// * Not assignable to FOutEnumerator, which might use different NameEnumerators() indices
class FInEnumFlags
{
	uint64 Indices;
public:
	explicit FInEnumFlags(uint64 IndexFlags) : Indices(IndexFlags) {}
	uint64			GetIndices() const;
	bool			IsSet(uint8 Index) const;
};

////////////////////////////////////////////////////////////////////////////////////////////////

template <Arithmetic T>
class TOut
{
	FLooseValue& Out;
public:
	TOut(FLooseType Type, FLooseValue& Value UE_LIFETIMEBOUND)
	: Out(Value)
	{
		check(Type.Compare(ReflectLoose<T>));
	}

	void operator=(T In)
	{
		Out.Meta.IsSet = 1;
		Out.Data.Arithmetic = ValueCast(In);
	}

	void operator=(TOptional<T> In)
	{
		Out.Meta.IsSet = !!In;
		Out.Data.Arithmetic =  ValueCast(In.Get(T{}));
	}
};

// TOutRange<Arithmetic> helper
template <Arithmetic T>
class TNormalizer
{
	T& Out;
public:
	TNormalizer(T& O) : Out(O) {}
	void operator=(T In) { Out = Normalize(In);	}
};

template <Arithmetic T>
class TOutRange
{
	TArrayView64<T> Out;
public:
	TOutRange(uint64 Num, T* Data) : Out(Data, Num) {}
	TNormalizer<T>&	operator[](int64 Idx) { return Out[Idx]; }
};

// TOutRange<bool> helper
class FBitSetter
{
	uint8&				Out;
	const uint8			Mask;
public:
	FBitSetter(uint8& Byte, uint8 Idx) : Out(Byte), Mask(uint8(1) << Idx) {}

	void operator=(bool bValue)
	{
		if (bValue)
		{
			Out |= Mask;
		}
		else
		{
			Out &= ~Mask;
		}	
	}
};

template<>
class TOutRange<bool>
{
	const uint64					Num;
	uint8*							Out;
public:
	TOutRange(uint64 N, uint8* Bits) : Num(N), Out(Bits) {}
	FBitSetter operator[](uint64 Idx) { check(Idx < Num); return FBitSetter(Out[Idx/8], Idx%8); }
};

class FOutStructs
{
	const FDeclId					Id;
	const uint16					Version;
	TArrayView<FLooseValue>			Out;
public:
	FOutStructs(FDeclId I, uint16 V, TArrayView<FLooseValue> O) : Id(I), Version(V), Out(O) {}
};

class FOutRange
{
public:
	FOutRange(FLooseType T, uint64 N, void* D) : Type(T), Num(N), Data(D) {}
	
	TOutRange<int32>				S32s() { return Of<int32>(); }
	TOutRange<uint32>				U32s() { return Of<uint32>(); }
	TOutRange<uint64>				U64s() { return Of<uint64>(); }
	TOutRange<float>				F32s() { return Of<float>(); }
	FOutStructs						Structs();// { check(Type.IsStruct()); return Items; }
	FOutStructs						DynamicStructs(FDeclId Id, uint16 Version);// { check(Type.IsStruct() && Type.InnermostType.) }

private:
	const FLooseType				Type;
	uint64							Num;
	void*							Data;

	template<Arithmetic T>
	TOutRange<T>					Of()
	{
		check(Type.Compare(ReflectLoose<T>));
		return TOutRange<T>(Num, static_cast<T*>(Data));
	}
};

class FOut : protected FLooseMember
{
public:
	FOut(FOut&&) = default;
	FOut(const FOut&) = delete;
	FOut(FOutParameter Parameter);
	FOut(FOutParameter Parameter, FOut* StructMembers);
	FOut& operator=(FOut&&) = default;
	FOut& operator=(const FOut&) = delete;

	TOut<int32>						S32()		{ return { Type, Value }; }
	TOut<uint32>					U32()		{ return { Type, Value }; }
	TOut<uint64>					U64()		{ return { Type, Value }; }
	TOut<float>						F32()		{ return { Type, Value }; }
	
	PLAINPROPS_API FOutEnum&		Enum();
	PLAINPROPS_API FOutEnumerator&	Enumerator();
	PLAINPROPS_API FOutEnumFlags&	EnumFlags();
	PLAINPROPS_API FOutStruct&		Struct();
	template<uint32 N> TOuts<N>		StructMembers() { return AsStructMembers(N); }

	PLAINPROPS_API FOutRange		NewRange(uint64 Num); // Allocate zeroed range (note: copy Num down for e.g. range of struct members)

private:
	PLAINPROPS_API FOut*			AsStructMembers(uint32 N);

	friend const FLooseMember&		ReadOutput(const FOut& Out);
	friend TArrayView<FLooseMember>	EditOutputs(TArrayView<FOut> Outs);
};

class FOutEnumFlag
{
	FLooseValue& Out;
	const uint64 Mask;
public:
	FOutEnumFlag(FLooseValue& O, uint32 Idx) : Out(O), Mask(uint64(1) << Idx) { check(Idx < Out.Meta.Num); }
	PLAINPROPS_API void operator=(bool bValue);
	PLAINPROPS_API void operator=(TOptional<bool> bValue);
};

class FOutEnumFlags : protected FOut
{
public:
	FOutEnumFlag operator[](uint32 Idx) { return FOutEnumFlag(/* out */ Value, Idx); }
};

class FOutEnum : protected FOut
{
public:
	PLAINPROPS_API void operator=(FInEnum In);
};

class FOutStruct : protected FOut
{
public:
	PLAINPROPS_API void operator=(FInStruct In);
};

template<uint32 N>
class TOuts
{
public:
	TOuts(FOut* InOuts) : Outs(InOuts) {}
	FOut& operator[](uint32 Idx) const { check(Idx < N); return Outs[Idx]; }
private:
	FOut* const Outs;
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Only for logging errors and warnings, todo
class FContext {};

////////////////////////////////////////////////////////////////////////////////////////////////

// Unindexed typename
struct FTypename
{
	const char*		Scope;
	const char*		Name;
};

// All upgrade ops for a particular version of a particular struct
struct IOps
{
	virtual ~IOps() {}
	
	virtual FEnumId				NameEnum(FTypename Enum) = 0;
	virtual FEnumeratorNames	NameEnumerators(FEnumId Enum, std::initializer_list<const char*> Enumerators) = 0;
	inline  FEnumeratorNames	NameEnumerators(FTypename Enum, std::initializer_list<const char*> Enumerators)		{ return NameEnumerators(NameEnum(Enum), Enumerators); }
	virtual FEnumFlagNames		NameFlags(FEnumId Enum, std::initializer_list<const char*> Flags) = 0;
	inline  FEnumFlagNames		NameFlags(FTypename Enum, std::initializer_list<const char*> Flags)					{ return NameFlags(NameEnum(Enum), Flags); }
	virtual FStructId			NameStruct(FTypename Struct) = 0;
	virtual FStructMemberNames	NameMembers(FStructId Struct, TConstArrayView<FParameter> Members) = 0;
	inline  FStructMemberNames	NameMembers(FTypename Struct, TConstArrayView<FParameter> Members)					{ return NameMembers(NameStruct(Struct), Members); }

	virtual void				Add(TConstArrayView<FParameter> Ins, TConstArrayView<FParameter> Outs, Op Upgrade) = 0;

	template<uint32 N, uint32 M>
	void						Add(FParameter (&&Ins)[N], FParameter (&&Outs)[M], Op Upgrade)
	{
		Add(MakeArrayView(Ins), MakeArrayView(Outs), Upgrade);
	}
	
	// Only one version bump or rename is allowed and must happen last
	virtual void				Bump(uint16 NextVersion) = 0;

	// Only one version bump or rename is allowed and must happen last
	virtual void				Rename(FTypename Redirect, uint16 ToVersion) = 0;
};

////////////////////////////////////////////////////////////////////////////////////////////////

class FChronicles
{
	FHistory&					History;
	FStructId					Owner;
	uint16						PriorVersion = 0xFFFF;
	bool						bFinalVersion = false;

public:
	FChronicles(FHistory& Out, FStructId InOwner) : History(Out), Owner(InOwner) {}

	PLAINPROPS_API IOps*	CreateVersion(FTypename Name, uint16 Version);
	PLAINPROPS_API void		CommitVersion(IOps* Version);
};

// Records relevant ops for a particular struct version in its destructor
// Helps compile out irrelevant literals and ops
class FChronicler
{
public:
	FORCEINLINE FChronicler(FChronicles Out, const char* Scope, const char* Name, uint16 Ver = 0) : Name{Scope, Name}, Version(Ver), Chronicles(Out) {}
	FORCEINLINE ~FChronicler()
	{
		if (Out)
		{
			Chronicles.CommitVersion(/* move */ Out);
		}	
	}
	
	template<auto Release>
	FORCEINLINE void In(AddOps Add)
	{
		if constexpr (Relevant<Release>)
		{
			Out = Out ? Out : Chronicles.CreateVersion(Name, Version);
			Add(/* out */ *Out);
		}
	}

	template<auto Release>
	FORCEINLINE void Rename(FTypename To, uint16 ToVersion = 0)
	{
		if constexpr (Relevant<Release>)
		{
			Out = Out ? Out : Chronicles.CreateVersion(Name, Version);
			Out->Rename(To, ToVersion);
		}
	}

	FTypename GetName() const { return Name; }

private:
	const FTypename		Name;
	const uint16		Version;
	FChronicles			Chronicles;
	IOps*				Out = nullptr;
};

// todo
class FEnumChronicler
{};

////////////////////////////////////////////////////////////////////////////////////////////////

// Enables overloading void Record(TChroniclesOf<FMyStruct> Out) 
template <typename T>
class TChroniclesOf : public FChronicles {};

template<typename T>
void Record(TChroniclesOf<T>) {}

PLAINPROPS_API void EraseChroniclesOf(FHistory& History, FStructId Owner);

////////////////////////////////////////////////////////////////////////////////////////////////

struct FHistoryDeleter
{
	PLAINPROPS_API void operator()(FHistory* Ptr) const;
};
using FHistoryPtr = TUniquePtr<FHistory, FHistoryDeleter>;
PLAINPROPS_API FHistoryPtr MakeHistory(IDeclarations& Latest, FLiteralIndexerBase& Ids);

////////////////////////////////////////////////////////////////////////////////////////////////

PLAINPROPS_API FMemberId			ResolveName(const FLooseMember& Member, const FHistory& History);
PLAINPROPS_API FNameId				ResolveEnumerator(const FLooseMember& FlatEnum, const FHistory& History);
PLAINPROPS_API TArray<FNameId>		ResolveFlags(const FLooseMember& FlagEnum, const FHistory& History);

struct FUpgradedInstance
{
	FDeclId										Type;
	TConstArrayView<FLooseMember>				Loose; // Owned by scratch, empty if no upgraders ran
	const FBuiltStruct*							Fixed; // Owned by scratch, null if Loose has any mismatches
};

class FBatchUpgrader
{
public:
	PLAINPROPS_API FBatchUpgrader(const FSchemaBatch& InBatch UE_LIFETIMEBOUND, TConstArrayView<FInnerId> InRuntimeIds UE_LIFETIMEBOUND, FIdIndexerBase& Ids);

	// @param Types must return declarations that outlive this
	PLAINPROPS_API bool							MatchSchemas(const IDeclarations& Types);

	// todo: add unknown members api and error handler
	PLAINPROPS_API TArray<FUpgradedInstance>	Upgrade(TConstArrayView<FStructView> Structs, FHistory& Upgrades, FScratchAllocator& Scratch);
private:
	const FSchemaBatch&							Batch;
	TConstArrayView<FInnerId> 					RuntimeIds;
	TBitArray<>									MatchingSchemas;
	TArray<const FStructDeclaration*>			Declarations;
};

}} // namespace PlainProps::Upgrade