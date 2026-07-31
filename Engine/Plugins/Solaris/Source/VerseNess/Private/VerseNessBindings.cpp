// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseNessBindings.h"
#include "VerseNessDynValueBindings.h"
#include "NessSpecify.h"
#include "NessSaveMember.h"
#include "NessLoadMember.h"
#include "NessUObjectBindingsInternal.h"
#include "Containers/Map.h"
#include "Misc/DefinePrivateMemberPtr.h"
#include "Misc/StructBuilder.h"
#include "Templates/Casts.h"
#include "UObject/DynamicallyTypedValue.h"
#include "PropertyReference.h"
#include "VerseFunction.h"

#if WITH_VERSE_BPVM
UE_DEFINE_PRIVATE_MEMBER_PTR(TObjectPtr<UObject>, GVerseFunctionSelfObject, FVerseFunction, SelfObject);
UE_DEFINE_PRIVATE_MEMBER_PTR(FName, GVerseFunctionName, FVerseFunction, FunctionName);
#endif

using namespace ::UE::Verse;

DEFINE_LOG_CATEGORY_STATIC(LogVerseNess, Log, All);

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////////////////////

// Adds a descriptor as a dynamically typed struct member whose per-instance id conveys the kind.
static void AddTypeDescriptorMember(FMemberBuilder& Dst, FMemberId Name, const FRuntimeType& Type, const FVerseRuntimeTypeIds& TypeIds, const FSaveContext& Ctx)
{
	const FDualStructId Id = TypeIds.DescriptorId(Type.Kind);
	const FRuntimeType* TypePtr = &Type;
	Dst.AddStruct(Name, Id, SaveStruct(&TypePtr, Id, Ctx));
}

static FRuntimeType* LoadTypeDescriptor(FMemberLoader& Members)
{
	FRuntimeType* Type = nullptr;
	LoadStruct(&Type, Members.GrabStruct());
	return Type;
}

////////////////////////////////////////////////////////////////////////////////////////////////

void FRuntimeTypeKindBinding::SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline, const FSaveContext& Ctx)
{
	using EKind = FRuntimeType::EKind;

	const FRuntimeType* Type = *static_cast<const FRuntimeType* const*>(Src);
	check(Type && Type->Kind == Kind);

	switch (Kind)
	{
	case EKind::Dynamic:
	case EKind::Logic:
	case EKind::Float:
	case EKind::Char8:
	case EKind::Char32:
	case EKind::Int64:
	case EKind::Rational:
	case EKind::String:
	case EKind::Class:
	case EKind::Object:
	case EKind::Function:
		// Irreducible kinds: the struct id alone identifies the type.
		break;
	case EKind::Reference:
		AddTypeDescriptorMember(Dst, GUE.Members.Type, static_cast<const FRuntimeTypeReference*>(Type)->GetValueType(), TypeIds, Ctx);
		break;
	case EKind::Array:
		AddTypeDescriptorMember(Dst, GUE.Members.Type, static_cast<const FRuntimeTypeArray*>(Type)->GetElementType(), TypeIds, Ctx);
		break;
	case EKind::Map:
	{
		const FRuntimeTypeMap* MapType = static_cast<const FRuntimeTypeMap*>(Type);
		AddTypeDescriptorMember(Dst, GUE.Members.Key, MapType->GetKeyType(), TypeIds, Ctx);
		AddTypeDescriptorMember(Dst, GUE.Members.Value, MapType->GetValueType(), TypeIds, Ctx);
		break;
	}
	default:
		checkf(false, TEXT("Cannot save Verse runtime type kind %u"), static_cast<__underlying_type(EKind)>(Kind));
		break;
	}
}

