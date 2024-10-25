// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlainPropsUObjectRuntime.h"
#include "PlainPropsUeCoreBindings.h"
#include "Algo/Compare.h"
#include "Containers/PagedArray.h"
#include "Hash/xxhash.h"
#include "Math/PreciseFP.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DefinePrivateMemberPtr.h"
#include "UObject/AnsiStrProperty.h"
#include "UObject/EnumProperty.h"
#include "UObject/FieldPathProperty.h"
#include "UObject/PropertyOptional.h"
#include "UObject/StrProperty.h"
#include "UObject/TextProperty.h"
#include "UObject/Utf8StrProperty.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "UObject/VerseValueProperty.h"


namespace PlainProps::UE
{

FCommonUObjectIds::FCommonUObjectIds(TIdIndexer<FName>& Names)
: Core(				Names.MakeScope("/Script/Core"))
, CoreUObject(		Names.MakeScope("/Script/CoreUObject"))
, Name(				Names.IndexStruct({CoreUObject, Names.MakeTypename("Name")}))
, Text(				Names.IndexStruct({CoreUObject, Names.MakeTypename("Text")}))
, FieldPath(		Names.IndexStruct({CoreUObject, Names.MakeTypename("FieldPath")}))
, SoftObjectPath(	Names.IndexStruct({CoreUObject, Names.MakeTypename("SoftObjectPath")}))
, ObjectPtr(		Names.IndexStruct({CoreUObject, Names.MakeTypename("ObjectPtr")}))
, WeakObjectPtr(	Names.IndexStruct({CoreUObject, Names.MakeTypename("WeakObjectPtr")}))
, LazyObjectPtr(	Names.IndexStruct({CoreUObject, Names.MakeTypename("LazyObjectPtr")}))
, SoftObjectPtr(	Names.IndexStruct({CoreUObject, Names.MakeTypename("SoftObjectPtr")}))
, ScriptInterface(	Names.IndexStruct({CoreUObject, Names.MakeTypename("ScriptInterface")}))
, Optional(			Names.NameType("Optional"))
, Map(				Names.NameType("Map"))
, Set(				Names.NameType("Set"))
, Pair(				Names.NameType("Pair"))
, Key(				Names.NameMember("Key"))
, Value(			Names.NameMember("Value"))
, Add(				Names.NameMember("Add"))
, Del(				Names.NameMember("Del"))
{}

////////////////////////////////////////////////////////////////////////////////////////////////

FGlobals::FGlobals() 
: Types(Names)
, Schemas(Names)
, Customs(Names)
, DeltaCustoms(Names, &Customs)
, CommonIds(Names)
{}

FGlobals GUE;

////////////////////////////////////////////////////////////////////////////////////////////////

static constexpr uint64 LeafMask =			CASTCLASS_FNumericProperty | CASTCLASS_FEnumProperty| CASTCLASS_FBoolProperty;
static constexpr uint64 IntSMask =			CASTCLASS_FInt8Property | CASTCLASS_FInt16Property | CASTCLASS_FIntProperty | CASTCLASS_FInt64Property;
static constexpr uint64 IntUMask =			CASTCLASS_FByteProperty | CASTCLASS_FUInt16Property | CASTCLASS_FUInt32Property | CASTCLASS_FUInt64Property;
static constexpr uint64 ContainerMask =		CASTCLASS_FArrayProperty | CASTCLASS_FSetProperty| CASTCLASS_FMapProperty  | CASTCLASS_FOptionalProperty;
static constexpr uint64 StructuralMask =	CASTCLASS_FStructProperty | CASTCLASS_FDelegateProperty | CASTCLASS_FMulticastDelegateProperty;
static constexpr uint64 StringMask =		CASTCLASS_FStrProperty | CASTCLASS_FUtf8StrProperty | CASTCLASS_FAnsiStrProperty;
static constexpr uint64 CommonStructMask =	CASTCLASS_FNameProperty | CASTCLASS_FTextProperty | CASTCLASS_FInterfaceProperty | CASTCLASS_FFieldPathProperty |
											CASTCLASS_FObjectProperty | CASTCLASS_FWeakObjectProperty | CASTCLASS_FSoftObjectProperty | CASTCLASS_FLazyObjectProperty;

static FStructSchemaId FlagsToCommonBindId(uint64 MaskedCastFlags)
{
	switch (MaskedCastFlags)
	{
		case CASTCLASS_FNameProperty:			return GUE.CommonIds.Name;
		case CASTCLASS_FTextProperty:			return GUE.CommonIds.Text;
		case CASTCLASS_FInterfaceProperty:		return GUE.CommonIds.ScriptInterface;
		case CASTCLASS_FFieldPathProperty:		return GUE.CommonIds.FieldPath;
		case CASTCLASS_FObjectProperty:			return GUE.CommonIds.ObjectPtr;
		case CASTCLASS_FWeakObjectProperty:		return GUE.CommonIds.WeakObjectPtr;
		case CASTCLASS_FSoftObjectProperty:		return GUE.CommonIds.SoftObjectPtr;
		case CASTCLASS_FLazyObjectProperty:		return GUE.CommonIds.LazyObjectPtr;
		default:								break; // error
	}

	check(MaskedCastFlags); // @pre violated
	check((MaskedCastFlags & CommonStructMask) == MaskedCastFlags); // @pre violated
	checkf(FMath::CountBits(MaskedCastFlags) == 1, TEXT("Masked CASTCLASS flags %llx match more than one common property type"), MaskedCastFlags);
	check(false); // Mismatch between this function and BindAsStructMask
	return {};
}

template<uint64 Mask>
static bool HasAny(uint64 Flags)
{
	return (Mask & Flags) != 0;
}

////////////////////////////////////////////////////////////////////////////////////////////////

static FTypeId IndexType(const UField* Field)
{	
	FTypenameId Name = GUE.Names.MakeTypename(Field->GetFName());
	
	// This wouldn't be needed in an intrusive or cached solution
	TArray<FFlatScopeId, TInlineAllocator<64>> ReversedOuters;
	for (const UObject* Outer = Field->GetOuter(); Outer; Outer = Outer->GetOuter())
	{
		ReversedOuters.Add(GUE.Names.NameScope(Outer->GetFName()));
	}
	
	return { GUE.Names.NestReversedScopes(ReversedOuters), Name };
}

static FOptionalStructSchemaId IndexSuper(const UStruct* Struct)
{
	return Struct ? ToOptional(GUE.Names.IndexStruct(IndexType(Struct))) : NoId;
}

static EMemberPresence GetOccupancy(const UStruct* Struct)
{
	if (Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct))
	{
		EStructFlags Flags = static_cast<const UScriptStruct*>(Struct)->StructFlags;
		return (Flags & (STRUCT_Immutable | STRUCT_Atomic)) ? EMemberPresence::RequireAll : EMemberPresence::AllowSparse; 
	}
	return EMemberPresence::AllowSparse;
}

static FStructSchemaId DeclareStruct(const UStruct* Struct)
{
	FTypeId Type = IndexType(Struct);
	FStructSchemaId Id = GUE.Names.IndexStruct(Type);
	FOptionalStructSchemaId  Super = IndexSuper(Struct->GetInheritanceSuper());
	EMemberPresence Occupancy = GetOccupancy(Struct);
	TArray<FMemberId, TInlineAllocator<64>> Members;
	for (FProperty* Property = Struct->PropertyLink; Property; Property = Property->PropertyLinkNext)
	{
		Members.Add(GUE.Names.NameMember(Property->GetFName()));
	}
	
	GUE.Types.DeclareStruct(Id, Type, Members, Occupancy, Super);

	return Id;
}

////////////////////////////////////////////////////////////////////////////////////////////////

static bool IsMax(FName EnumName, FName ValueName)
{
	if (ValueName.GetNumber() != NAME_NO_NUMBER_INTERNAL)
	{
		return false;
	}

	// All type names and enum constants are ASCII
	ANSICHAR Buffer[NAME_SIZE];
	ValueName.GetComparisonNameEntry()->GetAnsiName(Buffer);
	FAnsiStringView Value(Buffer);
	if (Value.Len() < 5 || !Value.EndsWith("MAX"))
	{
		return false;
	}

	// Todo: Check EnumName too, maybe based on ECppForm
	char PreMaxChar = Value[Value.Len() - 4];
	return PreMaxChar == ':' || '_';
}

static FEnumSchemaId DeclareEnum(UEnum* Enum)
{
	FTypeId Type = IndexType(Enum);
	FEnumSchemaId Id = GUE.Names.IndexEnum(Type);
	EEnumMode Mode = Enum->HasAnyEnumFlags(EEnumFlags::Flags) ? EEnumMode::Flag : EEnumMode::Flat;
	TArray<FEnumerator, TInlineAllocator<64>> Enumerators;
	for (int32 Idx = 0, Num = Enum->NumEnums(); Idx < Num; ++Idx)
	{
		FName ValueName = Enum->GetNameByIndex(Idx);
		if (Idx < Num - 1 || !IsMax(Enum->GetFName(), ValueName))
		{
			Enumerators.Emplace(GUE.Names.MakeName(ValueName), static_cast<uint64>(Enum->GetValueByIndex(Idx)));
		}
	}
	
#if WITH_METADATA
	// IsMax() classifies more names as "max" than Enum->ContainsExistingMax()
	check(Enumerators.Num() == Enum->NumEnums() || Enum->ContainsExistingMax() || Enum->HasMetaData(TEXT("Hidden"), Enumerators.Num()));
#endif

	GUE.Types.DeclareEnum(Id, Type, Mode, Enumerators, EEnumAliases::Strip);
	return Id;
}

////////////////////////////////////////////////////////////////////////////////////////////////

inline uint64 NumBytes(int32 NumItems, SIZE_T ItemSize)
{
	return static_cast<uint64>(NumItems) * ItemSize;
}

inline bool HasConstructor(FProperty* Property)
{
	return !(Property->PropertyFlags & CPF_ZeroConstructor);
}

