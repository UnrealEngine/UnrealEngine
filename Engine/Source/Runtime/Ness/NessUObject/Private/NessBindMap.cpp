// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBindMap.h"
#include "NessBindOverridableContainer.h"
#include "UObject/UnrealType.h"

namespace UE::Ness
{

FMapBindings::~FMapBindings() = default;

namespace
{

template<EPropertyKind KeyKind, EPropertyKind ValueKind>
FRefCountedItemRangeBinding* New3(FMapProperty* Property, FMapMemberBindings Members, const FSplitStructId* BothMap, TConstArrayView<FInnerStruct> Inners, FRefCountedCustomBinding** OutCustom)
{
	if (BothMap == nullptr) // Freezable maps aren't delta serialized
	{
		return new TMapPropertyItemBinding<FFreezableScriptMap, KeyKind, ValueKind>(Property);
	}

	TMapPropertyCustomBinding<KeyKind, ValueKind>* Out = nullptr;
	if (Property->HasAnyPropertyFlags(CPF_ExperimentalOverridableLogic))
	{
		auto Binding = new TOverridableMapBinding<KeyKind, ValueKind>(Property, Members);
		GUE.Customs.BindStruct(BothMap->BindId, *Binding, Binding->Declare(BothMap->DeclId), Inners);
		Out = Binding;
	}
	else
	{
		Out = new TMapPropertyCustomBinding<KeyKind, ValueKind>(Property, Members);
		GUE.Customs.BindStruct(BothMap->BindId, *Out, Out->Declare(BothMap->DeclId), Inners);
		GUE.Defaults.BindZeroes(BothMap->BindId, Property->GetElementSize(), Property->GetMinAlignment());
	}

	*OutCustom = Out;
	return Out;
}

template<EPropertyKind KeyKind>
FRefCountedItemRangeBinding* New2(FMapProperty* Property, FMapMemberBindings Members, const FSplitStructId* BothMap, TConstArrayView<FInnerStruct> Inners, FRefCountedCustomBinding** OutCustom)
{
	switch (GetPropertyKind(Members.Value))
	{
	case EPropertyKind::Range:		return New3<KeyKind, EPropertyKind::Range>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::Struct:		return New3<KeyKind, EPropertyKind::Struct>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::Bool:		return New3<KeyKind, EPropertyKind::Bool>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U8:			return New3<KeyKind, EPropertyKind::U8>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U16:		return New3<KeyKind, EPropertyKind::U16>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U32:		return New3<KeyKind, EPropertyKind::U32>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U64:		return New3<KeyKind, EPropertyKind::U64>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::F32:		return New3<KeyKind, EPropertyKind::F32>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::F64:		return New3<KeyKind, EPropertyKind::F64>(Property, Members, BothMap, Inners, OutCustom);
	default:						check(false); return nullptr;
	}
}

} // anonymous namespace

FRefCountedItemRangeBinding* MakeMapBinding(FMapProperty* Property, FMapMemberBindings Members, const FSplitStructId* BothMap, TConstArrayView<FInnerStruct> Inners, FRefCountedCustomBinding** OutCustom)
{
	switch (GetPropertyKind(Members.Key))
	{
	case EPropertyKind::Range:		return New2<EPropertyKind::Range>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::Struct:		return New2<EPropertyKind::Struct>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::Bool:		return New2<EPropertyKind::Bool>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U8:			return New2<EPropertyKind::U8>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U16:		return New2<EPropertyKind::U16>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U32:		return New2<EPropertyKind::U32>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::U64:		return New2<EPropertyKind::U64>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::F32:		return New2<EPropertyKind::F32>(Property, Members, BothMap, Inners, OutCustom);
	case EPropertyKind::F64:		return New2<EPropertyKind::F64>(Property, Members, BothMap, Inners, OutCustom);
	default:						check(false); return nullptr;
	}
}

FBindId UnbindMapCustom(TMap<FBindId, FRefCountedMapBinding>& Cache, FBindId CustomId)
{
	FRefCountedMapBinding& Cached = Cache.FindChecked(CustomId);
	FBindId PairId = Cached.PairId;
	if (--Cached.Binding->RefCount == 0)
	{
		// Todo: leak, load plans reference the binding directly and blueprint regeneration
		// drops mid-load, corrupting live batches. Leak it until load plans are handled
		(void)Cached.Binding.Release();
		GUE.Customs.DropStruct(CustomId);
		if (Cached.bBoundDefault)
		{
			GUE.Defaults.Drop(CustomId);
		}
		Cache.Remove(CustomId);
	}
	return PairId;
}

FBindId BindMapCustom(TMap<FBindId, FRefCountedMapBinding>& Cache, FMapProperty* Property, FBindId PairId, FMapMemberBindings Members, bool bOverridable)
{
	// MakeMapBinding picks the binding type and whether defaults are bound from the property flag
	check(bOverridable == Property->HasAnyPropertyFlags(CPF_ExperimentalOverridableLogic));
	const FConcreteTypenameId MapTypename = bOverridable ? GUE.Typenames.OverridableMap : GUE.Typenames.Map;

	// Index custom delta binding struct name
	FSplitStructId BothMap;
	TArray<FInnerStruct, TInlineAllocator<4>> Inners;
	if (Members.Key.RangeBindings.Num() + Members.Value.RangeBindings.Num() > 0)
	{
		FSplitType BothKey = Members.Key.IndexParameterName(GUE.Names);
		FSplitType BothValue = Members.Value.IndexParameterName(GUE.Names);
		checkf(BothKey.IsLowered() || BothValue.IsLowered(), TEXT("Key or Value is range-bound and should be type-erased / lowered"));
		FType BindParams[2] = {BothKey.BindType, BothValue.BindType};
		FType DeclParams[2] = {BothKey.DeclType, BothValue.DeclType};
		FType BindType = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(MapTypename, BindParams)) };
		FType DeclType = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(MapTypename, DeclParams)) };
		BothMap = { GUE.Names.IndexBindId(BindType), GUE.Names.IndexDeclId(DeclType) };

		Inners.Emplace(GUE.Members.Assign, PairId);
		if (BothKey.IsLowered())
		{
			Inners.Emplace(GUE.Members.Remove, GUE.Names.IndexBindId(BothKey.BindType));
		}
		Inners.Emplace(GUE.Members.Insert, PairId);
		if (bOverridable)
		{
			Inners.Emplace(GUE.Members.Modify, PairId);
		}
	}
	else
	{
		checkf(!Members.Key.IndexParameterName(GUE.Names).IsLowered(), TEXT("Only range-bound keys or values should be type-erased / lowered"));
		checkf(!Members.Value.IndexParameterName(GUE.Names).IsLowered(), TEXT("Only range-bound keys or values should be type-erased / lowered"));

		FParametricTypeId PairTypename = GUE.Names.Resolve(Members.Pair.InnermostId.Get().AsStruct()).Name.AsParametric();
		TConstArrayView<FType> PairParams = GUE.Names.Resolve(PairTypename).GetParameters();
		FType MapParams[2] = { PairParams[0], PairParams[1] };
		FType Type = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(MapTypename, MapParams)) };
		FDualStructId Dual{GUE.Names.IndexStruct(Type)};
		BothMap = { Dual, Dual };
	}

	if (FRefCountedMapBinding* Cached = Cache.Find(BothMap.BindId))
	{
		++Cached->Binding->RefCount;
		return BothMap.BindId;
	}

	FRefCountedCustomBinding* Custom = nullptr;
	MakeMapBinding(Property, Members, &BothMap, Inners, /* out */ &Custom);
	Cache.Emplace(BothMap.BindId, FRefCountedMapBinding{TUniquePtr<FRefCountedCustomBinding>(Custom), PairId, /*bBoundDefault*/ !bOverridable});
	return BothMap.BindId;
}