void FRuntimeTypeKindBinding::LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	using EKind = FRuntimeType::EKind;

	check(Method == ECustomLoadMethod::Assign);

	FMemberLoader Members(Src);

	FRuntimeType* Result = nullptr;
	switch (Kind)
	{
	case EKind::Dynamic:	Result = &FRuntimeTypeDynamic::Get(); break;
	case EKind::Logic:		Result = &FRuntimeTypeLogic::Get(); break;
	case EKind::Float:		Result = &FRuntimeTypeFloat::Get(); break;
	case EKind::Char8:		Result = &FRuntimeTypeChar8::Get(); break;
	case EKind::Char32:		Result = &FRuntimeTypeChar32::Get(); break;
	case EKind::Int64:		Result = &FRuntimeTypeInt64::Get(); break;
	case EKind::Rational:	Result = &FRuntimeTypeRational::Get(); break;
	case EKind::String:		Result = &FRuntimeTypeString::Get(); break;
	case EKind::Class:		Result = &FRuntimeTypeClass::Get(); break;
	case EKind::Object:		Result = &FRuntimeTypeObject::Get(); break;
#if WITH_VERSE_BPVM
	case EKind::Function:	Result = &FRuntimeTypeFunction::Get(); break;
#endif
	case EKind::Reference:
		if (FRuntimeType* ValueType = LoadTypeDescriptor(Members))
		{
			Result = &FRuntimeTypeReference::Get(*ValueType);
		}
		break;
	case EKind::Array:
		if (FRuntimeType* ElementType = LoadTypeDescriptor(Members))
		{
			Result = &FRuntimeTypeArray::Get(*ElementType);
		}
		break;
	case EKind::Map:
	{
		FRuntimeType* KeyType = LoadTypeDescriptor(Members);
		FRuntimeType* ValueType = LoadTypeDescriptor(Members);
		if (KeyType && ValueType)
		{
			Result = &FRuntimeTypeMap::Get(*KeyType, *ValueType);
		}
		break;
	}

	default:
		UE_LOG(LogVerseNess, Warning, TEXT("Cannot load Verse runtime type kind %u"), static_cast<uint32>(Kind));
		break;
	}

	*static_cast<FRuntimeType**>(Dst) = Result;
}

bool FRuntimeTypeKindBinding::DiffCustom(const void* A, const void* B, const FBindContext&) const
{
	// Runtime types are interned by the Get() factories, so pointer identity is type identity.
	return *static_cast<const FRuntimeType* const*>(A) != *static_cast<const FRuntimeType* const*>(B);
}

////////////////////////////////////////////////////////////////////////////////////////////////

// Maps a type to the struct id its self-contained payload saves with: the raw struct id
// irreducible kinds are bound at, wrapper ids for composite kinds - their raw memory carries no
// type info, so they save as manually built wrapper structs - the enumerator name struct for
// enums and the on-demand bound schema id for script structs.
static FBindId PayloadStructIdForType(const FRuntimeType& Type, const FVerseValueWrapperIds& WrapperIds)
{
	using EKind = FRuntimeType::EKind;

	switch (Type.Kind)
	{
	case EKind::Dynamic:		return GUE.VersePrimitiveIds.Dynamic;
	case EKind::Logic:			return GUE.VersePrimitiveIds.Logic;
	case EKind::Float:			return GUE.VersePrimitiveIds.Float;
	case EKind::Char8:			return GUE.VersePrimitiveIds.Char8;
	case EKind::Char32:			return GUE.VersePrimitiveIds.Char32;
	case EKind::Int64:			return GUE.VersePrimitiveIds.Int64;
	case EKind::Rational:		return GUE.VersePrimitiveIds.Rational;
	case EKind::String:			return GUE.VersePrimitiveIds.String;
	case EKind::Class:			return GUE.Structs.ClassPtr;
	case EKind::Object:			return GUE.Structs.ObjectPtr;
#if WITH_VERSE_BPVM
	case EKind::Function:		return GUE.VersePrimitiveIds.Function;
#endif
	// A reference holds raw in-memory pointers that can't be serialized, so it binds to the
	// existing FReferencePropertyBinding (empty save / null load), collapsing all referent
	// types to one struct.
	case EKind::Reference:		return GUE.VersePrimitiveIds.ReferencePropertyValue;
	case EKind::Array:
	case EKind::Map:			return WrapperIds.Items;
	default: break;
	}

	checkf(false, TEXT("Unhandled Verse value type kind %u"), static_cast<__underlying_type(FRuntimeType::EKind)>(Type.Kind));
	return FBindId{};
}

