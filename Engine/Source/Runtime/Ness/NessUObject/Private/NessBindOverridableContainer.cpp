// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBindOverridableContainer.h"
#include "NessBindArray.h"
#include "NessBindContainerHelper.h"
#include "NessUObjectBindingsInternal.h"
#include "Logging/StructuredLog.h"
#include "UObject/OverriddenObjectsExternalHandler.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////////////////////

FOverridableMapBindings::~FOverridableMapBindings()
{
	for (TPair<FBindId, FRefCountedMap>& Cached : Bindings)
	{
		delete Cached.Value.Binding;
	}
}

FBindId FOverridableMapBindings::Bind(FMapProperty* Property, FBindId PairId, FMapMemberBindings Members)
{
	// Index custom delta binding struct name
	FBothStructId BothMap;
	TArray<FInnerStruct, TInlineAllocator<3>> Inners;
	if (Members.Key.RangeBindings.Num() + Members.Value.RangeBindings.Num() > 0)
	{
		FBothType BothKey = Members.Key.IndexParameterName(GUE.Names);
		FBothType BothValue = Members.Value.IndexParameterName(GUE.Names);
		checkf(BothKey.IsLowered() || BothValue.IsLowered(), TEXT("Key or Value is range-bound and should be type-erased / lowered"));
		FType BindParams[2] = {BothKey.BindType, BothValue.BindType};
		FType DeclParams[2] = {BothKey.DeclType, BothValue.DeclType};
		FType BindType = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.OverridableMap, BindParams)) };
		FType DeclType = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.OverridableMap, DeclParams)) };
		BothMap = { GUE.Names.IndexBindId(BindType), GUE.Names.IndexDeclId(DeclType) };

		if (BothKey.IsLowered())
		{
			FBindId KeyId = GUE.Names.IndexBindId(BothKey.BindType);
			Inners.Emplace(GUE.Members.Assign, PairId);
			Inners.Emplace(GUE.Members.Remove, KeyId);
			Inners.Emplace(GUE.Members.Insert, PairId);
		}
		else
		{
			Inners.Emplace(GUE.Members.Assign, PairId);
			Inners.Emplace(GUE.Members.Insert, PairId);
		}

		Inners.Emplace(GUE.Members.Modify, PairId);
	}
	else
	{
		checkf(!Members.Key.IndexParameterName(GUE.Names).IsLowered(), TEXT("Only range-bound keys or values should be type-erased / lowered"));
		checkf(!Members.Value.IndexParameterName(GUE.Names).IsLowered(), TEXT("Only range-bound keys or values should be type-erased / lowered"));

		FParametricTypeId PairTypename = GUE.Names.Resolve(Members.Pair.InnermostId.Get().AsStruct()).Name.AsParametric();
		TConstArrayView<FType> PairParams = GUE.Names.Resolve(PairTypename).GetParameters();
		FType MapParams[2] = { PairParams[0], PairParams[1] };
		FType Type = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.OverridableMap, MapParams)) };
		FDualStructId Dual{GUE.Names.IndexStruct(Type)};
		BothMap = { Dual, Dual };
	}

	if (FRefCountedMap* Cached = Bindings.Find(BothMap.BindId))
	{
		++Cached->Binding->RefCount;
		return BothMap.BindId;
	}

	// Todo: clone and leak a factory owned property (the creating class may go out of scope)
	FMapProperty* Clone = CastFieldChecked<FMapProperty>(FField::Duplicate(Property, GetTransientPackage()));
	// PostDuplicate copies the layout and inner properties, but not the allocator flags.
	Clone->MapFlags = Property->MapFlags;

	FRefCountedCustomBinding* Custom = nullptr;
	MakeMapBinding(Clone, Members, &BothMap, Inners, /* out */ &Custom);
	Bindings.Emplace(BothMap.BindId, FRefCountedMap{Custom, PairId, false});
	return BothMap.BindId;
}

