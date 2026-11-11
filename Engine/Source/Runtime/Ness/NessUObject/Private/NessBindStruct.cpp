// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBindStruct.h"

#include "NessBindArray.h"
#include "NessBindEnum.h"
#include "NessBindOverridableContainer.h"
#include "NessCastUE.h"
#include "NessLog.h"
#include "NessPropertyBindingFactories.h" // GUE.Factories
#include "NessUObjectBindingsInternal.h"
#include "NessVisitMember.h"
#include "Logging/StructuredLog.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/Object.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UnrealType.h"
#if WITH_VERSE_VM
#include "UObject/VerseStringProperty.h"
#include "UObject/VerseValueProperty.h"
#endif

namespace Ness::UE
{

////////////////////////////////////////////////////////////////////////////////////////////////

static FBindId FlagsToCommonBindId(uint64 MaskedCastFlags)
{
	switch (MaskedCastFlags)
	{
		case CASTCLASS_FNameProperty:								return GIds.Structs.Name;
		case CASTCLASS_FClassProperty | CASTCLASS_FObjectProperty:	return GIds.Structs.ClassPtr;
		case CASTCLASS_FObjectProperty:								return GIds.Structs.ObjectPtr;
		case CASTCLASS_FWeakObjectProperty:							return GIds.Structs.WeakObjectPtr;
		case CASTCLASS_FSoftObjectProperty:							return GIds.Structs.SoftObjectPtr;
		case CASTCLASS_FLazyObjectProperty:							return GIds.Structs.LazyObjectPtr;
		case CASTCLASS_FDelegateProperty:							return GIds.Structs.Delegate;
		case CASTCLASS_FMulticastInlineDelegateProperty:			return GIds.Structs.MulticastInlineDelegate;
		case CASTCLASS_FTextProperty:								return GIds.Structs.Text;
		case CASTCLASS_FFieldPathProperty:							return GIds.Structs.FieldPath;
		default:													break; // error
	}

	check(MaskedCastFlags); // @pre violated
	check((MaskedCastFlags & CommonStructMask) == MaskedCastFlags); // @pre violated
	checkf(FMath::CountBits64(MaskedCastFlags) == 1, TEXT("Masked CASTCLASS flags %llx match more than one common property type"), MaskedCastFlags);
	check(false); // Mismatch between this function and CommonStructMask
	return {};
}

////////////////////////////////////////////////////////////////////////////////////////////////

class FPropertyBinder
{
public:
	FPropertyBinder(FBindId Id, EMemberPresence InOccupancy)
	: Owner(Id)
	, Occupancy(InOccupancy)
	{}

	void											BindSuper(FDeclId SuperId);
	void											BindMember(FProperty* Property);
	void											Interlace(TConstArrayView<FAuxMember> Members);
	TConstArrayView<FMemberBinding>					GetMembers() const { return Members; }
	TConstArrayView<EPropertyFlags>					GetMembersFlags() const { return MemberFlags; }

	FStructDeclarationPtr							Declare() const;

	// Only true for noexport UScriptStruct with STRUCT_Immutable | STRUCT_Atomic flags
	bool											IsDense() { return Occupancy == EMemberPresence::RequireAll; }

private:
	const FBindId									Owner;
	FOptionalDeclId									Super;
	TOptional<FScopeId>								OwnerScope;
	const EMemberPresence							Occupancy;
	TArray<FMemberId, TInlineAllocator<64>>			Names;
	TArray<FMemberBinding, TInlineAllocator<64>>	Members;
	TArray<FMemberSpec, TInlineAllocator<64>>		Specs;
	TArray<EPropertyFlags, TInlineAllocator<64>>	MemberFlags;

	// BPVM only?
	const FName										VerseFunctionProperty{"VerseFunctionProperty"};
	const FName										VerseDynamicProperty{"VerseDynamicProperty"};
	const FName										ReferenceProperty{"ReferenceProperty"}; // Verse reference + FProperty*

	static FMemberBinding Todo(FProperty* Property)
	{
		return FMemberBinding(Property->GetOffset_ForInternal());
	}

	FScopeId GetOwnerScope()
	{
		if (!OwnerScope)
		{
			FType OwnerType = GIds.Indexer.Resolve(Owner);
			OwnerScope = GIds.Indexer.NestFlatScope(OwnerType.Scope, {OwnerType.Name.AsConcrete().Id});
		}

		return OwnerScope.GetValue();
	}