inline bool HasDestructor(FProperty* Property)
{
	return !(Property->PropertyFlags & (CPF_IsPlainOldData | CPF_NoDestructor));
}

// Temp hack. Long-term, try throwing away FProperty and implement Construct/DestroyValue replacement
} // namespace PlainProps::UE
UE_DEFINE_PRIVATE_MEMBER_PTR(void(void*) const, GInitPropertyValue, FProperty, InitializeValueInternal);
UE_DEFINE_PRIVATE_MEMBER_PTR(void(void*) const, GDestroyPropertyValue, FProperty, DestroyValueInternal);
namespace PlainProps::UE {


inline void InitializeValue(const FProperty* Property, void* Item)
{
	((*Property).*GInitPropertyValue)(Item);
}

inline void InitializeValues(const FProperty* Property, uint8* Items, int32 Num, SIZE_T Stride)
{
	for (uint8* It = Items, *End = Items + NumBytes(Num, Stride); It != End; It += Stride)
	{
		((*Property).*GInitPropertyValue)(It);
	}
}

inline void DestroyValue(const FProperty* Property, void* Item)
{
	((*Property).*GDestroyPropertyValue)(Item);
}

inline void DestroyValues(const FProperty* Property, uint8* Items, int32 Num, SIZE_T Stride)
{
	for (uint8* It = Items, *End = Items + NumBytes(Num, Stride); It != End; It += Stride)
	{
		((*Property).*GDestroyPropertyValue)(It);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

static constexpr ERangeSizeType DefaultSizeType = RangeSizeOf(FDefaultAllocator::SizeType{});

// Helps cache array property range bindings
struct FArrayPropertyInfo
{
	explicit FArrayPropertyInfo(FArrayProperty* Property)
	: bFreezable(!!(Property->ArrayFlags & EArrayPropertyFlags::UsesMemoryImageAllocator))
	, bDestructor(HasDestructor(Property->Inner))
	, bConstructor(HasConstructor(Property->Inner))
	, ItemAlign(Property->Inner->GetMinAlignment())
	, ItemSize(Property->Inner->GetElementSize())
	{
		check(ItemAlign == Property->Inner->GetMinAlignment()); // todo remove
	}

	union
	{
		struct
		{
			uint32	bFreezable : 1;
			uint32	bDestructor : 1;	
			uint32	bConstructor : 1;
			uint32	ItemAlign : 29;
		};
		uint32		Int;
	};
	uint32			ItemSize;

	bool			IsTrivial() const						{ return !bDestructor && !bConstructor; }
	bool			operator==(FArrayPropertyInfo O) const	{ return Int == O.Int && ItemSize == O.ItemSize; }
	friend uint32	GetTypeHash(FArrayPropertyInfo I)		{ return HashCombineFast(I.Int, I.ItemSize); };
};
static_assert(sizeof(FArrayPropertyInfo) == 8);

// Cacheable FArrayProperty binding
template<class ScriptArray>
struct TTrivialArrayBinding : IItemRangeBinding
{
	TTrivialArrayBinding(FArrayPropertyInfo InFo) : Info(InFo) {}

	FArrayPropertyInfo Info;

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		const ScriptArray& Array = Ctx.Request.GetRange<ScriptArray>();
		Ctx.Items.SetAll({Array.GetData(), static_cast<uint64>(Array.Num())}, Info.ItemSize);
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		ScriptArray& Array = Ctx.Request.GetRange<ScriptArray>();

		int32 NewNum = static_cast<int32>(Ctx.Request.NumTotal());
		int32 Diff = NewNum - Array.Num();
		if (Diff > 0)
		{
			Array.AddZeroed(Diff, Info.ItemSize, Info.ItemAlign);
		}
		else if (Diff < 0)
		{
			Array.Remove(NewNum, -Diff, Info.ItemSize, Info.ItemAlign);
		}

		Ctx.Items.Set(Array.GetData(), static_cast<uint64>(NewNum), Info.ItemSize);
	}
};

// Currently can't extract constructor/destructor function pointers from FProperty, which
// requires keeping FProperty* and prevents range binding reuse, @see AllocateArrayBinding()
template<class ScriptArray>
struct TNonTrivialArrayBinding : TTrivialArrayBinding<ScriptArray>
{
	using TTrivialArrayBinding<ScriptArray>::Info;

	TNonTrivialArrayBinding(FArrayPropertyInfo InFo, FProperty* InNer)
	: TTrivialArrayBinding<ScriptArray>(InFo)
	, Inner(InNer)
	{}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		ScriptArray& Array = Ctx.Request.GetRange<ScriptArray>();

		int32 NewNum = static_cast<int32>(Ctx.Request.NumTotal());
		int32 Diff = NewNum - Array.Num();
		if (Diff > 0)
		{
			int32 OldNum = Array.Add(Diff, Info.ItemSize, Info.ItemAlign);
			ConstructItems(Diff, static_cast<uint8*>(Array.GetData()) + NumBytes(OldNum, Info.ItemSize));
		}
		else if (Diff < 0)
		{
			DestructItems(-Diff, static_cast<uint8*>(Array.GetData()) + NumBytes(NewNum, Info.ItemSize));
			Array.Remove(NewNum, -Diff, Info.ItemSize, Info.ItemAlign);
		}
		
		Ctx.Items.Set(Array.GetData(), static_cast<uint64>(NewNum), Info.ItemSize);
	}

	void ConstructItems(int32 Num, uint8* Items) const
	{
		if (Info.bConstructor)
		{
			InitializeValues(Inner, Items, Num, Info.ItemSize);
		}
		else
		{
			FMemory::Memzero(Items, NumBytes(Num, Info.ItemSize));
		}
	}

	void DestructItems(int32 Num, uint8* Items) const
	{
		int32 NumDestroy = Info.bDestructor * Num;
		DestroyValues(Inner, Items, NumDestroy, Info.ItemSize);
	}

	FProperty* Inner;
};

template<ELeafType Type, ELeafWidth Width>
struct TLeafArrayBinding : ILeafRangeBinding
{
	inline static constexpr SIZE_T LeafSize = SizeOf(Width);

	virtual void SaveLeaves(const void* Range, FLeafRangeAllocator& Out) const override
	{
		const FScriptArray& Array = *static_cast<const FScriptArray*>(Range);
		if (int32 Num = Array.Num())
		{
			void* Dst = Out.AllocateNonEmptyRange(Num, Width);
			FMemory::Memcpy(Dst, Array.GetData(), NumBytes(Num));
		}
	}

	virtual void LoadLeaves(void* Range, FLeafRangeLoadView Leaves) const override
	{
		FScriptArray& Array = *static_cast<FScriptArray*>(Range);
		Array.SetNumUninitialized(static_cast<int32>(Leaves.Num()), LeafSize, LeafSize);
		Leaves.AsBitCast<Type, Width>().Copy(Array.GetData(), NumBytes(Array.Num()));
	}

	virtual bool DiffLeaves(const void* RangeA, const void* RangeB) const override
	{
		const FScriptArray& A = *static_cast<const FScriptArray*>(RangeA);
		const FScriptArray& B = *static_cast<const FScriptArray*>(RangeB);
		return Diff(A.Num(), B.Num(), A.GetData(), B.GetData(), LeafSize);
	}

	inline constexpr uint64 NumBytes(int32 NumItems) const
	{
		return static_cast<uint64>(NumItems) * LeafSize;
	}
};

// Reusable cache of FArrayProperty range bindings
class FArrayPropertyBindings
{
	static constexpr ERangeSizeType SizeType = DefaultSizeType;
	
	const TLeafArrayBinding<ELeafType::Bool, ELeafWidth::B8>	Bool;
	const TLeafArrayBinding<ELeafType::Float, ELeafWidth::B32>	Float;
	const TLeafArrayBinding<ELeafType::Float, ELeafWidth::B64>	Double;
	const TLeafArrayBinding<ELeafType::IntS, ELeafWidth::B8>	IntS8;
	const TLeafArrayBinding<ELeafType::IntS, ELeafWidth::B16>	IntS16;
	const TLeafArrayBinding<ELeafType::IntS, ELeafWidth::B32>	IntS32;
	const TLeafArrayBinding<ELeafType::IntS, ELeafWidth::B64>	IntS64;
	const TLeafArrayBinding<ELeafType::IntU, ELeafWidth::B8>	IntU8;
	const TLeafArrayBinding<ELeafType::IntU, ELeafWidth::B16>	IntU16;
	const TLeafArrayBinding<ELeafType::IntU, ELeafWidth::B32>	IntU32;
	const TLeafArrayBinding<ELeafType::IntU, ELeafWidth::B64>	IntU64;
	const FRangeBinding											Integers[2][4];

	TMap<FArrayPropertyInfo, IItemRangeBinding*>				Others;

public:
	FArrayPropertyBindings()
	: Integers{{FRangeBinding(IntU8, SizeType),	FRangeBinding(IntU16, SizeType), FRangeBinding(IntU32, SizeType), FRangeBinding(IntU64, SizeType)},
			   {FRangeBinding(IntS8, SizeType),	FRangeBinding(IntS16, SizeType), FRangeBinding(IntS32, SizeType), FRangeBinding(IntS64, SizeType)}}
	{}

	~FArrayPropertyBindings()
	{
		for (TPair<FArrayPropertyInfo, IItemRangeBinding*>& Cached : Others)
		{
			FMemory::Free(Cached.Value);
		}
	}