FBindId FOverridableMapBindings::Unbind(FMapProperty*, FBindId CustomId)
{
	FRefCountedMap& Cached = Bindings.FindChecked(CustomId);
	FBindId PairId = Cached.PairId;
	if (--Cached.Binding->RefCount == 0)
	{
		// Todo: leak, load plans reference the binding directly and blueprint regeneration
		// drops mid-load, corrupting live batches. Leak it until load plans are handled
		//delete Cached.Binding;
		GUE.Customs.DropStruct(CustomId);
		if (Cached.bDefaultsBound)
		{
			GUE.Defaults.Drop(CustomId);
		}
		Bindings.Remove(CustomId);
	}
	return PairId;
}

////////////////////////////////////////////////////////////////////////////////////////////////

// Utilities to allow the overridable array binding to use the underlying array as a set.
// This is so we can use the templated set utilities (Save, Load, Diff, etc).

struct FOverridableScriptArrayLayout
{
	int32 NumBytesPerElement;
	uint32 AlignmentOfElement;
};

class FOverridableScriptArray : public FScriptArray
{
public:

	[[nodiscard]] int32 GetMaxIndex() const
	{
		return Num();
	}
	[[nodiscard]] void* GetData(int32 Index, const FOverridableScriptArrayLayout& Layout)
	{
		void* Elems = FScriptArray::GetData();
		return static_cast<uint8*>(Elems) + (Index * Layout.NumBytesPerElement);
	}
	[[nodiscard]] const void* GetData(int32 Index, const FOverridableScriptArrayLayout& Layout) const
	{
		const void* Elems = FScriptArray::GetData();
		return static_cast<const uint8*>(Elems) + (Index * Layout.NumBytesPerElement);
	}
	void Empty(int32 Slack, const FOverridableScriptArrayLayout& Layout)
	{
		FScriptArray::Empty(Slack, Layout.NumBytesPerElement, Layout.AlignmentOfElement);
	}
	int32 AddUninitialized(const FOverridableScriptArrayLayout& Layout)
	{
		return Add(1, Layout.NumBytesPerElement, Layout.AlignmentOfElement);
	}
	void RemoveAtUninitialized(const FOverridableScriptArrayLayout& Layout, int32 Index)
	{
		FScriptArray::Remove(Index, /*Count*/1, Layout.NumBytesPerElement, Layout.AlignmentOfElement);
	}
};

struct FOverridableArrayPropertyBinding : IItemRangeBinding, FRefCountedCustomBinding
{
	using SubSetIterator = TSubSetIterator<FOverridableScriptArray, FOverridableScriptArrayLayout>;

	const FMemberId 										MemberExternalized;
	const FOverridableScriptArrayLayout						Layout;
	const TInnerProperty<EPropertyKind::Struct>				Inner;
	const TPropertyRangeSerializer<EPropertyKind::Struct>	Range;

	const TPropertyRangeSerializer<EPropertyKind::Struct>& GetKeyRange() const { return Range; }
	const TPropertyRangeSerializer<EPropertyKind::Struct>& GetItemRange() const { return Range; }

	FOverridableArrayPropertyBinding(FArrayProperty* In, FMemberBinding Elem)
		: IItemRangeBinding(GUE.Typenames.TrivialArray)
		, MemberExternalized(GUE.Names.NameMember("Externalized"))
		, Layout(In->Inner->GetElementSize(), In->Inner->GetMinAlignment())
		, Inner(In->Inner)
		, Range(Elem)
	{
		check(Inner.bHashable);
		checkf(CastField<FObjectProperty>(Inner.Property) && Inner.Property->HasAnyPropertyFlags(CPF_PersistentInstance),
			TEXT("Only instanced sub-object arrays can be overridable"));
	}

	inline FStructDeclarationPtr DeclareCustom(FDeclId Id) const
	{
		FMemberId Members[] = { MemberExternalized, GUE.Members.Assign, GUE.Members.Remove, GUE.Members.Insert, GUE.Members.Modify };
		FMemberSpec ExternalizedSpec = FMemberSpec(SpecBool);
		FMemberSpec RangeSpec = Range.SpecMember();
		return Declare({ Id, NoId, 0, EMemberPresence::AllowSparse, Members, { ExternalizedSpec, RangeSpec, RangeSpec, RangeSpec, RangeSpec} });
	}