	inline FMemberBinding BindAsRange(FProperty* Property, FRangeBinding RangeBinding, FMemberBinding Inner)
	{
		if (Inner.InnermostType.IsLeaf() && Inner.InnermostType.AsLeaf().Bind.Type == ELeafBindType::BitfieldBool)
		{
			UE_LOGFMT(LogNessUObject, Warning,
				"Property '{Property}' in '{Owner}' is a '{Container}' of bitfield bools, which make no sense. Binding as range of bools.",
				Property->GetFName(), *Property->GetOwnerStruct()->GetPathName(), GIds.Debug.Print(RangeBinding.GetBindName()));
			Inner.InnermostType = FMemberBindType(ReflectArithmetic<bool>);
		}

		FMemberBinding Out(Property->GetOffset_ForInternal());
		Out.InnermostType = Inner.InnermostType;
		Out.InnermostId = Inner.InnermostId;
		Out.RangeBindings = GUE.Factories->BindScratch.Clone(RangeBinding, Inner.RangeBindings);
		return Out;
	}

	inline FMemberBinding BindAsStruct(FProperty* Property, FBindId Id)
	{
		FMemberBinding Out(Property->GetOffset_ForInternal());
		Out.InnermostId = FInnerId(Id);
		Out.InnermostType = DefaultStructBindType;
		return Out;
	}

	inline FMemberBinding BindAsStruct(FProperty* Property, UScriptStruct* Struct)
	{
		const FType Type = IndexType(GetEffectiveStruct(Struct));
		const FBindId BindId = GIds.Indexer.IndexBindId(Type);
		return BindAsStruct(Property, BindId);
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
		FEnumId Id = GIds.Indexer.IndexEnum(IndexType(Property->GetEnum()));
		Out.InnermostId = FInnerId(Id);
		FUnpackedLeafType Leaf = {ELeafType::Enum, WidthOfEnum(Property->GetEnum())};
		Out.InnermostType = FMemberBindType(Leaf);
		return Out;
	}