	FRangeBinding RangeBind(FArrayPropertyInfo Info, uint64 InnerCastFlags)
	{
		if (HasAny<LeafMask>(InnerCastFlags) && !Info.bFreezable)
		{
			uint32 SizeIdx = FMath::FloorLog2NonZero(Info.ItemSize);
			check(SizeIdx < 4);

			// Note that we throw away enum schema, only size not needed to load/save enums
			if (HasAny<IntSMask | IntUMask | CASTCLASS_FEnumProperty>(InnerCastFlags))
			{
				return Integers[HasAny<IntSMask>(InnerCastFlags)][SizeIdx];
			}
			
			check(HasAny<CASTCLASS_FFloatProperty | CASTCLASS_FDoubleProperty | CASTCLASS_FBoolProperty >(InnerCastFlags));
			const ILeafRangeBinding& Binding = HasAny<CASTCLASS_FBoolProperty>(InnerCastFlags) 
				? (HasAny<CASTCLASS_FFloatProperty>(InnerCastFlags) ? static_cast<const ILeafRangeBinding&>(Float) : Double) : Bool;
			return FRangeBinding(Binding, SizeType);
		}
		else if (IItemRangeBinding** Cached = Others.Find(Info))
		{
			return FRangeBinding(**Cached, SizeType);
		}
		
		IItemRangeBinding* New = Info.bFreezable	? CreateAndCache<FFreezableScriptArray>(Info)
													: CreateAndCache<FScriptArray>(Info);
		return FRangeBinding(*New, SizeType);
	}

	template<typename ScriptArray>
	IItemRangeBinding* CreateAndCache(FArrayPropertyInfo Info)
	{
		static_assert(std::is_trivially_destructible_v<TTrivialArrayBinding<ScriptArray>>);
		return Others.Emplace(Info, new TTrivialArrayBinding<ScriptArray>(Info));
	}
};
	
static FArrayPropertyBindings GCachedArrayBindings;

template<typename ScriptArray>
IItemRangeBinding* CreateAndLeak(FArrayPropertyInfo Info, FProperty* Inner)
{
	return new TNonTrivialArrayBinding<ScriptArray>(Info, Inner);
}

static FRangeBinding AllocateArrayBinding(FArrayProperty* Property)
{
	FProperty* Inner = Property->Inner;
	FArrayPropertyInfo Info(Property);
	if (Info.IsTrivial())
	{
		return GCachedArrayBindings.RangeBind(Info, Inner->GetCastFlags());
	}

	// Todo: Ownership / memory leak, try make non-trivial case cacheable by making FProperty ctor/dtor extractable
	IItemRangeBinding* Out = Info.bFreezable	? CreateAndLeak<FFreezableScriptArray>(Info, Inner)
												: CreateAndLeak<FScriptArray>(Info, Inner);
	return FRangeBinding(*Out, ERangeSizeType::S32);
}

////////////////////////////////////////////////////////////////////////////////////////////////

template<typename ScriptSet>
inline bool IsCompact(const ScriptSet& Set)
{
	return Set.NumUnchecked() == Set.GetMaxIndex();
}

inline FExistingItemSlice GetContiguousSlice(int32 Idx, const FScriptSparseArray& Elems, const uint8* Data, SIZE_T Stride)
{
	int32 Num = 1;
	for (;!Elems.IsValidIndex(Idx); ++Idx) {}
	for (; Elems.IsValidIndex(Idx + Num); ++Num) {}
	return { Data + NumBytes(Idx, Stride), static_cast<uint64>(Num) };
}

inline void ReadSparseItems(FExistingItems& Dst, const FScriptSparseArray& Src, const FScriptSparseArrayLayout& Layout)
{
	const uint8* Data = static_cast<const uint8*>(Src.GetData(0, Layout));

	if (FExistingItemSlice LastRead = Dst.Slice)
	{
		// Continue partial response
		int64 TotalBytesRead = static_cast<const uint8*>(LastRead.Data) - Data;
		check(TotalBytesRead % Layout.Size == 0);
		int32 NextIdx = /* skip known invalid */ 1 + TotalBytesRead / Layout.Size;
		check(NextIdx < Src.GetMaxIndex());
		check(NextIdx > static_cast<int32>(LastRead.Num));
		Dst.Slice = GetContiguousSlice(NextIdx, Src, Data, Layout.Size);
	}
	else if (Src.IsCompact())
	{
		int32 Num = Src.Num();
		Dst.SetAll(Num ? Data : nullptr, Num);
	}
	else
	{
		// Start partial response
		Dst.NumTotal = Src.Num();
		Dst.Stride = Layout.Size;
		Dst.Slice = GetContiguousSlice(0, Src, Data, Layout.Size);
	}
}

// Helps save TSet/TMap deltas
struct FSubSetIterator
{
	const FScriptSetLayout		Layout;
	const FScriptSet&			Set;
	const TBitArray<>&			Subset;
	const int32					Max;
	int32						Idx;

	FSubSetIterator(const FScriptSetLayout& InLayout, const FScriptSet& InSet, const TBitArray<>& InSubset)
	: Layout(InLayout)
	, Set(InSet)
	, Subset(InSubset)
	, Max(InSet.GetMaxIndex())
	, Idx(Max > 0 ? Subset.Find(true) : INDEX_NONE)
	{}

	explicit operator bool() const	{ return Idx != INDEX_NONE; }
	const void* operator*() const	{ return Set.GetData(Idx, Layout); }
	void operator++()				{ Idx = ++Idx < Max ? Subset.FindFrom(true, Idx) : INDEX_NONE; }
	uint32 CountNum() const			{ return Subset.CountSetBits(); }
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Helpers to avoid using leaf FProperty instances after binding
//
// Below must match FFloatProperty, FDoubleProperty, FBoolProperty, FEnumProperty, TNumericProperty
// Identical() and GetValueTypeHashInternal() implementations perfectly except not supporting nullptrs
inline uint32	LeafPropertyHash(float In)											{ return ::UE::PreciseFPHash(In); }
inline uint32	LeafPropertyHash(double In)											{ return ::UE::PreciseFPHash(In); }
inline bool		LeafPropertyIdentical(float A, float B)								{ return ::UE::PreciseFPEqual(A, B); }
inline bool		LeafPropertyIdentical(double A, double B)							{ return ::UE::PreciseFPEqual(A, B); }
template<typename T>
inline uint32	LeafPropertyHash(T In) requires (std::is_unsigned_v<T>)				{ return GetTypeHash(In); }
template<typename T>
inline bool		LeafPropertyIdentical(T A, T B) requires (std::is_unsigned_v<T>)	{ return A == B; }

// Type-erased just enough to call LeafPropertyHash / LeafPropertyIdentical and FLeafRangeLoadView::As/AsBitcast
enum class EPropertyKind : uint8 { Range, Struct, Bool, Integral8, Integral16, Integral32, Integral64, Float32, Float64 };

template<EPropertyKind Kind>
struct TLeafTypeOf											{ using Type = void; };
template<> struct TLeafTypeOf<EPropertyKind::Bool>			{ using Type = bool; };
template<> struct TLeafTypeOf<EPropertyKind::Integral8>		{ using Type = uint8; };
template<> struct TLeafTypeOf<EPropertyKind::Integral16>	{ using Type = uint16; };
template<> struct TLeafTypeOf<EPropertyKind::Integral32>	{ using Type = uint32; };
template<> struct TLeafTypeOf<EPropertyKind::Integral64>	{ using Type = uint64; };
template<> struct TLeafTypeOf<EPropertyKind::Float32>		{ using Type = float; };
template<> struct TLeafTypeOf<EPropertyKind::Float64>		{ using Type = double; };

template<EPropertyKind Kind>
using LeafTypeOf = typename TLeafTypeOf<Kind>::Type;

template<typename LeafType>
uint32 LeafHash(const void* In)
{
	return LeafPropertyHash(*static_cast<const LeafType*>(In));
}

template<typename LeafType>
bool LeafIdentical(const void* A, const void* B)
{
	return LeafPropertyIdentical(*static_cast<const LeafType*>(A), *static_cast<const LeafType*>(B));
}

template<typename LeafType>
inline auto CastAs(FLeafRangeLoadView In)
{
	if constexpr (std::is_floating_point_v<LeafType>)
	{
		return In.As<LeafType>();
	}
	else
	{
		return In.AsBitCast<LeafType>();
	}
}

inline EPropertyKind GetPropertyKind(FLeafBindType In)
{
	check(In.Bind.Type != ELeafBindType::BitfieldBool);
	ELeafType Type = ToLeafType(In.Bind.Type);
	ELeafWidth Width = In.Basic.Width;

	if (Type == ELeafType::Float)
	{
		return Width == ELeafWidth::B32 ? EPropertyKind::Float32 : EPropertyKind::Float64;
	}
	else if (Type == ELeafType::Bool)
	{
		return EPropertyKind::Bool;
	}
	else switch (Width)
	{
		case ELeafWidth::B8:	return EPropertyKind::Integral8;
		case ELeafWidth::B16:	return EPropertyKind::Integral16;
		case ELeafWidth::B32:	return EPropertyKind::Integral32;
		default:				return EPropertyKind::Integral64;
	}								
}

static EPropertyKind GetPropertyKind(FMemberBinding In)
{
	return (In.RangeBindings.Num() > 0) ? EPropertyKind::Range
										: In.InnermostType.IsStruct()
										? EPropertyKind::Struct
										: GetPropertyKind(In.InnermostType.AsLeaf());
}

////////////////////////////////////////////////////////////////////////////////////////////////

inline uint32 HashRangeBindings(TConstArrayView<FRangeBinding> In)
{
	return static_cast<uint32>(FXxHash64::HashBuffer(In.GetData(), In.NumBytes()).Hash);
}

inline uint32 HashSkipOffset(FMemberBinding In)
{
	uint32 Out = HashCombineFast(GetTypeHash(In.InnermostSchema), GetTypeHash(In.InnermostType));
	return In.RangeBindings.IsEmpty() ? Out : HashCombineFast(Out, HashRangeBindings(In.RangeBindings));
}

inline bool EqSkipOffset(FMemberBinding A, FMemberBinding B)
{
	return A.InnermostType == B.InnermostType && A.InnermostSchema == B.InnermostSchema && Algo::Compare(A.RangeBindings, B.RangeBindings);
}

// Instead of TMap KeyFuncs
struct FParameterBinding : FMemberBinding
{
	friend uint32 GetTypeHash(FParameterBinding In) { return HashSkipOffset(In); };
	inline bool operator==(FParameterBinding O) const { return EqSkipOffset(*this, O); }
};

////////////////////////////////////////////////////////////////////////////////////////////////

inline bool operator==(FScriptSetLayout A, FScriptSetLayout B)
{
	return FMemory::Memcmp(&A, &B, sizeof(A)) == 0;
}

// Used for leaf sets
template<EPropertyKind ItemKind, typename LeafType>
struct TSetPropertyBase
{
	using SetElemT = TSetElement<LeafType>;