	inline SIZE_T GetStride() const { return Layout.NumBytesPerElement; }

	inline int32 FindIndex(const FOverridableScriptArray& Array, const void* Elem) const
	{
		int32 Num = Array.Num();
		int32 Result = INDEX_NONE;

		if (const UObject** Obj = (const UObject**)Elem)
		{
			// Mirrors FArrayProperty::SerializeItem's IsEquivalent logic.
			auto IsEquivalent = [](const UObject* A, const UObject* B)
			{
				if (A == B)
				{
					return true;
				}
				return A && B && A->GetFName() == B->GetFName() && A->GetClass() == B->GetClass();
			};

			for (int32 Idx = 0; Idx < Num; ++Idx)
			{
				UObject** TestObj = (UObject**)Array.GetData(Idx, Layout);

				if (TestObj && IsEquivalent(*TestObj, *Obj))
				{
					Result = Idx;
					break;
				}
			}
		}

		return Result;
	}

	inline int32 FindIndexFromNode(const FOverriddenPropertyNodeID& Node, const FOverridableScriptArray& Array) const
	{
		int32 Num = Array.Num();

		for (int32 Idx = 0; Idx < Num; ++Idx)
		{
			UObject** Item = (UObject**)Array.GetData(Idx, Layout);

			if (Node == FOverriddenPropertyNodeID(*Item))
			{
				return Idx;
			}
		}

		return INDEX_NONE;
	}

	inline void SaveOverrides(FMemberBuilder& Dst, const FOverridableScriptArray& Array, const FOverridableScriptArray& Default,
								const FOverriddenPropertySet& Overrides,
								TBitArray<>& RemoveIds, TBitArray<>& InsertIds, TBitArray<>& ModifyIds, bool& bIsFullyReplaced) const
	{
		bIsFullyReplaced = false;

		if (const FOverriddenPropertyNode* ArrayNode = GetOverriddenNode(Overrides, &Array))
		{
			if (ArrayNode->GetOperation() == EOverriddenPropertyOperation::Replace)
			{
				bIsFullyReplaced = true;
			}
			else
			{
				for (const FOverriddenPropertyNode& SubNode : ArrayNode->GetSubPropertyNodes())
				{
					EOverriddenPropertyOperation Op = SubNode.GetOperation();

					switch (Op)
					{
					case EOverriddenPropertyOperation::Remove:
					{
						const int32 DefaultIdx = FindIndexFromNode(SubNode.GetNodeID(), Default);
						if (DefaultIdx != INDEX_NONE)
						{
							RemoveIds[DefaultIdx] = 1;
						}
						else
						{
							UE_LOGFMT(LogNessUObject, VeryVerbose, "Unable to save deleted item '{Item}'.", *SubNode.GetNodeID().ToDebugString());
						}
						break;
					}
					case EOverriddenPropertyOperation::Add:
					{
						const int32 Idx = FindIndexFromNode(SubNode.GetNodeID(), Array);
						if (Idx != INDEX_NONE)
						{
							InsertIds[Idx] = 1;
						}
						else
						{
							UE_LOGFMT(LogNessUObject, VeryVerbose, "Unable to save added item '{Item}'.", *SubNode.GetNodeID().ToDebugString());
						}
						break;
					}
					case EOverriddenPropertyOperation::Modified:
					{
						const int32 Idx = FindIndexFromNode(SubNode.GetNodeID(), Array);
						if (Idx != INDEX_NONE)
						{
							ModifyIds[Idx] = 1;
						}
						else
						{
							UE_LOGFMT(LogNessUObject, VeryVerbose, "Unable to save modified item '{Item}'.", *SubNode.GetNodeID().ToDebugString());
						}
						break;
					}
					case EOverriddenPropertyOperation::Externalized:
					{
						checkf(false, TEXT("Array with Externalized sub-node should not reach SaveOverrides. see FOverridableArrayPropertyBinding::SaveCustom"));
						break;
					}
					default:
						checkf(false, TEXT("Unsupported operation type"));
						break;
					}
				}
			}
		}
	}