// A built payload struct together with the id identifying its saved schema.
struct FBuiltPayload
{
	FBindId Id;
	FBuiltStruct* Struct;
};

static FBuiltPayload SaveValuePayload(const FRuntimeType& Type, const void* Data, const FVerseValueWrapperIds& WrapperIds, const FSaveContext& Ctx);
static void LoadValuePayload(FRuntimeType& Type, void* Data, FStructLoadView Src);

// Fetches the declaration a wrapper struct saves with from the custom bindings registry, where
// FVerseRuntimeTypeBindingScope registered it.
static const FStructDeclaration& GetWrapperDeclaration(FBindId Id)
{
	const FStructDeclaration* Declaration = GUE.Customs.FindDeclaration(Id);
	check(Declaration);
	return *Declaration;
}

static FScriptMapLayout MakeMapLayout(const FRuntimeTypeMap& Type)
{
	return FScriptMap::GetScriptLayout(
		IntCastChecked<int32>(Type.GetKeyType().GetNumBytes()), Type.GetKeyType().GetMinAlignment(),
		IntCastChecked<int32>(Type.GetValueType().GetNumBytes()), Type.GetValueType().GetMinAlignment());
}

// Saves array elements as a range whose schema id is chosen per instance from the element kind,
// repeating no type descriptor since the outermost value's descriptor determines every depth.
static FTypedRange SaveArrayElements(const FRuntimeTypeArray& Type, const void* Data, const FVerseValueWrapperIds& WrapperIds, const FSaveContext& Ctx)
{
	const FRuntimeType& ElementType = Type.GetElementType();
	const uint32 ElementSize = IntCastChecked<uint32>(ElementType.GetNumBytes());
	const FBindId ElementId = PayloadStructIdForType(ElementType, WrapperIds);

	const FScriptArray* Array = static_cast<const FScriptArray*>(Data);
	const int32 Num = Array->Num();

	const FMemberSchema RangeSchema = MakeStructRangeSchema(DefaultRangeMax, ElementId);
	FTypedRange Out{ RangeSchema, nullptr };
	if (Num)
	{
		FStructRangeSaver Saver(Ctx.Scratch, static_cast<uint64>(Num));
		const uint8* ElementData = static_cast<const uint8*>(Array->GetData());
		for (int32 Idx = 0; Idx < Num; ++Idx)
		{
			Saver.AddItem(SaveValuePayload(ElementType, ElementData + Idx * ElementSize, WrapperIds, Ctx).Struct);
		}
		Out = Saver.Finalize(RangeSchema);
	}
	return Out;
}