	static constexpr int32							ElementSize = sizeof(LeafType);
	static constexpr uint16							MaxLoadScratchItems = sizeof(FLoadRangeContext::Scratch) / ElementSize;
	static constexpr FScriptSetLayout				Layout = {offsetof(SetElemT, HashNextId), offsetof(SetElemT, HashIndex), sizeof(SetElemT), {alignof(SetElemT), sizeof(SetElemT)}};
	static constexpr bool							bDestruct = false;
	static constexpr bool							bConstruct = false;
	static constexpr SIZE_T							BuiltItemSize = ElementSize;
	
	const FMemberBindType							InnerBindType;
	const FMemberType								InnerType;
	const FOptionalSchemaId							InnermostSchema;
	const FRangeBinding								RangeBinding;					

	TSetPropertyBase(FSetProperty* Set, FMemberBinding Elem, const IItemRangeBinding* This)
	: InnerBindType(Elem.InnermostType)
	, InnerType(ToLeafType(Elem.InnermostType.AsLeaf()))
	, InnermostSchema(Elem.InnermostSchema)
	, RangeBinding(*This, DefaultSizeType)
	{
		check(Layout == Set->SetLayout);
		check(ElementSize == Set->ElementProp->GetElementSize());
		check(ElementSize == SizeOf(InnerType.AsLeaf().Width));
	}

	static constexpr SIZE_T GetStride()								{ return sizeof(TSetElement<LeafType>); }
	static constexpr void	InitCompactElems(void*, uint64, SIZE_T) {}
	static constexpr void	DestructElems(FScriptSet& Set)			{}

	static constexpr int32 FindIndex(const FScriptSet& Set, const void* Elem)
	{
		return Set.FindIndex(Elem, Layout, &LeafHash<LeafType>, &LeafIdentical<LeafType>);
	}

	static constexpr void Rehash(FScriptSet& Set)
	{
		Set.Rehash(Layout, &LeafHash<LeafType>);
	}

	inline FRangeMemberBinding MakeRangeMemberBinding() const
	{
		return { &InnerBindType, &RangeBinding, 1, InnermostSchema, 0 };
	}

	inline FMemberSchema MakeRangeSchema() const
	{
		return { FMemberType(DefaultSizeType), InnerType, 1, InnermostSchema, nullptr };
	}

	inline static void SaveDeltaItems(FAnyRangeSaver& Out, FSubSetIterator It, const FSaveContext&)
	{
		// Can be optimized by checking IsCompact() and adding FAnyRangeSaver::AddLeaves
		for (; It; ++It)
		{
			Out.AddLeaf(*It, sizeof(LeafType));
		}
	}
};

// Used for non-leaf sets
template<EPropertyKind ItemKind>
struct TSetPropertyBase<ItemKind, void>
{
	static constexpr SIZE_T							BuiltItemSize = sizeof(FBuiltValue);

	FProperty const* const							ElemProp;
	const FScriptSetLayout							Layout;
	const bool										bDestruct;
	const bool										bConstruct;
	const uint16									MaxLoadScratchItems;
	const int32										ElementSize;
	const FOptionalSchemaId							InnermostSchema;
	TArray<FMemberType, TInlineAllocator<8>>		InnerTypes;
	TArray<FMemberBindType, TInlineAllocator<8>>	InnerBindTypes;
	TArray<FRangeBinding, TInlineAllocator<2>>		RangeBindings;

	TSetPropertyBase(FSetProperty* In, FMemberBinding Elem, const IItemRangeBinding* This)
	: ElemProp(In->ElementProp)
	, Layout(In->SetLayout)
	, bDestruct(HasDestructor(In->ElementProp))
	, bConstruct(HasConstructor(In->ElementProp))
	, MaxLoadScratchItems(IntCastChecked<uint16>(sizeof(FLoadRangeContext::Scratch) / In->ElementProp->GetElementSize()))
	, ElementSize(In->ElementProp->GetElementSize())
	, InnermostSchema(Elem.InnermostSchema)
	{
		for (FRangeBinding Inner : Elem.RangeBindings)
		{
			InnerTypes.Emplace(Inner.GetSizeType());
			InnerBindTypes.Emplace(Inner.GetSizeType());
		}
		InnerTypes.Emplace(Elem.InnermostType.IsStruct() ? FMemberType(Elem.InnermostType.AsStruct()) 
														 : FMemberType(ToLeafType(Elem.InnermostType.AsLeaf())));
		InnerBindTypes.Emplace(Elem.InnermostType);
		RangeBindings.Emplace(*This, DefaultSizeType);
		RangeBindings.Append(Elem.RangeBindings);
		check(RangeBindings.Num() <= 0xFFFF);
		check(Elem.RangeBindings.IsEmpty() == (ItemKind != EPropertyKind::Range));
		check(ElemProp->GetElementSize() == ElemSize());
	}

	inline SIZE_T			GetStride() const					{ return Layout.Size; }
	inline SIZE_T			ElemSize() const					{ return ElementSize; }
	inline auto				MakeHashFn() const					{ return [P = ElemProp](const void* In) { return P->GetValueTypeHash(In); }; }
	inline auto				MakeIdenticalFn() const				{ return [P = ElemProp](const void* A, const void* B) { return P->Identical(A, B); }; }

	inline int32 FindIndex(const FScriptSet& Set, const void* Elem) const
	{
		return Set.FindIndex(Elem, Layout, MakeHashFn(), MakeIdenticalFn());
	}

	inline void Rehash(FScriptSet& Set) const
	{
		Set.Rehash(Layout, MakeHashFn());
	}

	inline FRangeMemberBinding MakeRangeMemberBinding() const
	{
		return { InnerBindTypes.GetData(), RangeBindings.GetData(), static_cast<uint16>(InnerBindTypes.Num()), InnermostSchema, 0 };
	}

	inline FMemberSchema MakeRangeSchema() const
	{
		return { FMemberType(DefaultSizeType), InnerTypes[0], static_cast<uint16>(InnerTypes.Num()), InnermostSchema, InnerTypes.Num() > 1 ? InnerTypes.GetData() : nullptr };
	}

	inline TConstArrayView<FRangeBinding> GetInnerBindings() const
	{
		return { RangeBindings.GetData() + 1, RangeBindings.Num() - 1 };
	}

	inline void* ConstructElem(void* Item) const
	{
		if (bConstruct)
		{
			InitializeValue(ElemProp, Item);
		}
		else
		{
			FMemory::Memzero(Item, ElemSize());
		}
		return Item;
	}

	inline void InitCompactElems(void* Items, uint64 Num, SIZE_T Stride) const
	{
		if (bConstruct)
		{
			InitializeValues(ElemProp, static_cast<uint8*>(Items), Num, Stride);
		}
		else
		{
			for (uint8* It = static_cast<uint8*>(Items), *End = It + Num * Stride; It != End; It += Stride)
			{
				FMemory::Memzero(It, ElemSize());
			}
		}
	}

	inline void DestructElem(void* Elem) const
	{
		if (bDestruct)
		{
			DestroyValue(ElemProp, Elem);
		}
	}

	inline void DestructElems(FScriptSet& Set) const
	{
		check(bDestruct);
		uint8* It = static_cast<uint8*>(Set.GetData(0, Layout));
		SIZE_T Stride = GetStride();
		if (IsCompact(Set))
		{
			DestroyValues(ElemProp, It, Set.Num(), Stride);
		}
		else
		{
			for (int32 Idx = 0, Max = Set.GetMaxIndex(); Idx < Max; ++Idx)
			{
				if (Set.IsValidIndex(Idx))
				{
					DestroyValue(ElemProp, It);
				}
				It += Stride;
			}
		}
	}

	inline void SaveDeltaItems(FAnyRangeSaver& Out, FSubSetIterator& It, const FSaveContext& Ctx) const requires (ItemKind == EPropertyKind::Range)
	{
		FRangeMemberBinding Inner = GetInnerRange(MakeRangeMemberBinding());
		for (; It; ++It)
		{
			Out.AddRange(SaveRange(*It, Inner, Ctx));
		}
	}

	inline void SaveDeltaItems(FAnyRangeSaver& Out, FSubSetIterator& It, const FSaveContext& Ctx) const requires (ItemKind == EPropertyKind::Struct)
	{
		FStructSchemaId Id = static_cast<FStructSchemaId>(InnermostSchema.Get());
		// Todo: Lookup Ctx.Defaults and call SaveStructDelta instead
		for (; It; ++It)
		{
			Out.AddStruct(SaveStruct(*It, Id, Ctx));
		}
	}
};

template<EPropertyKind ItemKind>
struct TSetPropertyBinding : IItemRangeBinding, ICustomBinding, TSetPropertyBase<ItemKind, LeafTypeOf<ItemKind>>
{
	using LeafType = LeafTypeOf<ItemKind>;
	using Base = TSetPropertyBase<ItemKind, LeafType>;
	static constexpr bool bLeafItems = !std::is_void_v<LeafType>;
	
	TSetPropertyBinding(FSetProperty* In, FMemberBinding Elem) : Base(In, Elem, this) {}
	