	inline FLeafBindType BindByte(FByteProperty* Property, FOptionalInnerId& OutEnumId)
	{
		if (const UEnum* Enum = Property->GetIntPropertyEnum())
		{
			OutEnumId = FInnerId(GIds.Indexer.IndexEnum(IndexType(Enum)));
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
			FLeafBindType Leaf = BindByte(static_cast<FByteProperty*>(Property), /* out enum */ Out.InnermostId);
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
		FMemberBinding Inner = BindSingleProperty(Property->Inner);

		const bool bIsOverridable = Property->HasAnyPropertyFlags(CPF_ExperimentalOverridableLogic)
			&& Property->Inner->IsA<FObjectProperty>();

		if (bIsOverridable)
		{
			return BindAsStruct(Property, GUE.Factories->OverridableArrays.Bind(Property, Inner));
		}
		else
		{
			return BindAsRange(Property, GUE.Factories->Arrays.RangeBind(Property), Inner);
		}
	}
	inline FMemberBinding BindMap(FMapProperty* Property)
	{
		FMemberBinding Key = BindSingleProperty(Property->KeyProp);
		FMemberBinding Value = BindSingleProperty(Property->ValueProp);
		FMemberBinding Pair = GUE.Factories->Pairs.Bind(Key, Value);
		FBindId PairId = Pair.InnermostId.Get().AsStructBindId();

		const bool bIsOverridable = Property->HasAnyPropertyFlags(CPF_ExperimentalOverridableLogic);
		FBindId BoundId = bIsOverridable	? GUE.Factories->OverridableMaps.Bind(Property, PairId, {Key, Value, Pair})
											: GUE.Factories->Maps.Bind(Property, PairId, {Key, Value, Pair});
		return BindAsStruct(Property, BoundId);
	}
	inline FMemberBinding BindSet(FSetProperty* Property)
	{
		FMemberBinding Elem = BindSingleProperty(Property->ElementProp);
		return BindAsStruct(Property, GUE.Factories->Sets.Bind(Property, Elem));
	}
	inline FMemberBinding BindOptional(FOptionalProperty* Property)
	{
		FProperty* InnerProp = Property->GetValueProperty();
		FMemberBinding Inner = BindSingleProperty(InnerProp);
		return BindAsRange(Property, GUE.Factories->Optionals.Bind(InnerProp, Inner), Inner);
	}

	#if WITH_VERSE_VM
	inline FMemberBinding BindVValue(FVValueProperty* Property) { return Todo(Property); }
	inline FMemberBinding BindVRestValue(FVRestValueProperty* Property) { return Todo(Property); }
	#endif

	FMemberBinding BindSingleProperty(FProperty* Property)
	{
		FName PropertyTypename = Property->GetClass()->GetFName();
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
		else if (HasAny<CASTCLASS_FStructProperty>(Flags))
		{
			return BindAsStruct(Property, static_cast<FStructProperty*>(Property)->Struct);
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
			return GUE.Factories->Strings.Bind(Property, Flags);
		}
		else if (HasAny<MiscMask>(Flags))
		{
			FBindId BindId = HasAny<CASTCLASS_FInterfaceProperty>(Flags)
				? GUE.Factories->Interfaces.Bind(static_cast<FInterfaceProperty*>(Property))
				: GUE.Factories->SparseDelegates.Bind(Owner, static_cast<FMulticastSparseDelegateProperty*>(Property));
			return BindAsStruct(Property, BindId);
		}
#if WITH_VERSE_VM
		else if (HasAny<CASTCLASS_FVValueProperty | CASTCLASS_FVRestValueProperty>(Flags))
		{
			return HasAny<CASTCLASS_FVValueProperty>(Flags)
				? BindVValue(static_cast<FVValueProperty*>(Property))
				: BindVRestValue(static_cast<FVRestValueProperty*>(Property));
		}
#else // Verse BPVM
		else
		{
			if (PropertyTypename == VerseFunctionProperty) // FVerseFunctionProperty
			{
				return BindAsStruct(Property, GIds.VersePrimitiveIds.Function);
			}
			else if (PropertyTypename == VerseDynamicProperty) // FVerseDynamicProperty
			{
				return BindAsStruct(Property, GIds.VersePrimitiveIds.Dynamic);
			}
			else if (PropertyTypename == ReferenceProperty) // FReferenceProperty
			{
				return BindAsStruct(Property, GIds.VersePrimitiveIds.ReferencePropertyValue);
			}
		}
#endif

		checkf(false, TEXT("Unrecognized class cast flags %llx in %s %s"), Flags, *PropertyTypename.ToString(), *Property->GetNameCPP());
		return FMemberBinding(Property->GetOffset_ForInternal());
	}

	FMemberBinding BindProperty(FProperty* Property)
	{
		FMemberBinding Out = BindSingleProperty(Property);
		if (Property->GetSize() == Property->GetElementSize())
		{
			return Out;
		}

		// Bind static array
		uint32 TotalSize = static_cast<uint32>(Property->GetSize());
		uint32 ElementSize = static_cast<uint32>(Property->GetElementSize());
		uint32 ArrayDim = TotalSize / ElementSize;
		check(ArrayDim * ElementSize == TotalSize);
		check(ArrayDim > 1);

		FMemberBinding Element = Out;
		Element.Offset = 0;
		FDualStructId StaticArrayId = GUE.Factories->Arrays.BindStaticArray(Element, ArrayDim, ElementSize);

		Out.InnermostType = DefaultStructBindType;
		Out.InnermostId = FInnerId(StaticArrayId);
		Out.RangeBindings = {};
		return Out;
	}
};

void FPropertyBinder::BindSuper(FDeclId SuperId)
{
	check(!IsDense());

	Super = SuperId;

	FMemberBinding Member;
	Member.InnermostType = SuperStructBindType;
	Member.InnermostId = FInnerId(SuperId);
	Members.Emplace(Member);
}

void FPropertyBinder::BindMember(FProperty* Property)
{
	Members.Emplace(BindProperty(Property));
	Specs.Emplace(ToSpec(Members.Last()));
	Names.Emplace(GIds.Indexer.NameMember(Property->GetFName()));
	MemberFlags.Emplace(Property->PropertyFlags);
}

FStructDeclarationPtr FPropertyBinder::Declare() const
{
	return Ness::Declare({LowerCast(Owner), Super, 0, Occupancy, Names, {Specs}});
}

////////////////////////////////////////////////////////////////////////////////////////////////

inline void BindMembers(FPropertyBinder& Out, const UStruct* Struct)
{
	for (FProperty* It = Struct->PropertyLink; It && It->GetOwner<UStruct>() == Struct; It = It->PropertyLinkNext)
	{
		if (ShouldBind(It))
		{
			Out.BindMember(It);
		}
	}
}

void BindMembers(FBindId Id, EMemberPresence Occupancy, FOptionalDeclId SuperId, TConstArrayView<const UStruct*> StructsToWalk)
{
	FPropertyBinder Binder(Id, Occupancy);
	if (SuperId)
	{
		Binder.BindSuper(SuperId.Get());
	}
	for (const UStruct* Struct : StructsToWalk)
	{
		BindMembers(/* out */ Binder, Struct);
	}

	GUE.Schemas.BindStruct(Id, Binder.GetMembers(), Binder.Declare());
	GUE.Metadata.BindMetadata(Id, Binder.GetMembersFlags());
}

////////////////////////////////////////////////////////////////////////////////////////////////

void UnbindArray(FStructMemberBinding MemberStruct, FArrayProperty* Prop)
{
	// Overridable Array
	check(Prop->HasAnyPropertyFlags(CPF_ExperimentalOverridableLogic));
	GUE.Factories->OverridableArrays.Unbind(MemberStruct.Id, Prop);
}

void UnbindArray(FRangeMemberBinding MemberRange, FArrayProperty* Prop)
{
	// Trivial / Non Trivial
	GUE.Factories->Arrays.RangeUnbind(MemberRange, Prop);
}

void UnbindSet(FStructMemberBinding MemberStruct, FSetProperty* Prop)
{
	GUE.Factories->Sets.Unbind(MemberStruct.Id, Prop);
}

void UnbindMember(FStructMemberBinding MemberStruct, FProperty* Prop);
void UnbindMember(FRangeMemberBinding Member, FProperty* Prop);

void UnbindPair(FBindId PairId, FMapProperty* Prop)
{
	FMemberVisitor It(GUE.Schemas.GetStruct(PairId));
	FProperty* InnerProps[2] = { Prop->KeyProp, Prop->ValueProp };
	for (FProperty* InnerProp : InnerProps)
	{
		switch (It.PeekKind())
		{
			case EMemberKind::Leaf:		It.SkipMember(); break;
			case EMemberKind::Range:	UnbindMember(It.GrabRange(), InnerProp); break;
			case EMemberKind::Struct:	UnbindMember(It.GrabStruct(), InnerProp); break;
		}
	}
	GUE.Factories->Pairs.Unbind(PairId);
}

void UnbindMap(FStructMemberBinding MemberStruct, FMapProperty* Prop)
{
	// Normal / Overridable
	FBindId PairId = Prop->HasAnyPropertyFlags(CPF_ExperimentalOverridableLogic)
		? GUE.Factories->OverridableMaps.Unbind(Prop, MemberStruct.Id)
		: GUE.Factories->Maps.Unbind(MemberStruct.Id);
	UnbindPair(PairId, Prop);
}

void UnbindOptional(FRangeMemberBinding MemberRange, FOptionalProperty* Prop)
{
	GUE.Factories->Optionals.Unbind(MemberRange, Prop->GetValueProperty());
}

void UnbindStaticArray(FBindId Id, FProperty* Prop)
{
	if (!Prop)
	{
		return;
	}
	uint32 TotalSize = static_cast<uint32>(Prop->GetSize());
	uint32 ElementSize = static_cast<uint32>(Prop->GetElementSize());
	uint32 ArrayDim = TotalSize / ElementSize;
	check(ArrayDim * ElementSize == TotalSize);
	check(ArrayDim > 1);

	// look up the static array schema
	const FSchemaBinding& Schema = GUE.Schemas.GetStruct(Id);
	FMemberVisitor It(Schema);
	check(It.PeekType().IsRange() == ArrayDim > FStructDeclaration::MaxMembers);
	switch (It.PeekKind())
	{
		case EMemberKind::Range:
		{
			FRangeMemberBinding Range = It.GrabRange();
			UnbindMember(Range, Prop);
			break;
		}
		case EMemberKind::Struct:
		{
			FStructMemberBinding Member = It.GrabStruct();
			UnbindMember(Member, Prop);
			break;
		}

	}
	GUE.Factories->Arrays.UnbindStaticArray(Id, ArrayDim, ElementSize);
}

static bool IsStaticArrayType(FType Type)
{
	if (Type.Name.IsParametric())
	{
		FParametricTypeView View = GIds.Indexer.Resolve(Type.Name.AsParametric());
		return View.Name && View.Name.Get() == GIds.Ranges.StaticArray;
	}
	return false;
}

void UnbindMember(FStructMemberBinding MemberStruct, FProperty* Prop)
{
	// Ignore Super type member
	if (MemberStruct.Type.IsSuper)
	{
		return;
	}

	FType PropType = GIds.Indexer.Resolve(MemberStruct.Id);
	if (IsStaticArrayType(PropType))
	{
		UnbindStaticArray(MemberStruct.Id, Prop);
		return;
	}

	// Todo: determine from binding
	uint64 Flags = Prop ? Prop->GetCastFlags() : 0;
	if (HasAny<ContainerMask>(Flags))
	{
		if (HasAny<CASTCLASS_FArrayProperty>(Flags))
		{
			UnbindArray(MemberStruct, static_cast<FArrayProperty*>(Prop));
		}
		else if (HasAny<CASTCLASS_FMapProperty>(Flags))
		{
			UnbindMap(MemberStruct, static_cast<FMapProperty*>(Prop));
		}
		else if (HasAny<CASTCLASS_FSetProperty>(Flags))
		{
			UnbindSet(MemberStruct, static_cast<FSetProperty*>(Prop));
		}
		// Optional should be bound as range
		check(!HasAny<CASTCLASS_FOptionalProperty>(Flags));
	}
	else if (HasAny<MiscMask>(Flags))
	{
		if (HasAny<CASTCLASS_FInterfaceProperty>(Flags))
		{
			GUE.Factories->Interfaces.Unbind(MemberStruct.Id);
		}
		else
		{
			GUE.Factories->SparseDelegates.Unbind(MemberStruct.Id);
		}
	}
	// Todo: Unbind Verse Prop if needed once implemented
	//else if (HasAny<CASTCLASS_FVValueProperty | CASTCLASS_FVRestValueProperty>(Flags))
}

void UnbindMember(FRangeMemberBinding Member, FProperty* Prop)
{
	FRangeBinding Binding = Member.RangeBindings[0];
	FMemberBindType InnerType = Member.InnerTypes[0];
	EMemberKind InnerKind = InnerType.GetKind();

	auto UnbindInner = [&Member, InnerKind](FProperty* InnerProp)
	{
		if (InnerKind == EMemberKind::Struct)
		{
			UnbindMember(GetInnerStruct(Member), InnerProp);
		}
		else if (InnerKind == EMemberKind::Range)
		{
			UnbindMember(GetInnerRange(Member), InnerProp);
		}
	};

	uint64 Flags = Prop ? Prop->GetCastFlags() : 0;
	// additional Prop check to quell static analysis
	if (Prop && HasAny<ContainerMask>(Flags))
	{
		if (HasAny<CASTCLASS_FArrayProperty>(Flags))
		{
			FArrayProperty* ArrayProp = static_cast<FArrayProperty*>(Prop);
			UnbindInner(ArrayProp->Inner);
			UnbindArray(Member, ArrayProp);
		}
		else if (HasAny<CASTCLASS_FOptionalProperty>(Flags))
		{
			FOptionalProperty* OptionalProp = static_cast<FOptionalProperty*>(Prop);
			UnbindInner(OptionalProp->GetValueProperty());
			UnbindOptional(Member, OptionalProp);
		}
		// Sets and maps are bound as structs
		check(!HasAny<CASTCLASS_FSetProperty | CASTCLASS_FMapProperty>(Flags));
	}
}

void UnbindMember(FMemberVisitor& It, FMemberId Name, const UStruct* Struct)
{
	switch (It.PeekKind())
	{
		case EMemberKind::Leaf:
			// Leaves can be ignored for unbinding
			It.SkipMember();
			break;
		case EMemberKind::Range:
		{
			FRangeMemberBinding Range = It.GrabRange();
			UnbindMember(Range, Struct->FindPropertyByName(GIds.Indexer.ResolveName(Name.Id).ToName()));
			break;
		}
		case EMemberKind::Struct:
		{
			FStructMemberBinding Member = It.GrabStruct();
			UnbindMember(Member, Struct->FindPropertyByName(GIds.Indexer.ResolveName(Name.Id).ToName()));
			break;
		}
	}
}

void UnbindMembers(const FSchemaBinding& Schema, const FStructDeclaration& Decl, const UStruct* Struct)
{
	FMemberVisitor It(Schema);

	if (Schema.HasSuper())
	{
		It.SkipMember();
	}

	for (FMemberId Name : Decl.GetMemberOrder())
	{
		check(It.HasMore());
		UnbindMember(It, Name, Struct);
	}
}

} // namespace Ness::UE