FBindId FMapBindings::BindNormal(FMapProperty* Property, FBindId PairId, FMapMemberBindings Members)
{
	return BindMapCustom(NormalBindings, Property, PairId, Members, /*bOverridable*/ false);
}

FRangeBinding FMapBindings::BindFreezable(FMapProperty* Property, FBindId PairId, FMapMemberBindings Members)
{
	if (TUniquePtr<FRefCountedItemRangeBinding>* Cached = FrozenBindings.Find(PairId))
	{
		++(*Cached)->RefCount;
		return FRangeBinding(**Cached, DefaultRangeMax);
	}

	FRefCountedItemRangeBinding* Binding = MakeMapBinding(Property, Members, nullptr, {}, nullptr);
	FrozenBindings.Emplace(PairId, TUniquePtr<FRefCountedItemRangeBinding>(Binding));
	return FRangeBinding(*Binding, DefaultRangeMax);
}

FBindId FMapBindings::UnbindNormal(FBindId CustomId)
{
	return UnbindMapCustom(NormalBindings, CustomId);
}

void FMapBindings::UnbindFreezable(FBindId PairId)
{
	TUniquePtr<FRefCountedItemRangeBinding>& Cached = FrozenBindings.FindChecked(PairId);
	if (--Cached->RefCount == 0)
	{
		// Todo: leaked like the normal map bindings, schema footers and cloned load
		// plans hold the instance pointer
		(void)Cached.Release();
		FrozenBindings.Remove(PairId);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

FBindId FPairBindings::BindImpl(FMemberBinding Key, FMemberBinding Value)
{
	check(Key.Offset == 0 && Value.Offset > 0);

	// Index names, can be optimized by checking if KeyParam / BindParam IsLowered()
	// or better checking if either one of them is a range
	FSplitType KeyParam = Key.IndexParameterName(GUE.Names);
	FSplitType ValueParam = Value.IndexParameterName(GUE.Names);
	FType BindParams[2] = { KeyParam.BindType, ValueParam.BindType };
	FType BindType = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.Pair, BindParams)) };
	FBindId BindId = GUE.Names.IndexBindId(BindType);

	if (FRefCountedPair* Cached = Bindings.Find(BindId))
	{
		++Cached->RefCount;
		return BindId;
	}

	FType DeclParams[2] = { KeyParam.DeclType, ValueParam.DeclType };
	FType DeclType = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.Pair, DeclParams)) };
	FDeclId DeclId = GUE.Names.IndexDeclId(DeclType);

	FMemberBinding KV[2] = { Key, Value };
	FMemberId Members[2] = { GUE.Members.Key, GUE.Members.Value };
	FMemberSpec Specs[2] = { ToSpec(Key), ToSpec(Value) };

	GUE.Schemas.BindStruct(BindId, KV, {DeclId, NoId, 0, EMemberPresence::RequireAll, Members, {Specs}});

	Bindings.Emplace(BindId, FRefCountedPair{1});
	return BindId;
}

void FPairBindings::Unbind(FBindId Id)
{
	FRefCountedPair& Cached = Bindings.FindChecked(Id);
	if (--Cached.RefCount == 0)
	{
		// Todo: leak: exact-match load plans point directly at the registry FSchemaBinding and
		// blueprint regeneration drops mid-load, so dropping the schema here corrupts live
		// batches. Leak it until load plans pin their schemas, evicting the cache entry
		// still makes rebinds re-index and revalidate the schema
		//GUE.Schemas.DropStruct(Id);
		Bindings.Remove(Id);
	}
}

} // namespace UE::Ness