	using Base::ElementSize;
	using Base::MaxLoadScratchItems;
	using Base::Layout;
	using Base::bConstruct;
	using Base::bDestruct;
	using Base::GetStride;

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		ReadSparseItems(/* out */ Ctx.Items, Ctx.Request.GetRange<FScriptSparseArray>(), Layout.SparseArrayLayout);
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{		
		// Load into scratch and memcpy to sparse TSetElement array to avoid FProperty::CopyValuesInternal dependency
		// TSet elements are always trivially relocatable. Scratch items are constructed but not destroyed.
		const bool bScratch = Ctx.Request.NumTotal() > 1 && MaxLoadScratchItems > 1;
		const int32 NumTotal = static_cast<int32>(Ctx.Request.NumTotal());
		const SIZE_T ItemSize = ElementSize;
		const SIZE_T Stride = GetStride();

		FScriptSet& Set = Ctx.Request.GetRange<FScriptSet>();
		if (Ctx.Request.IsFirstCall())
		{
			if (bDestruct && !Set.IsEmpty())
			{
				Base::DestructElems(Set);
			}

			Set.Empty(NumTotal, Layout);
			
			if (NumTotal > 0)
			{
				// Todo: Add TScriptSparseArray::AppendUninitialized or SetNumUninitialized or Reset
				for (int32 Idx = 0; Idx < NumTotal; ++Idx)
				{
					Set.AddUninitialized(Layout);
				}
				check(IsCompact(Set));

				if (bScratch)
				{
					int32 NumScratch = FMath::Min(int32(MaxLoadScratchItems), NumTotal);
					Base::InitCompactElems(Ctx.Scratch, NumScratch, ItemSize);
					Ctx.Items.Set(Ctx.Scratch, NumScratch, ItemSize);
				}
				else // Initialize all elements and then load them one by one
				{
					uint8* Data = static_cast<uint8*>(Set.GetData(0, Layout));
					Base::InitCompactElems(Data, NumTotal, Stride);
					Ctx.Items.Set(Data, 1, ItemSize);
				}

				Ctx.Items.RequestFinalCall();
			}
		}
		else if (Ctx.Request.IsFinalCall())
		{
			Base::Rehash(Set);
		}
		else
		{
			uint8* DstIt = static_cast<uint8*>(Set.GetData(static_cast<int32>(Ctx.Request.GetIndex()), Layout));

			if (bScratch)
			{
				// Move loaded items from scratch to sparse array
				for (const uint8* SrcIt = Ctx.Items.GetData(), *SrcEnd = Ctx.Items.GetDataEnd(); SrcIt != SrcEnd; SrcIt += ItemSize)
				{
					FMemory::Memcpy(DstIt, SrcIt, ItemSize);
					DstIt += Stride;
				}

				Ctx.Items.UpdateNum(FMath::Min(Ctx.Request.NumMore(), uint64(MaxLoadScratchItems)));
			}
			else // Load one by one
			{
				Ctx.Items.Set(DstIt, 1, ItemSize);
			}
		}
	}
	
	inline bool HasElem(const FScriptSet& Set, const void* Elem) const
	{
		return Base::FindIndex(Set, Elem) != INDEX_NONE;
	}

	inline void RemoveElem(FScriptSet& Set, const void* Elem) const
	{
		int32 Idx = Base::FindIndex(Set, Elem);
		if (Idx != INDEX_NONE)
		{
			Set.RemoveAt(Idx, Layout);
		}
	}

	virtual void SaveCustom(FMemberBuilder& Dst, const void* InSrc, const void* InDefault, const FSaveContext& Ctx) override
	{
		const FScriptSet& Src = *static_cast<const FScriptSet*>(InSrc);
		const FScriptSet* Default = static_cast<const FScriptSet*>(InDefault);

		if (Src.IsEmpty())
		{
			if (Default && !Default->IsEmpty())
			{
				FBuiltRange* Range = SaveRange(Default, Base::MakeRangeMemberBinding(), Ctx);
				Dst.AddRange(GUE.CommonIds.Del, { Base::MakeRangeSchema(), Range });
			}
		}
		else if (Default && !Default->IsEmpty())
		{
			TBitArray<> DeletedIds(false, Default->GetMaxIndex());
			for (int32 Idx = 0, Max = Default->GetMaxIndex(); Idx < Max; ++Idx)
			{
				DeletedIds[Idx] = Default->IsValidIndex(Idx) && HasElem(Src, Default->GetData(Idx, Layout));
			}
			if (FSubSetIterator Deleted{Layout, *Default, DeletedIds})
			{
				Dst.AddRange(GUE.CommonIds.Del, SaveDeltaRange(Deleted, Ctx));
			}
			
			TBitArray<> AddedIds(false, Src.GetMaxIndex());
			for (int32 Idx = 0, Max = Src.GetMaxIndex(); Idx < Max; ++Idx)
			{
				AddedIds[Idx] = Src.IsValidIndex(Idx) && !HasElem(*Default, Src.GetData(Idx, Layout));
			}
			if (FSubSetIterator Added{Layout, Src, AddedIds})
			{
				Dst.AddRange(GUE.CommonIds.Add, SaveDeltaRange(Added, Ctx));
			}
		}
		else
		{
			FBuiltRange* Range = SaveRange(&Src, Base::MakeRangeMemberBinding(), Ctx);
			Dst.AddRange(GUE.CommonIds.Add, { Base::MakeRangeSchema(), Range });
		}
	}

	virtual void LoadCustom(void* InDst, FStructLoadView Src, ECustomLoadMethod Method) const override
	{
		check(Method == ECustomLoadMethod::Assign);
		FScriptSet& Dst = *static_cast<FScriptSet*>(InDst);
		FMemberLoader Members(Src);				
		while (Members.HasMore())
		{
			if (Members.PeekName() == GUE.CommonIds.Add)
			{
				if (Dst.IsEmpty())
				{
					Append(Dst, Members.GrabRange());
				}
				else
				{
					Insert(Dst, Members.GrabRange());
				}
				check(!Members.HasMore());
				break;
			}

			check(Members.PeekName() == GUE.CommonIds.Del);
			if (!Dst.IsEmpty())
			{
				Remove(Dst, Members.GrabRange());
			}
		}	
	}

	virtual bool DiffCustom(const void* InA, const void* InB) const override
	{
		const FScriptSet& A = *static_cast<const FScriptSet*>(InA);
		const FScriptSet& B = *static_cast<const FScriptSet*>(InB);

		if (A.NumUnchecked() != B.NumUnchecked())
		{
			return true;
		}

		if (A.NumUnchecked() > 0)
		{
			for (int32 IdxA = 0, MaxA = A.GetMaxIndex(); IdxA < MaxA; ++IdxA)
			{
				if (A.IsValidIndex(IdxA) && !HasElem(B, A.GetData(IdxA, Layout)))
				{
					return true;
				}
			}
		}

		return false;
	}
	
	// Load into empty set
	inline void Append(FScriptSet& Dst, FRangeLoadView Src) const
	{
		// There's no TScriptSparseArray::SetNumUninitialized() (yet), 
		// reserve using Empty() and add items one by one instead
		Dst.Empty(static_cast<int32>(Src.Num()), Layout);
		for (uint64 Idx = 0; Idx < Src.Num(); ++Idx)
		{
			Dst.AddUninitialized(Layout);
		}
		check(IsCompact(Dst));
		uint8* It = static_cast<uint8*>(Dst.GetData(0, Layout));
		SIZE_T Stride = GetStride();
		Base::InitCompactElems(It, Src.Num(), Stride);

		if constexpr (bLeafItems)
		{
			for (LeafType Leaf : CastAs<LeafType>(Src.AsLeaves()))
			{
				*reinterpret_cast<LeafType*>(It) = Leaf;
				It += Stride;
			}
		}
		else if constexpr (ItemKind == EPropertyKind::Range)
		{
			TConstArrayView<FRangeBinding> Inners = Base::GetInnerBindings();
			for (FRangeLoadView Range : Src.AsRanges())
			{
				LoadRange(It, Range, Inners);
				It += Stride;
			}
		}
		else
		{
			for (FStructLoadView Struct : Src.AsStructs())
			{
				LoadStruct(It, Struct);
				It += Stride;
			}
		}

		Base::Rehash(Dst);
	}

	
	inline void Insert(FScriptSet& Dst, FRangeLoadView Src) const requires(bLeafItems)
	{	
		for (LeafType Leaf : CastAs<LeafType>(Src.AsLeaves()))
		{
			if (!HasElem(Dst, &Leaf))
			{
				 void* Elem = Dst.GetData(Dst.AddUninitialized(Layout), Layout);
				 *static_cast<LeafType*>(Elem) = Leaf;
			}
		}

		Base::Rehash(Dst);
	}

	inline void* AddConstructed(FScriptSparseArray& Dst, int32& OutIdx) const
	{
		OutIdx = Dst.AddUninitialized(Layout.SparseArrayLayout);
		return Base::ConstructElem(Dst.GetData(OutIdx, Layout.SparseArrayLayout));
	}

	// Load structs or ranges into non-empty set
	inline void Insert(FScriptSet& Dst, FRangeLoadView Src) const
	{
		// Written to avoid FProperty::CopyCompleteValue_InContainer dependency
		// Items are loaded directly into sparse array and then removed if a duplicate existed

		FScriptSparseArray& DstItems = reinterpret_cast<FScriptSparseArray&>(Dst);
		const int32 OldNum = DstItems.NumUnchecked();
		int32 TmpIdx;
		void* Tmp = AddConstructed(DstItems, /* out*/ TmpIdx);
		bool bSkip = true;
		if constexpr (ItemKind == EPropertyKind::Range)
		{
			TConstArrayView<FRangeBinding> Inners = Base::GetInnerBindings();
			for (FRangeLoadView Range : Src.AsRanges())
			{
				LoadRange(Tmp, Range, Inners);
				bSkip = HasElem(Dst, Tmp);
				Tmp = bSkip ? Tmp : AddConstructed(DstItems, /* out*/ TmpIdx);
			}
		}
		else
		{
			for (FStructLoadView Struct : Src.AsStructs())
			{
				LoadStruct(Tmp, Struct);
				bSkip = HasElem(Dst, Tmp);
				Tmp = bSkip ? Tmp : AddConstructed(DstItems, /* out*/ TmpIdx);
			}
		}

		if (bSkip)
		{
			Base::DestructElem(Tmp);
			DstItems.RemoveAtUninitialized(Layout.SparseArrayLayout, TmpIdx, 1);
		}

		if (DstItems.NumUnchecked() != OldNum)
		{
			Base::Rehash(Dst);
		}
	}