	inline void RestoreOverrides(const FOverridableScriptArray& Array, FRangeLoadView Items,
								 FOverriddenPropertySet* Overrides, EOverriddenPropertyOperation Operation) const
	{
		if (Overrides)
		{
			if (Operation == EOverriddenPropertyOperation::Replace)
			{
				RestoreOverriddenOperation(*Overrides, EOverriddenPropertyOperation::Replace, &Array);
			}
			else if (Operation == EOverriddenPropertyOperation::Add ||
					 Operation == EOverriddenPropertyOperation::Remove ||
					 Operation == EOverriddenPropertyOperation::Modified)
			{
				// We need to add a temporary item to the array which we will remove
				// after iterating over the items.
				FOverridableScriptArray& MutArray = const_cast<FOverridableScriptArray&>(Array);

				int32 TmpIdx;
				void* Tmp = AddItem(MutArray, /* out */ TmpIdx);
				for (FStructLoadView Item : Items.AsStructs())
				{
					LoadStruct(Tmp, Item);

					UObject** SubObjectPtr = nullptr;

					// The list of removed overrides is comprised of archetype sub-objects
					// which do not live under an object's own array so we use them directly.
					if (Operation == EOverriddenPropertyOperation::Remove)
					{
						SubObjectPtr = (UObject**)Tmp;
					}
					else
					{
						int32 Idx = FindIndex(Array, Tmp);

						if (Idx != INDEX_NONE && Idx != TmpIdx)
						{
							SubObjectPtr = (UObject**)Array.GetData(Idx, Layout);
						}
					}

					if (SubObjectPtr && *SubObjectPtr)
					{
						// Need to fetch the ArrayNode every loop as the previous iteration might have reallocated the node.
						if (FOverriddenPropertyNode* ArrayNode = RestoreOverriddenOperation(*Overrides, EOverriddenPropertyOperation::Modified, &Array))
						{
							// Rebuild the overridden info
							Overrides->RestoreSubObjectOperation(Operation, *ArrayNode, *SubObjectPtr);
						}
					}
				}

				Inner.DestroyItem(Tmp);
				MutArray.RemoveAtUninitialized(Layout, TmpIdx);
			}
			else
			{
				checkf(false, TEXT("Unsupported override operation for arrays"));
			}
		}
	}

	inline void LoadExternalized(FOverridableScriptArray& Array, FOverriddenPropertySet* Overrides) const
	{
		if (!Overrides)
		{
			return;
		}

		// Restore the externalized setting
		FPropertyVisitorPath FoundPath;
		if (FOverriddenPropertyNode* ArrayNode = RestoreOverriddenOperation(*Overrides, EOverriddenPropertyOperation::Modified, &Array, &FoundPath))
		{
			Overrides->RestoreSubPropertyOperation(EOverriddenPropertyOperation::Externalized, *ArrayNode, FOverriddenPropertyNodeID());

			// Resolve External Objects and associated overrides
			// TODO: do not rely on GetExternalOverrides, only the internal call to gather AR tags
			UObject* Owner = Overrides->GetOwner();
			const FProperty* Property = FoundPath.Top().Property;
			FOverridableObjectArrayOverrides ArrayOverrides;
		#if WITH_EDITOR
			auto& Handler = FPropertyArrayExternalObjectHandler::Get();
			Handler.GetExternalOverrides(Owner, Property, &ArrayOverrides);
		#endif
			// Restore operations
			// Array manipulation currently handled by GetExternalOverrides
			for (UObject* Remove : ArrayOverrides.RemovedArchetypes)
			{
				Overrides->RestoreSubObjectOperation(EOverriddenPropertyOperation::Remove, *ArrayNode, Remove);
			}
			for (UObject* Add : ArrayOverrides.Added)
			{
				Overrides->RestoreSubObjectOperation(EOverriddenPropertyOperation::Add, *ArrayNode, Add);
			}
		}
	}

	inline void DestroyElem(FOverridableScriptArray& Array, int32 Idx) const
	{
		if (Idx < Array.Num())
		{
			Inner.DestroyItem(Array.GetData(Idx, Layout));
		}
	}