// Saves map pairs in iteration order as a range of { Key: <payload>, Value: <payload> } structs.
static FTypedRange SaveMapPairs(const FRuntimeTypeMap& Type, const void* Data, const FVerseValueWrapperIds& WrapperIds, const FSaveContext& Ctx)
{
	const FScriptMapLayout Layout = MakeMapLayout(Type);
	const FScriptMap* Map = static_cast<const FScriptMap*>(Data);

	const FMemberSchema RangeSchema = MakeStructRangeSchema(DefaultRangeMax, FBindId(WrapperIds.MapPair));
	FTypedRange Out{ RangeSchema, nullptr };
	if (const int32 Num = Map->Num())
	{
		const FStructDeclaration& PairDeclaration = GetWrapperDeclaration(WrapperIds.MapPair);
		FStructRangeSaver Saver(Ctx.Scratch, static_cast<uint64>(Num));
		FMemberBuilder Pair;
		for (int32 Idx = 0, MaxIdx = Map->GetMaxIndex(); Idx != MaxIdx; ++Idx)
		{
			if (Map->IsValidIndex(Idx))
			{
				const uint8* PairData = static_cast<const uint8*>(Map->GetData(Idx, Layout));
				FBuiltPayload Key = SaveValuePayload(Type.GetKeyType(), PairData, WrapperIds, Ctx);
				Pair.AddStruct(GUE.Members.Key, Key.Id, Key.Struct);
				FBuiltPayload Value = SaveValuePayload(Type.GetValueType(), PairData + Layout.ValueOffset, WrapperIds, Ctx);
				Pair.AddStruct(GUE.Members.Value, Value.Id, Value.Struct);
				Saver.AddItem(Pair.BuildAndReset(Ctx.Scratch, PairDeclaration, GUE.Debug));
			}
		}
		Out = Saver.Finalize(RangeSchema);
	}
	return Out;
}

// Saves any value as a self-contained payload struct so composite kinds can nest each other.
static FBuiltPayload SaveValuePayload(const FRuntimeType& Type, const void* Data, const FVerseValueWrapperIds& WrapperIds, const FSaveContext& Ctx)
{
	using EKind = FRuntimeType::EKind;

	const FBindId Id = PayloadStructIdForType(Type, WrapperIds);
	switch (Type.Kind)
	{
	case EKind::Array:
	{
		FMemberBuilder Elements;
		Elements.AddRange(GUE.Members.Items, SaveArrayElements(static_cast<const FRuntimeTypeArray&>(Type), Data, WrapperIds, Ctx));
		return { Id, Elements.BuildAndReset(Ctx.Scratch, GetWrapperDeclaration(Id), GUE.Debug) };
	}
	case EKind::Map:
	{
		FMemberBuilder Pairs;
		Pairs.AddRange(GUE.Members.Items, SaveMapPairs(static_cast<const FRuntimeTypeMap&>(Type), Data, WrapperIds, Ctx));
		return { Id, Pairs.BuildAndReset(Ctx.Scratch, GetWrapperDeclaration(Id), GUE.Debug) };
	}
	default:
		// Irreducible kinds and script structs save through their bound struct schema.
		return { Id, SaveStruct(Data, Id, Ctx) };
	}
}

static void LoadArrayElements(const FRuntimeTypeArray& Type, void* Data, FMemberLoader& Members)
{
	FRuntimeType& ElementType = Type.GetElementType();
	const uint32 ElementSize = IntCastChecked<uint32>(ElementType.GetNumBytes());
	const uint32 ElementAlignment = ElementType.GetMinAlignment();

	FScriptArray* Array = static_cast<FScriptArray*>(Data);
	if (const int32 OldNum = Array->NumUnchecked())
	{
		uint8* OldData = static_cast<uint8*>(Array->GetData());
		for (int32 Idx = 0; Idx < OldNum; ++Idx)
		{
			ElementType.DestroyValue(OldData + Idx * ElementSize);
		}
		Array->Empty(0, ElementSize, ElementAlignment);
	}

	FRangeLoadView RangeView = Members.GrabRange();
	const int32 NewNum = IntCastChecked<int32>(RangeView.Num());
	if (NewNum == 0)
	{
		return;
	}

	Array->Add(NewNum, ElementSize, ElementAlignment);

	uint8* NewData = static_cast<uint8*>(Array->GetData());
	int32 Idx = 0;
	for (FStructLoadView ItemView : RangeView.AsStructs())
	{
		void* Slot = NewData + Idx * ElementSize;
		// Slot is uninitialized; default-construct first so the element
		// payload's assign-mode load sees a well-formed value.
		ElementType.InitializeValue(Slot);
		LoadValuePayload(ElementType, Slot, ItemView);
		++Idx;
	}
}