	inline void Remove(FScriptSet& Dst, FRangeLoadView Src) const requires(bLeafItems)
	{
		for (LeafType Item : CastAs<LeafType>(Src.AsLeaves()))
		{
			RemoveElem(Dst, &Item);
		}
	}

	inline void Remove(FScriptSet& Dst, FRangeLoadView Src) const
	{
		TArray<uint8, TInlineAllocator<64>> Buffer;
		Buffer.SetNumUninitialized(ElementSize);
		void* Tmp = Base::ConstructElem(Buffer.GetData());

		if constexpr (ItemKind == EPropertyKind::Range)
		{
			TConstArrayView<FRangeBinding> Inners = Base::GetInnerBindings();
			for (FRangeLoadView Item : Src.AsRanges())
			{
				LoadRange(Tmp, Item, Inners);
				RemoveElem(Dst, Tmp);
			}
		}
		else
		{
			for (FStructLoadView Item : Src.AsStructs())
			{
				LoadStruct(Tmp, Item);
				RemoveElem(Dst, Tmp);
			}
		}

		Base::DestructElem(Tmp);
	}
	
	FTypedRange SaveDeltaRange(FSubSetIterator It, const FSaveContext& Ctx) const
	{
		FAnyRangeSaver Out(Ctx.Scratch, It.CountNum(), Base::BuiltItemSize);
		Base::SaveDeltaItems(Out, It, Ctx);
		return Out.Finalize(Base::MakeRangeSchema());
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

class FSetBindings
{
	TMap<FParameterBinding, FRangeBinding> RangeBindings;

	template<EPropertyKind ItemKind>
	IItemRangeBinding* BindNew(FSetProperty* Property, FMemberBinding Elem, FStructSchemaId Id)
	{
		// Todo: Ownership / memory leak
		TSetPropertyBinding<ItemKind>* Out = new TSetPropertyBinding<ItemKind>(Property, Elem);
		GUE.DeltaCustoms.BindStruct(Id, Id, {}, *Out);
		return Out;
	}

	IItemRangeBinding* DeltaBindNew(FSetProperty* Property, FMemberBinding Elem, FStructSchemaId Id)
	{
		switch (GetPropertyKind(Elem))
		{
		case EPropertyKind::Range:			return BindNew<EPropertyKind::Range>(Property, Elem, Id);
		case EPropertyKind::Struct:			return BindNew<EPropertyKind::Struct>(Property, Elem, Id);
		case EPropertyKind::Bool:			return BindNew<EPropertyKind::Bool>(Property, Elem, Id);
		case EPropertyKind::Integral8:		return BindNew<EPropertyKind::Integral8>(Property, Elem, Id);
		case EPropertyKind::Integral16:		return BindNew<EPropertyKind::Integral16>(Property, Elem, Id);
		case EPropertyKind::Integral32:		return BindNew<EPropertyKind::Integral32>(Property, Elem, Id);
		case EPropertyKind::Integral64:		return BindNew<EPropertyKind::Integral64>(Property, Elem, Id);
		case EPropertyKind::Float32:		return BindNew<EPropertyKind::Float32>(Property, Elem, Id);
		case EPropertyKind::Float64:		return BindNew<EPropertyKind::Float64>(Property, Elem, Id);
		default: check(false);				return nullptr;
		}
	}
public:

	FRangeBinding Bind(FSetProperty* Property, FMemberBinding Elem)
	{
		check(Elem.Offset == 0);
		if (const FRangeBinding* RangeBinding = RangeBindings.Find(FParameterBinding(Elem)))
		{
			return *RangeBinding;
		}

		// Index custom delta binding struct name
		FTypeId Params[1] = { Elem.IndexParameterName(GUE.Names) };
		FTypeId Type = { GUE.CommonIds.Core, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.CommonIds.Set, Params)) };
		FStructSchemaId Id = GUE.Names.IndexStruct(Type);
		FMemberId Members[2] = { GUE.CommonIds.Del, GUE.CommonIds.Add };

		// Todo: Ownership / memory leak
		GUE.Types.DeclareStruct(Id, Type, Members, EMemberPresence::AllowSparse);
		IItemRangeBinding* Out = DeltaBindNew(Property, Elem, Id);
		return RangeBindings.Emplace(Elem, FRangeBinding(*Out, DefaultSizeType));
	}
};
static FSetBindings GSets;

////////////////////////////////////////////////////////////////////////////////////////////////

enum class EMapFlags : uint32 { ConstructKey = 1, ConstructValue = 2, DestructKey = 4, DestructValue = 8 };

// Currently can't extract constructor/destructor function pointers from FProperty, which
// requires keeping FProperty* and prevents range binding reuse, @see AllocateMapBinding()
template<class ScriptMap, EMapFlags Flags>
struct TMapPropertyBinding : IItemRangeBinding
{
	static constexpr bool bConstructKey =		(uint32(Flags) & uint32(EMapFlags::ConstructKey)) != 0;
	static constexpr bool bConstructValue =		(uint32(Flags) & uint32(EMapFlags::ConstructValue)) != 0;
	static constexpr bool bDestructKey =		(uint32(Flags) & uint32(EMapFlags::DestructKey)) != 0;
	static constexpr bool bDestructValue =		(uint32(Flags) & uint32(EMapFlags::DestructValue)) != 0;

	const FScriptMapLayout Layout;
	FProperty* KeyProp;
	FProperty* ValueProp;

	TMapPropertyBinding(FMapProperty* Property)
	: Layout(Property->MapLayout)
	, KeyProp(Property->KeyProp)
	, ValueProp(Property->ValueProp)
	{}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		ReadSparseItems(/* out */ Ctx.Items, Ctx.Request.GetRange<FScriptSparseArray>(), Layout.SetLayout.SparseArrayLayout);
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		ScriptMap& Map = Ctx.Request.GetRange<ScriptMap>();

		if (Ctx.Request.IsFirstCall())
		{
			DestructItems(Map);

			int32 NewNum = static_cast<int32>(Ctx.Request.NumTotal());
			Map.Empty(NewNum, Layout);
			if (NewNum)
			{
				// Todo: Bug, mimic TSetPropertyBinding::MakeItems
				void* Data = AddConstructedItems(Map, NewNum);
				Ctx.Items.Set(Data, Ctx.Request.NumTotal(), ItemSize());
				Ctx.Items.RequestFinalCall();
			}
		}
		else
		{
			check(Ctx.Request.IsFinalCall());
			Map.Rehash(Layout, [this](const void* Src) { return KeyProp->GetValueTypeHash(Src); });		
		}
	}

	void* AddConstructedItems(ScriptMap& Map, const int32 Num) const
	{
		for (int32 Idx = 0; Idx < Num; ++Idx)
		{
			Map.AddUninitialized(Layout);
		}
		check(IsCompact(Map));

		uint8* Data = static_cast<uint8*>(Map.GetData(0, Layout));
		SIZE_T Stride = ItemSize();
		if constexpr (bConstructKey && bConstructValue == false)
		{
			FMemory::Memzero(Data, Stride * Num);
		}
		if constexpr (bConstructKey)
		{
			InitializeValues(KeyProp, Data, Num, Stride);
		}
		if constexpr (bConstructValue)
		{
			InitializeValues(ValueProp, Data + Layout.ValueOffset, Num, Stride);
		}

		return Data;
	}

	inline void DestructItems(ScriptMap& Map) const
	{
		if constexpr (bDestructKey || bDestructValue)
		{
			if (const int32 Num = Map.Num())
			{
				if (IsCompact(Map))
				{
					uint8* Data = static_cast<uint8*>(Map.GetData(0, Layout));
					if constexpr (bDestructKey)
					{
						DestroyValues(KeyProp, Data, Num, ItemSize());
					}
					if constexpr (bDestructValue)
					{
						DestroyValues(ValueProp, Data + Layout.ValueOffset, Num, ItemSize());
					}
				}
				else
				{
					for (int32 Idx = 0; Idx < Num; ++Idx)
					{
						uint8* Item = static_cast<uint8*>(Map.GetData(Idx, Layout));
						if constexpr (bDestructKey)
						{
							DestroyValue(KeyProp, Item);
						}
						if constexpr (bDestructValue)
						{
							DestroyValue(ValueProp, Item + Layout.ValueOffset);
						}
					}
				}
			}
		}
	}

	inline SIZE_T ItemSize() const { return Layout.SetLayout.SparseArrayLayout.Size; }
};

inline uint32 GetMapPropertyFlags(FProperty* Key, FProperty* Val)
{
	return	HasConstructor(Key) * static_cast<uint32>(EMapFlags::ConstructKey) |
			HasConstructor(Val) * static_cast<uint32>(EMapFlags::ConstructValue) |
			HasDestructor(Key) *  static_cast<uint32>(EMapFlags::DestructKey) |
			HasDestructor(Val) *  static_cast<uint32>(EMapFlags::DestructValue);
}

template<class ScriptMap>
inline IItemRangeBinding* AllocateBinding(FMapProperty* Property)
{
	switch (GetMapPropertyFlags(Property->KeyProp, Property->ValueProp))
	{
	case 0:		return new TMapPropertyBinding<ScriptMap, EMapFlags(0)>(Property);
	case 1:		return new TMapPropertyBinding<ScriptMap, EMapFlags(1)>(Property);
	case 2:		return new TMapPropertyBinding<ScriptMap, EMapFlags(2)>(Property);
	case 3:		return new TMapPropertyBinding<ScriptMap, EMapFlags(3)>(Property);
	case 4:		return new TMapPropertyBinding<ScriptMap, EMapFlags(4)>(Property);
	case 5:		return new TMapPropertyBinding<ScriptMap, EMapFlags(5)>(Property);
	case 6:		return new TMapPropertyBinding<ScriptMap, EMapFlags(6)>(Property);
	case 7:		return new TMapPropertyBinding<ScriptMap, EMapFlags(7)>(Property);
	case 8:		return new TMapPropertyBinding<ScriptMap, EMapFlags(8)>(Property);
	case 9:		return new TMapPropertyBinding<ScriptMap, EMapFlags(9)>(Property);
	case 10:	return new TMapPropertyBinding<ScriptMap, EMapFlags(10)>(Property);
	case 11:	return new TMapPropertyBinding<ScriptMap, EMapFlags(11)>(Property);
	case 12:	return new TMapPropertyBinding<ScriptMap, EMapFlags(12)>(Property);
	case 13:	return new TMapPropertyBinding<ScriptMap, EMapFlags(13)>(Property);
	case 14:	return new TMapPropertyBinding<ScriptMap, EMapFlags(14)>(Property);
	case 15:	return new TMapPropertyBinding<ScriptMap, EMapFlags(15)>(Property);
	default:	check(false);
	}
	return nullptr;
}

static FRangeBinding AllocateMapBinding(FMapProperty* Property)
{
	bool bFreezable = EnumHasAnyFlags(Property->MapFlags, EMapPropertyFlags::UsesMemoryImageAllocator);
	// Todo: Ownership / memory leak
	IItemRangeBinding* Leak = bFreezable ? AllocateBinding<FFreezableScriptMap>(Property) : AllocateBinding<FScriptMap>(Property);
	return FRangeBinding(*Leak, DefaultSizeType);
}

////////////////////////////////////////////////////////////////////////////////////////////////

class FPairBindings
{
	struct FPair
	{
		FMemberBinding KV[2];
		friend uint32 GetTypeHash(FPair In) { return HashCombineFast(HashSkipOffset(In.KV[0]), HashSkipOffset(In.KV[1])); };
		inline bool operator==(const FPair& O) const { return EqSkipOffset(KV[0], O.KV[0]) && EqSkipOffset(KV[1], O.KV[1]); }
	};