	inline void RemoveElem(FOverridableScriptArray& Array, const void* Elem) const
	{
		if (int32 Idx = FindIndex(Array, Elem); Idx != INDEX_NONE)
		{
			DestroyElem(Array, Idx);
			Array.Remove(Idx, 1, 8, 16);
		}
	}

	inline bool HasItem(const FOverridableScriptArray& Array, const void* Elem) const
	{
		return FindIndex(Array, Elem) != INDEX_NONE;
	}

	inline bool HasKey(const FOverridableScriptArray& Array, const void* Elem) const
	{
		return HasItem(Array, Elem);
	}

	inline void DestroyAll(FOverridableScriptArray& Array) const
	{
		for (int32 Idx = 0; Idx < Array.Num(); ++Idx)
		{
			void* Item = Array.GetData(Idx, Layout);
			DestroyValue(Inner.Property, Item);
		}
	}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		const FScriptArray& Array = Ctx.Request.GetRange<FScriptArray>();
		Ctx.Items.SetAll(Array.GetData(), static_cast<uint64>(Array.Num()), static_cast<uint32>(GetStride()));
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		FScriptArray& Array = Ctx.Request.GetRange<FScriptArray>();

		SIZE_T Stride = GetStride();

		int32 NewNum = static_cast<int32>(Ctx.Request.NumTotal());
		Array.SetNumUninitialized(NewNum, static_cast<int32>(Stride), Layout.AlignmentOfElement);
		if (NewNum)
		{
			FMemory::Memzero(Array.GetData(), NumBytes(NewNum, Stride));
		}

