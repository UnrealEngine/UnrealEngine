// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlainPropsUObjectRuntime.h"
#include "Containers/PagedArray.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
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
: CoreUObject(Names.MakeScope("/Script/CoreUObject"))
, Name(				Names.IndexStruct({CoreUObject, Names.MakeTypename("Name")}))
, Text(				Names.IndexStruct({CoreUObject, Names.MakeTypename("Text")}))
, FieldPath(		Names.IndexStruct({CoreUObject, Names.MakeTypename("FieldPath")}))
, SoftObjectPath(	Names.IndexStruct({CoreUObject, Names.MakeTypename("SoftObjectPath")}))
, ObjectPtr(		Names.IndexStruct({CoreUObject, Names.MakeTypename("ObjectPtr")}))
, WeakObjectPtr(	Names.IndexStruct({CoreUObject, Names.MakeTypename("WeakObjectPtr")}))
, LazyObjectPtr(	Names.IndexStruct({CoreUObject, Names.MakeTypename("LazyObjectPtr")}))
, SoftObjectPtr(	Names.IndexStruct({CoreUObject, Names.MakeTypename("SoftObjectPtr")}))
, ScriptInterface(	Names.IndexStruct({CoreUObject, Names.MakeTypename("ScriptInterface")}))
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

static FTypeId IndexType(const UField* Field)
{	
	FTypenameId Name = GUE.Names.MakeTypename(Field->GetFName());
	
	// This wouldn't be needed in an intrusive or cached solution
	TArray<FFlatScopeId, TInlineAllocator<64>> ReversedOuters;
	for (const UObject* Outer = Field->GetOuter(); Outer; Outer = Outer->GetOuter())
	{
		ReversedOuters.Add(GUE.Names.MakeScope(Outer->GetFName()));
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

struct FStaticArrayItemBinding : IItemRangeBinding
{
	FStaticArrayItemBinding(uint32 InNum, uint32 InStride) : Num(InNum), Stride(InStride) {}

	uint32 Num;
	uint32 Stride;

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		Ctx.Items.SetAll({Ctx.Request.Range, Num}, Stride);
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override {}
};


////////////////////////////////////////////////////////////////////////////////////////////////

static constexpr uint64 BindAsStructMask = 
	CASTCLASS_FNameProperty | CASTCLASS_FTextProperty | CASTCLASS_FInterfaceProperty | CASTCLASS_FFieldPathProperty |
	CASTCLASS_FObjectProperty | CASTCLASS_FWeakObjectProperty | CASTCLASS_FSoftObjectProperty | CASTCLASS_FLazyObjectProperty;

static FStructSchemaId CastFlagsToStructBindId(uint64 MaskedCastFlags)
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
	check((MaskedCastFlags & BindAsStructMask) == MaskedCastFlags); // @pre violated
	checkf(FMath::CountBits(MaskedCastFlags) == 1, TEXT("Masked CASTCLASS flags %llx match more than one property type"), MaskedCastFlags);
	check(false); // Mismatch between this function and BindAsStructMask
	return {};
}

////////////////////////////////////////////////////////////////////////////////////////////////

static void BindStruct(FStructSchemaId Id, UStruct* Struct);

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
		
		// Ensure contiguous range by skipping last items in page
		static constexpr uint32 PageMax = decltype(Ranges)::MaxPerPage();
		const int32 OutNum = 1 + Tail.Num();
		check(OutNum <= PageMax);
		if (Ranges.NumPages() != (Ranges.Num() + Tail.Num()) % PageMax)
		{
			int32 NumPad = Ranges.MaxPerPage() - Ranges.Num() % PageMax;
			Ranges.Append(Tail.Slice(0, NumPad));
			check(Ranges.Num() % PageMax == 0);
		}

		const FRangeBinding* OutData = &Ranges.Add_GetRef(Head);
		Ranges.Append(Tail);
		return MakeArrayView(OutData, OutNum);
	}

	template<uint64 Mask>
	static bool HasAny(uint64 Flags)
	{
		return (Mask & Flags) != 0;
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

	inline FMemberBinding BindStruct(FStructProperty* Property)	const { return Todo(Property); }
	inline FMemberBinding BindDelegate(FDelegateProperty* Property) { return Todo(Property); }
	inline FMemberBinding BindMulticastDelegate(FMulticastDelegateProperty* Property) { return Todo(Property); }

	inline FMemberBinding BindArray(FArrayProperty* Property) { return Todo(Property); }
	inline FMemberBinding BindMap(FMapProperty* Property) { return Todo(Property); }
	inline FMemberBinding BindSet(FSetProperty* Property) { return Todo(Property); }
	inline FMemberBinding BindOptional(FOptionalProperty* Property) { return Todo(Property); }

	template<typename StrProperty>
	inline FMemberBinding BindStr(StrProperty* Property) { return Todo(Property); }

	#if WITH_VERSE_VM
	inline FMemberBinding BindVValue(FVRestValueProperty* Property) { return Todo(Property); }
	inline FMemberBinding BindVRestValue(FVRestValueProperty* Property) { return Todo(Property); }
	#endif

	inline FMemberBinding BindAsStruct(FProperty* Property, FStructSchemaId Id)
	{
		FMemberBinding Out(Property->GetOffset_ForInternal());
		Out.InnermostSchema = Id;
		Out.InnermostType = DefaultStructBindType;
		return Out;
	}

	FMemberBinding BindSingleProperty(FProperty* Property)
	{
		constexpr uint64 LeafMask = CASTCLASS_FNumericProperty | CASTCLASS_FEnumProperty| CASTCLASS_FBoolProperty;
		constexpr uint64 ContainerMask = CASTCLASS_FArrayProperty | CASTCLASS_FSetProperty| CASTCLASS_FMapProperty  | CASTCLASS_FOptionalProperty;
		constexpr uint64 StructuralMask = CASTCLASS_FStructProperty | CASTCLASS_FDelegateProperty | CASTCLASS_FMulticastDelegateProperty;
		constexpr uint64 StringMask = CASTCLASS_FStrProperty | CASTCLASS_FUtf8StrProperty | CASTCLASS_FAnsiStrProperty;

		uint64 Flags = Property->GetCastFlags();
		if (HasAny<BindAsStructMask>(Flags))
		{
			return BindAsStruct(Property, CastFlagsToStructBindId(Flags & BindAsStructMask));
		}
		else if (HasAny<LeafMask>(Flags))
		{
			if (HasAny<CASTCLASS_FNumericProperty>(Flags))
			{
				return BindNumeric(static_cast<FNumericProperty*>(Property), Flags);
			}
			return HasAny<CASTCLASS_FEnumProperty>(Flags)
				? BindEnum(static_cast<FEnumProperty*>(Property))
				: BindBool(static_cast<FBoolProperty*>(Property));
		}
		else if (HasAny<StructuralMask>(Flags))
		{
			if (HasAny<CASTCLASS_FStructProperty>(Flags))
			{
				return BindStruct(static_cast<FStructProperty*>(Property));
			}
			return HasAny<CASTCLASS_FDelegateProperty>(Flags)
				? BindDelegate(static_cast<FDelegateProperty*>(Property))
				: BindMulticastDelegate(static_cast<FMulticastDelegateProperty*>(Property));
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
			if (HasAny<CASTCLASS_FStrProperty>(Flags))
			{
				return BindStr(static_cast<FStrProperty*>(Property));
			}
		
			return HasAny<CASTCLASS_FAnsiStrProperty>(Flags)
				? BindStr(static_cast<FAnsiStrProperty*>(Property))
				: BindStr(static_cast<FUtf8StrProperty*>(Property));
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
			const FStaticArrayItemBinding& ItemBinding = *new FStaticArrayItemBinding(ArrayDim, ElementSize);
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