	TMap<FPair, FStructSchemaId>	Bindings;

	inline FStructSchemaId BindImpl(FPair Pair)
	{
		check(Pair.KV[0].Offset == 0 && Pair.KV[1].Offset > 0);
		if (const FStructSchemaId* Id = Bindings.Find(Pair))
		{
			return *Id;
		}

		// Index names
		FTypeId Params[2] = { Pair.KV[0].IndexParameterName(GUE.Names), Pair.KV[1].IndexParameterName(GUE.Names) };
		FTypeId Type = { GUE.CommonIds.Core, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.CommonIds.Pair, Params)) };
		FStructSchemaId Id = GUE.Names.IndexStruct(Type);
		FMemberId Members[2] = { GUE.CommonIds.Key, GUE.CommonIds.Value };

		// Todo: Ownership / memory leak
		GUE.Types.DeclareStruct(Id, Type, Members, EMemberPresence::RequireAll);
		GUE.Schemas.BindStruct(Id, Id, Pair.KV);

		Bindings.Emplace(Pair, Id);

		return Id;
	}
public:

	inline FMemberBinding Bind(FMemberBinding Key, FMemberBinding Value)
	{
		FMemberBinding Out(0);
		Out.InnermostSchema = BindImpl(FPair{Key, Value});
		Out.InnermostType = DefaultStructBindType;
		return Out;
	}
};

static FPairBindings GPairs;

//////////////////////////////////////////////////////////////////////////////////////////////

class FOptionalBindings
{
	TMap<FParameterBinding, FStructSchemaId>	Bindings;

	inline FStructSchemaId BindImpl(const FParameterBinding Value)
	{
		check(Value.Offset == 0);
		if (const FStructSchemaId* Id = Bindings.Find(Value))
		{
			return *Id;
		}

		// Index names
		FTypeId Params[1] = { Value.IndexParameterName(GUE.Names) };
		FTypeId Type = { GUE.CommonIds.Core, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.CommonIds.Optional, Params)) };
		FStructSchemaId Id = GUE.Names.IndexStruct(Type);
		FMemberId Members[1] = { GUE.CommonIds.Value };
		FMemberBinding Inners[1] = { Value };

		// Todo: Ownership / memory leak
		GUE.Types.DeclareStruct(Id, Type, Members, EMemberPresence::AllowSparse);
		GUE.Schemas.BindStruct(Id, Id, Inners);

		Bindings.Emplace(Value, Id);

		return Id;
	}
public:

	inline FMemberBinding Bind(FMemberBinding Value)
	{
		FMemberBinding Out(0);
		Out.InnermostSchema = BindImpl(static_cast<FParameterBinding>(Value));
		Out.InnermostType = DefaultStructBindType;
		return Out;
	}
};

static FOptionalBindings GOptionals;

//////////////////////////////////////////////////////////////////////////////////////////////
struct FStringBindings
{
	TStringBinding<FString>		TChrInstance;
	TStringBinding<FAnsiString>	AnsiInstance;
	TStringBinding<FUtf8String>	Utf8Instance;
	FRangeBinding				TChr{TChrInstance, DefaultSizeType};
	FRangeBinding				Ansi{AnsiInstance, DefaultSizeType};
	FRangeBinding				Utf8{Utf8Instance, DefaultSizeType};

	FMemberBinding				Bind(FProperty* Property, uint64 CastFlags) const
	{
		check(FMath::CountBits(CastFlags & StringMask) == 1);
		bool bTChr = HasAny<CASTCLASS_FStrProperty>(CastFlags);
		bool bAnsi = HasAny<CASTCLASS_FAnsiStrProperty>(CastFlags);
		const FRangeBinding& Binding = bTChr ? TChr : (bAnsi ? Ansi : Utf8);

		FMemberBinding Out(Property->GetOffset_ForInternal());
		Out.InnermostType = FMemberBindType(ReflectLeaf<char8_t>);
		Out.RangeBindings = MakeArrayView(&Binding, 1);
		return Out;
	}
};
static const FStringBindings GStrings;

////////////////////////////////////////////////////////////////////////////////////////////////

struct FStaticArrayBinding : IItemRangeBinding
{
	FStaticArrayBinding(uint32 InNum, uint32 InStride) : Num(InNum), Stride(InStride) {}

	uint32 Num;
	uint32 Stride;

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		Ctx.Items.SetAll({Ctx.Request.Range, Num}, Stride);
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		Ctx.Items.Set(&Ctx.Request.GetRange<uint8>(), Num, Stride);
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

class FPropertyBinder
{
public:
	FPropertyBinder(FStructSchemaId Id) : Owner(Id) {}

	void								BindMember(FProperty* Property) { Members.Emplace(BindProperty(Property)); }
	TConstArrayView<FMemberBinding>		GetMembers() const { return Members; }

private:
	const FStructSchemaId							Owner;
	TOptional<FScopeId>								OwnerScope;
	TOptional<EMemberPresence>						OwnerOccupancy;
	TPagedArray<FRangeBinding, 1024>				Ranges;
	TArray<FMemberBinding, TInlineAllocator<64>>	Members;

	TConstArrayView<FRangeBinding> AllocateRangeBindings(FRangeBinding Head, TConstArrayView<FRangeBinding> Tail)
	{
		if (Tail.Num() == 0)
		{
			return MakeArrayView(&Ranges.Add_GetRef(Head), 1);
		}
		
		// Ensure contiguous out range by padding up with dummy tail slice
		static constexpr uint32 PageMax = decltype(Ranges)::MaxPerPage();
		const int32 OutNum = 1 + Tail.Num();
		check(OutNum <= PageMax);
		const int32 NewPages = Align(Ranges.Num() + OutNum, PageMax) / PageMax;
		if (NewPages > Ranges.NumPages() && !Ranges.IsEmpty())
		{
			int32 NumPad = PageMax - Ranges.Num() % PageMax;
			Ranges.Append(Tail.Slice(0, NumPad));
			check(Ranges.Num() % PageMax == 0);
		}

		const FRangeBinding* OutData = &Ranges.Add_GetRef(Head);
		Ranges.Append(Tail);
		return MakeArrayView(OutData, OutNum);
	}

	static FMemberBinding Todo(FProperty* Property)
	{
		return FMemberBinding(Property->GetOffset_ForInternal());
	}

	FScopeId GetOwnerScope()
	{
		if (!OwnerScope)
		{
			FTypeId OwnerType = GUE.Names.Resolve(Owner);
			OwnerScope = GUE.Names.NestFlatScope(OwnerType.Scope, {OwnerType.Name.AsConcrete().Id});
		}

		return OwnerScope.GetValue();
	}

	EMemberPresence GetOwnerOccupancy()
	{
		if (!OwnerOccupancy)
		{
			OwnerOccupancy = GUE.Types.Get(Owner).Occupancy;
		}

		return OwnerOccupancy.GetValue();
	}

	inline FMemberBinding BindAsRange(FProperty* Property, FRangeBinding RangeBinding, FMemberBinding Inner)
	{
		FMemberBinding Out(Property->GetOffset_ForInternal());
		Out.InnermostType = Inner.InnermostType;
		Out.InnermostSchema = Inner.InnermostSchema;
		Out.RangeBindings = AllocateRangeBindings(RangeBinding, Inner.RangeBindings);
		return Out;
	}

	inline FMemberBinding BindAsStruct(FProperty* Property, FStructSchemaId Id)
	{
		FMemberBinding Out(Property->GetOffset_ForInternal());
		Out.InnermostSchema = Id;
		Out.InnermostType = DefaultStructBindType;
		return Out;
	}

	inline FMemberBinding BindAsStruct(FProperty* Property, UStruct* Struct)
	{
		check(Struct);
		FTypeId Type = IndexType(Struct);
		return BindAsStruct(Property, GUE.Names.IndexStruct(Type));
	}

	inline static FBitfieldBoolBindType MakeBitfieldBool(uint8 BitIdx)
	{
		return {EMemberKind::Leaf, ELeafBindType::BitfieldBool, BitIdx};
	}
	
	inline FMemberBinding BindBool(FBoolProperty* Property)
	{
		check(Property->GetByteOffset() == 0);
		FMemberBinding Out(Property->GetOffset_ForInternal());
		uint8 BitIdx = static_cast<uint8>(FMath::FloorLog2NonZero(Property->GetFieldMask()));
		FLeafBindType Type = Property->IsNativeBool()	? FLeafBindType(ELeafBindType::Bool, ELeafWidth::B8)
														: FLeafBindType(MakeBitfieldBool(BitIdx));
		Out.InnermostType = FMemberBindType(Type);
		return Out;
	}