		Ctx.Items.Set(Array.GetData(), static_cast<uint64>(NewNum), static_cast<uint32>(Stride));
	}

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx) override
	{
		const FOverridableScriptArray& Array = *static_cast<const FOverridableScriptArray*>(Src);
		const FOverriddenPropertySet* Overrides = GetSaveOverrides();

		if (Overrides && IsExternalizedArray(GetOverriddenNode(*Overrides, &Array)))
		{
			Dst.AddLeaf(MemberExternalized, FUnpackedLeafType(ELeafType::Bool, ELeafWidth::B8), NoId, 1u);
			return;
		}
		SaveSetOverrides(*this, Dst, Array, static_cast<const FOverridableScriptArray*>(Base.Get()), Ctx, Overrides);
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const override
	{
		check(Method == ECustomLoadMethod::Assign);
		FOverriddenPropertySet* Overrides = GetRestoreOverrides();
		FMemberLoader Member(Src);
		bool bLoadExternalized = false;
		FOverridableScriptArray& Array = *static_cast<FOverridableScriptArray*>(Dst);
		if (Member.HasMore() && Member.PeekName() == FOptionalMemberId(MemberExternalized))
		{
			bLoadExternalized = Member.GrabLeaf().AsBool();
			// if there's an externalized member there shouldn't be any additional emitted member
			checkf(!bLoadExternalized || !Member.HasMore(), TEXT("No more member should be present if the overridable array is externalized"));
		}

		if (!bLoadExternalized)
		{
			LoadSetDelta(*this, Array, Src, Overrides);
		}
		else
		{
			LoadExternalized(Array, Overrides);
		}
	}

	virtual bool DiffCustom(const void* A, const void* B, const FBindContext&) const override
	{
		return DiffSet(*this, *static_cast<const FOverridableScriptArray*>(A), *static_cast<const FOverridableScriptArray*>(B));
	}

	// Load into empty array
	inline void AssignEmpty(FOverridableScriptArray& Dst, FRangeLoadView Src) const
	{
		SIZE_T Stride = GetStride();
		uint8* It = SetNumUninitialized(Dst, Layout, Src.Num());
		InitStridedItems(Inner, It, Src.Num(), Stride);

		for (FStructLoadView Item : Src.AsStructs())
		{
			LoadStruct(It, Item);
			It += Stride;
		}
	}

	inline void* AddItem(FOverridableScriptArray& Dst, int32& OutIdx) const
	{
		OutIdx = Dst.AddUninitialized(Layout);
		void* Out = Dst.GetData(OutIdx, Layout);
		Inner.InitItem(Out);
		return Out;
	}

	// Load structs into non-empty array
	inline void InsertNonEmpty(FOverridableScriptArray& Dst, FRangeLoadView Src) const
	{
		// Written to avoid FProperty::CopyCompleteValue_InContainer dependency
		// Items are loaded directly into a temporary entry at the end of the array
		// and then removed if a duplicate existed. When FindIndex resolves to an
		// existing slot (exact match or archetype/name-equivalent match), that slot
		// is overwritten with the freshly-loaded item (mirrors FArrayProperty::SerializeItem's
		// SetObjectPropertyValue).

		int32 TmpIdx;
		void* Tmp = AddItem(Dst, /* out */ TmpIdx);
		for (FStructLoadView Item : Src.AsStructs())
		{
			LoadStruct(Tmp, Item);
			int32 FoundIdx = FindIndex(Dst, Tmp);

			if (FoundIdx == TmpIdx)
			{
				Tmp = AddItem(Dst, /* out */ TmpIdx);
			}
			else
			{
				Inner.Property->CopyCompleteValue(Dst.GetData(FoundIdx, Layout), Tmp);
			}
		}

		Inner.DestroyItem(Tmp);
		Dst.RemoveAtUninitialized(Layout, TmpIdx);

		check(Dst.NumUnchecked() >= Src.Num());
	}

	inline void Remove(FOverridableScriptArray& Dst, FRangeLoadView Src) const
	{
		TArray<uint8, TInlineAllocator<64>> Buffer;
		Buffer.SetNumUninitialized(Inner.Size);
		Inner.InitItem(Buffer.GetData());
		void* Tmp = Buffer.GetData();

		for (FStructLoadView Item : Src.AsStructs())
		{
			LoadStruct(Tmp, Item);
			RemoveElem(Dst, Tmp);
		}

		Inner.DestroyItem(Tmp);
	}

	inline void DestroyRemoved(FOverridableScriptArray& Dst, int32 Idx) const
	{
		checkSlow(Idx < Dst.GetMaxIndex());
		checkSlow(!Dst.IsValidIndex(Idx));
		void* Elem = Dst.GetData(Idx, Layout);
		Inner.DestroyItem(Elem);
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

FOverridableArrayBindings::~FOverridableArrayBindings()
{
	for (TPair<FBindId, FRefCountedCustomBinding*>& Cached : Bindings)
	{
		delete Cached.Value;
	}
}

FBindId FOverridableArrayBindings::Bind(FArrayProperty* Property, FMemberBinding InnerBinding)
{
	FProperty* Inner = Property->Inner;
	FArrayPropertyInfo Info(Property);

	check(Info.IsTrivial());

	FBothType Param = InnerBinding.IndexParameterName(GUE.Names);
	FType BindType = { GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.TrivialArray, MakeArrayView(&Param.BindType, 1))) };
	FBindId BindId = GUE.Names.IndexBindId(BindType);

	if (FRefCountedCustomBinding** Cached = Bindings.Find(BindId))
	{
		++(*Cached)->RefCount;
		return BindId;
	}

	FType DeclType = Param.IsLowered()
		? FType{ GUE.Scopes.CoreUObject, FTypenameId(GUE.Names.MakeParametricTypeId(GUE.Typenames.TrivialArray, MakeArrayView(&Param.DeclType, 1))) }
	: BindType;
	FDeclId DeclId = Param.IsLowered() ? GUE.Names.IndexDeclId(DeclType) : LowerCast(BindId);

	FOverridableArrayPropertyBinding* New = new FOverridableArrayPropertyBinding(Property, InnerBinding);
	GUE.Customs.BindStruct(BindId, *New, New->DeclareCustom(DeclId), {});
	Bindings.Emplace(BindId, New);
	return BindId;
}

void FOverridableArrayBindings::Unbind(FBindId Id, FArrayProperty*)
{
	FRefCountedCustomBinding*& Cached = Bindings.FindChecked(Id);
	if (--Cached->RefCount == 0)
	{
		// Todo: leak, load plans
		//delete Cached;
		GUE.Customs.DropStruct(Id);
		Bindings.Remove(Id);
	}
}

} // namespace UE::Ness
