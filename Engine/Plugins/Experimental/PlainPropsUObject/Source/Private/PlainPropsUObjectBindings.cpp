// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlainPropsUObjectRuntime.h"
#include "PlainPropsUeCoreBindings.h"
#include "Algo/Compare.h"
#include "Containers/PagedArray.h"
#include "Hash/xxhash.h"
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
, Pair(				Names.NameType("Pair"))
, Key(				Names.NameMember("Key"))
, Value(			Names.NameMember("Value"))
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


inline void InitializeValue(FProperty* Property, void* Item)
{
	((*Property).*GInitPropertyValue)(Item);
}

inline void InitializeValues(FProperty* Property, uint8* Items, int32 Num, SIZE_T Stride)
{
	if (Property)
	{
		for (uint8* It = Items, *End = Items + NumBytes(Num, Stride); It != End; It += Stride)
		{
			((*Property).*GInitPropertyValue)(It);
		}
	}
	else
	{
		FMemory::Memzero(Items, NumBytes(Num, Stride));
	}
}

inline void DestroyValue(FProperty* Property, void* Item)
{
	((*Property).*GDestroyPropertyValue)(Item);
}

inline void DestroyValues(FProperty* Property, uint8* Items, int32 Num, SIZE_T Stride)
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
		InitializeValues(Info.bConstructor ? Inner : nullptr, Items, Num, Info.ItemSize);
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
		Leaves.Copy<Type, Width>(Array.GetData(), NumBytes(Array.Num()));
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

struct FSetBinding : IItemRangeBinding
{
	FProperty*					Element;
	const FScriptSetLayout		Layout;
	const bool					bDestruct;
	const bool					bConstruct;
	
	explicit FSetBinding(FSetProperty* In)
	: Element(In->ElementProp)
	, Layout(In->SetLayout)
	, bDestruct(HasDestructor(In->ElementProp))
	, bConstruct(HasConstructor(In->ElementProp))
	{}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		ReadSparseItems(/* out */ Ctx.Items, Ctx.Request.GetRange<FScriptSparseArray>(), Layout.SparseArrayLayout);
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		FScriptSet& Set = Ctx.Request.GetRange<FScriptSet>();
		const int32 NewNum = static_cast<int32>(Ctx.Request.NumTotal());
				
		if (Ctx.Request.IsFirstCall())
		{
			if (bDestruct && !Set.IsEmpty())
			{
				DestructItems(Set);
			}

			Set.Empty(NewNum, Layout);
			
			if (NewNum > 0)
			{
				// Todo: Add TScriptSparseArray::AppendUninitialized or SetNumUninitialized
				for (int32 Idx = 0; Idx < NewNum; ++Idx)
				{
					Set.AddUninitialized(Layout);
				}
				check(/* Set.IsCompact() */ Set.GetMaxIndex() == NewNum);

				uint8* Data = static_cast<uint8*>(Set.GetData(0, Layout));
				InitializeValues(bConstruct ? Element : nullptr, Data, NewNum, Layout.Size);

				Ctx.Items.Set(Data, Ctx.Request.NumTotal(), Layout.Size);
				Ctx.Items.RequestFinalCall();
			}
		}
		else
		{
			check(Ctx.Request.IsFinalCall());
			Set.Rehash(Layout, [this](const void* Src) { return Element->GetValueTypeHash(Src); });
		}
	}

	inline void DestructItems(FScriptSet& Set) const
	{
		if (IsCompact(Set))
		{
			uint8* Data = static_cast<uint8*>(Set.GetData(0, Layout));
			DestroyValues(Element, Data, Set.Num(), Layout.Size);
		}
		else
		{
			for (int32 Idx = 0, Num = Set.Num(); Idx < Num; ++Idx)
			{
				DestroyValue(Element, Set.GetData(Idx, Layout));
			}
		}
	}
};

static FRangeBinding AllocateSetBinding(FSetProperty* Property)
{
	// Todo: Ownership / memory leak
	return FRangeBinding(*new FSetBinding(Property), DefaultSizeType);
}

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
				void* Data = AddAndInitItems(Map, NewNum);
				Ctx.Items.Set(Data, Ctx.Request.NumTotal(), Layout.SetLayout.Size);
				Ctx.Items.RequestFinalCall();
			}
		}
		else
		{
			check(Ctx.Request.IsFinalCall());
			Map.Rehash(Layout, [this](const void* Src) { return KeyProp->GetValueTypeHash(Src); });		
		}
	}

	void* AddAndInitItems(ScriptMap& Map, const int32 Num) const
	{
		for (int32 Idx = 0; Idx < Num; ++Idx)
		{
			Map.AddUninitialized(Layout);
		}
		check(IsCompact(Map));

		uint8* Data = static_cast<uint8*>(Map.GetData(0, Layout));
		SIZE_T Stride = static_cast<SIZE_T>(Layout.SetLayout.Size);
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
						DestroyValues(KeyProp, Data, Num, Layout.SetLayout.Size);
					}
					if constexpr (bDestructValue)
					{
						DestroyValues(ValueProp, Data + Layout.ValueOffset, Num, Layout.SetLayout.Size);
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
	struct FValueBinding : FMemberBinding
	{
		friend uint32 GetTypeHash(FValueBinding In) { return HashSkipOffset(In); };
		inline bool operator==(FValueBinding O) const { return EqSkipOffset(*this, O); }
	};

	TMap<FValueBinding, FStructSchemaId>	Bindings;

	inline FStructSchemaId BindImpl(const FValueBinding Value)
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
		Out.InnermostSchema = BindImpl(static_cast<FValueBinding>(Value));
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
		return BindAsRange(Property, AllocateSetBinding(Property), BindSingleProperty(Property->ElementProp));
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