// Loads a payload struct saved by SaveValuePayload into a freshly initialized value. Composite
// kinds can't dispatch through LoadStruct - their raw memory carries no type info to load into -
// so their wrappers are walked directly, dispatching on the kind the loaded descriptor implies.
static void LoadValuePayload(FRuntimeType& Type, void* Data, FStructLoadView Src)
{
	using EKind = FRuntimeType::EKind;

	switch (Type.Kind)
	{
	case EKind::Array:
	{
		FMemberLoader Members(Src);
		LoadArrayElements(static_cast<FRuntimeTypeArray&>(Type), Data, Members);
		break;
	}
	case EKind::Map:
	{
		const FRuntimeTypeMap& MapType = static_cast<const FRuntimeTypeMap&>(Type);
		FRuntimeType& KeyType = MapType.GetKeyType();
		FRuntimeType& ValueType = MapType.GetValueType();
		const FScriptMapLayout Layout = MakeMapLayout(MapType);

		FScriptMap* Map = static_cast<FScriptMap*>(Data);
		if (Map->Num())
		{
			for (int32 Idx = 0, MaxIdx = Map->GetMaxIndex(); Idx != MaxIdx; ++Idx)
			{
				if (Map->IsValidIndex(Idx))
				{
					uint8* PairData = static_cast<uint8*>(Map->GetData(Idx, Layout));
					KeyType.DestroyValue(PairData);
					ValueType.DestroyValue(PairData + Layout.ValueOffset);
				}
			}
			Map->Empty(0, Layout);
		}

		FMemberLoader Members(Src);
		FRangeLoadView Pairs = Members.GrabRange();
		for (FStructLoadView PairView : Pairs.AsStructs())
		{
			const int32 Idx = Map->AddUninitialized(Layout);
			uint8* PairData = static_cast<uint8*>(Map->GetData(Idx, Layout));
			KeyType.InitializeValue(PairData);
			ValueType.InitializeValue(PairData + Layout.ValueOffset);
			FMemberLoader PairMembers(PairView);
			LoadValuePayload(KeyType, PairData, PairMembers.GrabStruct());
			LoadValuePayload(ValueType, PairData + Layout.ValueOffset, PairMembers.GrabStruct());
		}
		if (Map->Num())
		{
			Map->Rehash(Layout, [&KeyType](const void* Key) { return KeyType.GetValueHash(Key); });
		}
		break;
	}
	default:
		// Irreducible kinds and script structs dispatch on the saved struct id.
		LoadStruct(Data, Src);
		break;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

// Descriptor typenames are generated as "Type" + kind name, except Enumeration whose descriptor
// saves as "TypeEnum".
static FAnsiStringView DescriptorTypenameForKind(FRuntimeType::EKind Kind, FAnsiStringView GeneratedName)
{
	return Kind == FRuntimeType::EKind::Enumeration ? ANSITEXTVIEW("TypeEnum") : GeneratedName;
}

FVerseRuntimeTypeIds::FVerseRuntimeTypeIds(const FCommonScopeIds& Scopes, TIdIndexer<FSensitiveName>& Names)
: Kinds
  {
#define UE_VERSENESS_KIND_ID(Name) FDualStructId(Names.IndexStruct({ Scopes.VerseNative, Names.MakeTypename(DescriptorTypenameForKind(FRuntimeType::EKind::Name, "Type" #Name)) })),
	VERSE_ENUM_RUNTIME_TYPE_KINDS(UE_VERSENESS_KIND_ID)
#undef UE_VERSENESS_KIND_ID
  }
{}

FVerseValueWrapperIds::FVerseValueWrapperIds(const FCommonScopeIds& Scopes, TIdIndexer<FSensitiveName>& Names)
: Items(		Names.IndexStruct({ Scopes.VerseNative, Names.MakeTypename("Items") }))
, MapPair(		Names.IndexStruct({ Scopes.VerseNative, Names.MakeTypename("MapPair") }))
{}

// Declares the saved struct shape for one type kind: no members for irreducible kinds, nested
// dynamically typed descriptors for parametric kinds, or an object reference for struct/enum kinds.
static FStructDeclarationPtr DeclareDescriptorStruct(FRuntimeType::EKind Kind, FDualStructId Id)
{
	using EKind = FRuntimeType::EKind;

	switch (Kind)
	{
	case EKind::Dynamic:
	case EKind::Logic:
	case EKind::Float:
	case EKind::Char8:
	case EKind::Char32:
	case EKind::Int64:
	case EKind::Rational:
	case EKind::String:
	case EKind::Class:
	case EKind::Object:
	case EKind::Function:
		return Declare({ Id, NoId, 0, EMemberPresence::RequireAll, {}, {} });
	case EKind::Option:
	case EKind::Reference:
	case EKind::Array:
		return Declare(FSoleMemberSpec(Id, GUE.Members.Type, FMemberSpec(SpecDynamicStruct)));
	case EKind::Map:
		return Declare({ Id, NoId, 0, EMemberPresence::RequireAll,
						 { GUE.Members.Key, GUE.Members.Value },
						 { FMemberSpec(SpecDynamicStruct), FMemberSpec(SpecDynamicStruct) } });
	case EKind::Tuple:
		return Declare(FSoleMemberSpec(Id, GUE.Members.Params, DefaultRangeOf(FMemberSpec(SpecDynamicStruct))));
	case EKind::Struct:
	case EKind::Enumeration:
		return Declare(FSoleMemberSpec(Id, GUE.Members.Object, FMemberSpec(FDeclId(GUE.Structs.ObjectPtr))));
	}

	checkf(false, TEXT("Unknown Verse runtime type kind %u"), static_cast<__underlying_type(FRuntimeType::EKind)>(Kind));
	return FStructDeclarationPtr();
}

FVerseRuntimeTypeBindingScope::FVerseRuntimeTypeBindingScope(const FVerseRuntimeTypeIds& InTypeIds, const FVerseValueWrapperIds& InWrapperIds)
: TypeIds(InTypeIds)
, WrapperIds(InWrapperIds)
{
	for (FRuntimeTypeKindBinding& KindBinding : KindBindings)
	{
		const FDualStructId Id = TypeIds.DescriptorId(KindBinding.Kind);
		GUE.Customs.BindStruct(Id, KindBinding, DeclareDescriptorStruct(KindBinding.Kind, Id), {});
	}

	// Array and map payloads share one item range wrapper, declared type-erased; each saved
	// instance's range schema carries the actual item id - the element payload id for arrays and
	// MapPair for maps. Loading never dispatches on the wrapper id, only on the descriptor's kind.
	GUE.Customs.BindStruct(WrapperIds.Items, WrapperBinding,
		Declare(FSoleMemberSpec(WrapperIds.Items, GUE.Members.Items, DefaultRangeOf(FMemberSpec(SpecDynamicStruct)))), {});

	GUE.Customs.BindStruct(WrapperIds.MapPair, WrapperBinding,
		Declare({ WrapperIds.MapPair, NoId, 0, EMemberPresence::RequireAll,
				  { GUE.Members.Key, GUE.Members.Value },
				  { FMemberSpec(SpecDynamicStruct), FMemberSpec(SpecDynamicStruct) } }), {});

	// Finally bind FDynamicallyTypedValue itself.
	const FDualStructId DynamicId = GUE.VersePrimitiveIds.Dynamic;
	GUE.Customs.BindStruct(DynamicId, DynamicallyTypedValueBinding,
		Declare({ DynamicId, NoId, 0, EMemberPresence::AllowSparse,
				  { GUE.Members.Type, GUE.Members.Value },
				  { FMemberSpec(SpecDynamicStruct),				// Runtime type descriptor.
					FMemberSpec(SpecDynamicStruct) } }), {});	// Self-contained payload struct, see FValueWrapperBinding.
}

FVerseRuntimeTypeBindingScope::~FVerseRuntimeTypeBindingScope()
{
	GUE.Customs.DropStruct(GUE.VersePrimitiveIds.Dynamic);
	GUE.Customs.DropStruct(WrapperIds.MapPair);
	GUE.Customs.DropStruct(WrapperIds.Items);
	for (const FRuntimeTypeKindBinding& KindBinding : KindBindings)
	{
		GUE.Customs.DropStruct(TypeIds.DescriptorId(KindBinding.Kind));
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

#if WITH_VERSE_BPVM
FVerseFunctionBinding::FVerseFunctionBinding(TPropertySpecifier<2>& Out)
: MemberIds{GUE.Members.Object, GUE.Members.Function}
{
	Out.SetMembers(GUE.Structs.ObjectPtr, GUE.Structs.Name);
}

void FVerseFunctionBinding::Save(FMemberBuilder& Dst, const FVerseFunction& Src, const FVerseFunction* Default, const FSaveContext& Ctx) const
{
	if (!(Src.*GVerseFunctionName).IsNone())
	{
		// Todo: There is currently an issue where the FunctionName field of FVerseFunction
		// can be either mangled or unmangled. This is because FunctionName is mutable and
		// lazily resolved by FindFunction(). We can keep this consistent by calling IsValid
		// here so that the name we save is always mangled. However, FVerseFunction::FindFunction
		// will set the name to None when Find fails.
		//Src.IsValid();

		Dst.AddStruct(GUE.Members.Object, GUE.Structs.ObjectPtr, SaveStruct(&(Src.*GVerseFunctionSelfObject), GUE.Structs.ObjectPtr, Ctx));
		Dst.AddStruct(GUE.Members.Function, GUE.Structs.Name, SaveStruct(&(Src.*GVerseFunctionName), GUE.Structs.Name, Ctx));
	}
}

void FVerseFunctionBinding::Load(FVerseFunction& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	if (Members.HasMore())
	{
		LoadStruct(&(Dst.*GVerseFunctionSelfObject), Members.GrabStruct());
		LoadStruct(&(Dst.*GVerseFunctionName), Members.GrabStruct());
	}
	else
	{
		Dst.*GVerseFunctionSelfObject = nullptr;
		Dst.*GVerseFunctionName = NAME_None;
	}
}

bool FVerseFunctionBinding::Diff(const FVerseFunction& A, const FVerseFunction& B, const FBindContext&)
{
	return !(A == B);
}
#else // Verse VM
FVerseFunctionBinding::FVerseFunctionBinding(TPropertySpecifier<1>& Spec)
: MemberIds{GUE.Members.Value}
{
	Spec.Members[0] = SpecDynamicStruct;
}

void FVerseFunctionBinding::Save(FMemberBuilder& Dst, const FVerseFunction& Src, const FVerseFunction* Default, const FSaveContext& Ctx) const
{
	unimplemented();
}

void FVerseFunctionBinding::Load(FVerseFunction& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	unimplemented();
}

bool FVerseFunctionBinding::Diff(const FVerseFunction& A, const FVerseFunction& B, const FBindContext&)
{
	unimplemented();
	return false;
}
#endif // WITH_VERSE_BPVM

////////////////////////////////////////////////////////////////////////////////////////////////

FReferencePropertyBinding::FReferencePropertyBinding(TPropertySpecifier<1>& Spec)
: MemberIds{GUE.Members.Value}
{
	Spec.Members[0] = SpecDynamicStruct;
}

void FReferencePropertyBinding::Save(FMemberBuilder& Dst, const FReferencePropertyValue& Src, const FReferencePropertyValue* Default, const FSaveContext& Ctx) const
{
	// FReferencePropertyValue holds raw in-memory pointers that cannot be serialized.
	// A Verse coroutine should never be suspended while holding a live reference, so
	// this value must always be cleared to null before serialization.
	check(Src.Property == nullptr);
	check(Src.PropertyAddress == nullptr);
}

void FReferencePropertyBinding::Load(FReferencePropertyValue& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	// Always initialize to null on load — we don't care about raw pointers from a previous session.
	Dst = {};
}

bool FReferencePropertyBinding::Diff(const FReferencePropertyValue& A, const FReferencePropertyValue& B, const FBindContext&)
{
	return A.Property != B.Property || A.PropertyAddress != B.PropertyAddress;
}

////////////////////////////////////////////////////////////////////////////////////////////////

FVerseRationalBinding::FVerseRationalBinding(TPropertySpecifier<2>& Spec)
: MemberIds{ GUE.Members.Numerator, GUE.Members.Denominator }
{
	Spec.Members[0] = Specify<int64>();
	Spec.Members[1] = Specify<int64>();
}

void FVerseRationalBinding::Save(FMemberBuilder& Dst, const FVerseRational& Src, const FVerseRational*, const FSaveContext&) const
{
	// Store the raw numerator/denominator - no normalization on save.
	Dst.Add(MemberIds[0], Src.Numerator);
	Dst.Add(MemberIds[1], Src.Denominator);
}

void FVerseRationalBinding::Load(FVerseRational& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader Members(Src);
	Dst.Numerator = Members.GrabLeaf().As<int64>();
	Dst.Denominator = Members.GrabLeaf().As<int64>();
}

bool FVerseRationalBinding::Diff(const FVerseRational& A, const FVerseRational& B, const FBindContext&)
{
	// operator== reduces before comparing, so 1/2 and 2/4 do NOT diff.
	return A != B;
}

////////////////////////////////////////////////////////////////////////////////////////////////

void FDynamicallyTypedValueBinding::SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline, const FSaveContext& Ctx)
{
	const Type& Value = *static_cast<const Type*>(Src);
	const ::UE::FDynamicallyTypedValueType& ValueType = Value.GetType();
	if (&ValueType == &::UE::FDynamicallyTypedValue::NullType())
	{
		// Null values save no members at all.
		return;
	}

	// Todo: Currently, aside from the Null type, all remaining FDynamicallyTypedValueType sub-classes
	// are FRuntimeType classes. We might need to make this cast more robust in the future.
	const FRuntimeType& RuntimeType = static_cast<const FRuntimeType&>(ValueType);
	AddTypeDescriptorMember(Dst, GUE.Members.Type, RuntimeType, TypeIds, Ctx);

	FBuiltPayload Payload = SaveValuePayload(RuntimeType, Value.GetDataPointer(), WrapperIds, Ctx);
	Dst.AddStruct(GUE.Members.Value, Payload.Id, Payload.Struct);
}

void FDynamicallyTypedValueBinding::LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	check(Method == ECustomLoadMethod::Assign);

	Type& Value = *static_cast<Type*>(Dst);

	FMemberLoader Members(Src);
	if (!Members.HasMore())
	{
		Value.SetToNull();
		return;
	}

	FRuntimeType* RuntimeType = LoadTypeDescriptor(Members);
	if (!RuntimeType)
	{
		// The descriptor referenced a type that no longer resolves, e.g. a deleted struct or enum.
		Value.SetToNull();
		return;
	}

	Value.InitializeAsType(*RuntimeType);
	LoadValuePayload(*RuntimeType, Value.GetDataPointer(), Members.GrabStruct());
}

bool FDynamicallyTypedValueBinding::DiffCustom(const void* A, const void* B, const FBindContext& Ctx) const
{
	return Diff(*static_cast<const Type*>(A), *static_cast<const Type*>(B), Ctx);
}

bool FDynamicallyTypedValueBinding::Diff(const ::UE::FDynamicallyTypedValue& A, const ::UE::FDynamicallyTypedValue& B, const FBindContext&)
{
	return !FRuntimeTypeDynamic::Get().AreIdentical(&A, &B);
}

} // namespace UE::Ness