	inline FMemberBinding BindEnum(FEnumProperty* Property)
	{
		FMemberBinding Out(Property->GetOffset_ForInternal());
		Out.InnermostSchema = GUE.Names.IndexEnum(IndexType(Property->GetEnum()));
		FUnpackedLeafType Leaf = {ELeafType::Enum, WidthOf(Property->GetElementSize())};
		Out.InnermostType = FMemberBindType(Leaf);
		return Out;
	}

	inline FLeafBindType BindByte(FByteProperty* Property, FOptionalSchemaId& OutEnumId)
	{
		if (const UEnum* Enum = Property->GetIntPropertyEnum())
		{
			OutEnumId = GUE.Names.IndexEnum(IndexType(Enum));
			return FLeafBindType(ELeafBindType::Enum, ELeafWidth::B8);
		}
		return FLeafBindType(ELeafBindType::IntU, ELeafWidth::B8);
	}

	inline FMemberBinding BindNumeric(FNumericProperty* Property, uint64 Flags)
	{
		FMemberBinding Out(Property->GetOffset_ForInternal());
		bool bFloat = HasAny<CASTCLASS_FFloatProperty | CASTCLASS_FDoubleProperty>(Flags);
		bool bIntS = HasAny<CASTCLASS_FInt8Property | CASTCLASS_FInt16Property | CASTCLASS_FIntProperty | CASTCLASS_FInt64Property>(Flags);
		if (HasAny<CASTCLASS_FByteProperty>(Flags))
		{
			FLeafBindType Leaf = BindByte(static_cast<FByteProperty*>(Property), /* out enum */ Out.InnermostSchema);
			Out.InnermostType = FMemberBindType(Leaf);
		}
		else
		{
			ELeafType Type = bFloat ? ELeafType::Float : (bIntS ? ELeafType::IntS : ELeafType::IntU);
			FUnpackedLeafType Leaf = {Type, WidthOf(Property->GetElementSize())};
			Out.InnermostType = FMemberBindType(Leaf);	
		}
		
		return Out;
	}
	
	inline FMemberBinding BindArray(FArrayProperty* Property)
	{
		return BindAsRange(Property, AllocateArrayBinding(Property), BindSingleProperty(Property->Inner));
	}
	inline FMemberBinding BindMap(FMapProperty* Property)
	{
		FMemberBinding PairBinding = GPairs.Bind(BindSingleProperty(Property->KeyProp), BindSingleProperty(Property->ValueProp));
		return BindAsRange(Property, AllocateMapBinding(Property), PairBinding);
	}
	inline FMemberBinding BindSet(FSetProperty* Property)
	{
		FMemberBinding ElemBinding = BindSingleProperty(Property->ElementProp);
		return BindAsRange(Property, GSets.Bind(Property, ElemBinding), ElemBinding);
	}
	inline FMemberBinding BindOptional(FOptionalProperty* Property)
	{
		return GOptionals.Bind(BindSingleProperty(Property->GetValueProperty()));
	}

	#if WITH_VERSE_VM
	inline FMemberBinding BindVValue(FVValueProperty* Property) { return Todo(Property); }
	inline FMemberBinding BindVRestValue(FVRestValueProperty* Property) { return Todo(Property); }
	#endif

	FMemberBinding BindSingleProperty(FProperty* Property)
	{
		uint64 Flags = Property->GetCastFlags();
		if (HasAny<LeafMask>(Flags))
		{
			if (HasAny<CASTCLASS_FNumericProperty>(Flags))
			{
				return BindNumeric(static_cast<FNumericProperty*>(Property), Flags);
			}
			return HasAny<CASTCLASS_FEnumProperty>(Flags)
				? BindEnum(static_cast<FEnumProperty*>(Property))
				: BindBool(static_cast<FBoolProperty*>(Property));
		}
		else if (HasAny<CommonStructMask>(Flags))
		{
			return BindAsStruct(Property, FlagsToCommonBindId(Flags & CommonStructMask));
		}
		else if (HasAny<StructuralMask>(Flags))
		{
			if (HasAny<CASTCLASS_FStructProperty>(Flags))
			{
				return BindAsStruct(Property, static_cast<FStructProperty*>(Property)->Struct);
			}
			return BindAsStruct(Property, HasAny<CASTCLASS_FDelegateProperty>(Flags) 
								? static_cast<FDelegateProperty*>(Property)->SignatureFunction
								: static_cast<FMulticastDelegateProperty*>(Property)->SignatureFunction);
		}
		else if (HasAny<ContainerMask>(Flags))
		{
			if (HasAny<CASTCLASS_FArrayProperty>(Flags))
			{
				return BindArray(static_cast<FArrayProperty*>(Property));
			}
			if (HasAny<CASTCLASS_FMapProperty>(Flags))
			{
				return BindMap(static_cast<FMapProperty*>(Property));
			}
			return HasAny<CASTCLASS_FSetProperty>(Flags)
				? BindSet(static_cast<FSetProperty*>(Property))
				: BindOptional(static_cast<FOptionalProperty*>(Property));
		}
		else if (HasAny<StringMask>(Flags))
		{
			return GStrings.Bind(Property, Flags);
		}
	#if WITH_VERSE_VM
		else if (HasAny<CASTCLASS_FVValueProperty | CASTCLASS_FVRestValueProperty>(Flags))
		{
			return HasAny<CASTCLASS_FEnumProperty>(Flags)
				? BindVValue(static_cast<FVValueProperty*>(Property))
				: BindVRestValue(static_cast<FVRestValueProperty*>(Property)); 
		}
	#endif

		checkf(false, TEXT("Unrecognized cast flags %llx in property %s"), Flags, *Property->GetNameCPP());
		return FMemberBinding(Property->GetOffset_ForInternal());
	}

	FTypeId MakeStaticArrayTypename(FName PropertyName)
	{
		return { GetOwnerScope(), GUE.Names.MakeTypename(PropertyName) };
	}

	FMemberBinding BindProperty(FProperty* Property)
	{
		FMemberBinding Out = BindSingleProperty(Property);
		if (Property->GetSize() == Property->GetElementSize())
		{
			return Out;
		}

		// Bind static array
		EMemberPresence Occupancy = GetOwnerOccupancy();
		uint32 TotalSize = static_cast<uint32>(Property->GetSize());
		uint32 ElementSize = static_cast<uint32>(Property->GetElementSize());
		uint32 ArrayDim = TotalSize / ElementSize;
		check(ArrayDim * ElementSize == TotalSize);
		if (Occupancy == EMemberPresence::RequireAll || ArrayDim > FStructDeclaration::MaxMembers)
		{
			// Create range binding that isn't delta-serializable
			//
			// Could generate nested numeral structs instead. Unsure if automatic
			// per-element delta serialization for massive arrays is desirable.
			//
			// To delta-serialize massive arrays, custom-bind the owning struct
			// and implement delta serialization manually

			// Todo: Ownership / memory leak
			const FStaticArrayBinding& ItemBinding = *new FStaticArrayBinding(ArrayDim, ElementSize);
			ERangeSizeType SizeType = ArrayDim < 256 ? ERangeSizeType::U8 : ((ArrayDim < 65536) ? ERangeSizeType::U16 : ERangeSizeType::U32);
			Out.RangeBindings =	AllocateRangeBindings(FRangeBinding(ItemBinding, SizeType), Out.RangeBindings);
		}
		else
		{
			// Create struct binding to allow delta serialization
			FTypeId StaticArrayType = MakeStaticArrayTypename(Property->GetFName());
			FStructSchemaId StaticArrayId = GUE.Names.IndexStruct(StaticArrayType);

			// Todo: Ownership
			GUE.Types.DeclareNumeralStruct(StaticArrayId, StaticArrayType, ArrayDim, Occupancy);

			TArray<FMemberBinding, TInlineAllocator<64>> Elements;
			Elements.Init(Out, ArrayDim);
			uint64 Offset = 0;
			for (FMemberBinding& Element : Elements)
			{
				Element.Offset = Offset;
				Offset += ElementSize;
			}
			GUE.Schemas.BindStruct(StaticArrayId, StaticArrayId, Elements);
			
			Out.InnermostType = DefaultStructBindType;
			Out.InnermostSchema = static_cast<FSchemaId>(StaticArrayId);
			Out.RangeBindings = {};
		}
	
		return Out;	
	}
};

void BindStruct(FStructSchemaId Id, UStruct* Struct)
{
	if (GUE.Customs.FindStruct(Id))
	{
		return;
	}

	FPropertyBinder Binder(Id);
	for (FProperty* Property = Struct->PropertyLink; Property; Property = Property->PropertyLinkNext)
	{
		Binder.BindMember(Property);
	}
	GUE.Schemas.BindStruct(Id, Id, Binder.GetMembers()); 
}

////////////////////////////////////////////////////////////////////////////////////////////////

static void BindInitialTypes()
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("BindPlainProps")))
	{
		return;
	}

	UE_LOG(LogInit, Display, TEXT("Binding types to PlainProps schemas"));

	TArray<FStructSchemaId> Ids;
	for (TObjectIterator<UField> It; It; ++It)
	{
		UObject* Object = *It; 
		if (UStruct* Struct = Cast<UStruct>(Object))
		{
			Ids.Add(DeclareStruct(Struct));
		}
		else if (UEnum* Enum = Cast<UEnum>(Object))
		{
			DeclareEnum(Enum);
		}	
	}

	const FStructSchemaId* IdIt = &Ids[0];
	for (TObjectIterator<UStruct> It; It; ++It)
	{
		BindStruct(*IdIt++, *It);
	}
	check(IdIt == &Ids[0] + Ids.Num());
}

static FDelegateHandle PreMainCallback = FCoreDelegates::OnCommandletPreMain.AddStatic(&BindInitialTypes);

} // namespace PlainProps::UE