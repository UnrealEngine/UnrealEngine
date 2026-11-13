// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePredictsSerialization.h"
#include "Misc/ScopeExit.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "UObject/VerseStringProperty.h"
#include "VerseVM/VVMVerseStruct.h"

#include "VerseNativeCVars.h"
#include "VersePredictsFieldLayout.h"
#include "VersePredictsLogging.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VerseVM/VVMVerseClass.h"

using FValueRef = VersePredictsNet::FValueRef;
using FRepContext = VersePredictsNet::FReplicationContext;

static void PredictsSerializeValue(FValueRef& Value, FRepContext&);

static void PredictsSerialize(FVersePredictsID&, FRepContext&);
static void PredictsSerialize(FPredictsCell::FObjectHeader&, FRepContext&);

template <typename SerializedType>
static void PredictsSerializePrimitiveValue(FValueRef&, FRepContext&);

static void PredictsSerializeOption(FValueRef&, FRepContext&);
static void PredictsSerializeArray(FValueRef&, FRepContext&);
static void PredictsSerializeEnum(FValueRef& Value, FRepContext& RepContext);
static void PredictsSerializeStruct(FValueRef&, FRepContext&);
static void PredictsSerializeNativeValue(FValueRef&, FRepContext&);
static void PredictsSerializeMap(FValueRef&, FRepContext&);

static void PredictsSerializeObjectRefSave(UObject*, FRepContext&);
static void PredictsSerializeObjectRefSave(FValueRef&, FRepContext&);
static void PredictsSerializeObjectRefLoad(FValueRef&, FRepContext&);
static void PredictsSerializeObjectRef(FValueRef& Val, FRepContext& Context);

static FString ClientClassDebugStr(FRepContext& RepContext, const FPredictsCell::FObjectHeader& Header)
{
	if (!Header.ClassCellID.IsValid())
	{
		return TEXT("<none>");
	}
	FPredictsCell& Cell = RepContext.Cells->FindChecked(Header.ClassCellID);
	FString Path = StringCast<TCHAR>(*StringCellValue(*RepContext.Cells, Cell.Class.PathStringID)).Get();
	if (!Cell.Class.Ptr.Get())
	{
		Path += TEXT(" (missing class; was it unloaded?)");
	}
	return Path;
}

#if WITH_VERSE_VM
static void PredictsSerializeVRestValue(FValueRef& Value, FRepContext& RepContext);
static void PredictsSerializeVObjectStubSave(Verse::VObject*, FRepContext&);
#endif

template <typename ValueType>
class FPatch
{
public:
	FPatch(FArchive& InAr, ValueType&& Init)
		: Ar{&InAr}, Value{MoveTemp(Init)}
	{
		Pos = Ar->Tell();
		check(Pos != INDEX_NONE);
		*Ar << Value;
	}
	~FPatch()
	{
		checkf(!bNeedsCommit, TEXT("FPatch allocated but not committed."));
	}
	FPatch(const FPatch&) = delete;
	FPatch& operator=(const FPatch&) = delete;

	void Commit()
	{
		int64 RestorePos = Ar->Tell();
		check(RestorePos != INDEX_NONE);
		Ar->Seek(Pos);
		*Ar << Value;
		Ar->Seek(RestorePos);
		Reset();
	}

	void Reset() { bNeedsCommit = false; }
	ValueType& operator*() { return Value; }

private:
	FArchive* Ar;
	ValueType Value;
	int64 Pos;
	bool bNeedsCommit{true};
};

void PredictsSerializeTopLevelSave(FRepContext& RepContext)
{
	PREDICTS_LOG_SCOPE(Verbose, FVersePredictsNode::Server(), "%s for %ls",
		__FUNCTION__, *DebugStr(RepContext.ClientNode));

	FArchive& Ar = *RepContext.Ar;

	{
		RepContext.bServerSerializedAnything |= !RepContext.DeadCells->IsEmpty();
		for (FVersePredictsID CellID : *RepContext.DeadCells)
		{
			FVersePredictsID DeadID{CellID.AsDead()};
			PREDICTS_LOG_SCOPE(VeryVerbose, FVersePredictsNode::Server(), "%ls", *DebugStr(DeadID));
			PredictsSerialize(DeadID, RepContext);
		}
	}

	{
		PREDICTS_LOG_SCOPE(VeryVerbose, FVersePredictsNode::Server(), "dirty cell(s)");

		VersePredictsNet::FDirtyCells& DirtyCells = *RepContext.DirtyCells;
		int32 ClientIdx = RepContext.ClientNode.Value;

		for (int32 KindIdx = 0; KindIdx < FVersePredictsID::NumKinds; ++KindIdx)
		{
			const bool bKindMasked = (RepContext.KindMask & (1u << KindIdx)) == 0;
			const bool bObjectsWithHeaderOnly = bKindMasked && KindIdx == static_cast<int32>(EPredictsKind::Object) && RepContext.ServerObjectsWithHeader;
			const UE::Net::FNetBitArray* SendBits = bObjectsWithHeaderOnly ? RepContext.ServerObjectsWithHeader : RepContext.Sendable[ClientIdx][KindIdx];
			if (!SendBits || (bKindMasked && !bObjectsWithHeaderOnly))
			{
				continue;
			}
			EPredictsKind Kind = static_cast<EPredictsKind>(KindIdx);
			SendBits->ForAllSetBits([&](uint32 Slot)
			{
				DirtyCells.DirtyBits[ClientIdx][KindIdx].ClearBit(Slot);
				FVersePredictsID CellID = RepContext.Cells->IDAt(Kind, Slot);
				PREDICTS_LOG_SCOPE(VeryVerbose, FVersePredictsNode::Server(), "%ls", *DebugStr(CellID));

				RepContext.bServerSerializedAnything = true;

				switch (Kind)
				{
				case EPredictsKind::String:
				{
					PredictsSerialize(CellID, RepContext);
					Ar << StringCellValue(*RepContext.Cells, CellID);
				}
				break;

				case EPredictsKind::Class:
				{
					FPredictsCell* Cell = RepContext.Cells->Find(CellID);
					check(Cell);
					PredictsSerialize(CellID, RepContext);
					PredictsSerialize(Cell->Class.PathStringID, RepContext);
					if (RepContext.bServerWriteFieldLayouts)
					{
						VersePredictsNet::SaveFieldLayout(Ar, Cast<UVerseClass>(Cell->Class.Ptr.Get()));
					}
				}
				break;

				case EPredictsKind::ObjectHeader:
				{
					FVersePredictsID ObjectCellID = ObjectCellIDFrom(CellID);

					FPredictsCell* HeaderCell = RepContext.Cells->Find(CellID);
					check(HeaderCell);
					FPredictsCell* ObjectCell = RepContext.Cells->Find(ObjectCellID);
					check(ObjectCell);
					UObject* Obj = ObjectCell->Object.Obj.Get();
					check(Obj);

					FPredictsCell::FObjectHeader& Header = RepContext.ServerGetObjectNetID(ObjectCellID, Obj);
					PredictsSerialize(CellID, RepContext);
					PredictsSerialize(Header, RepContext);
				}
				break;

				case EPredictsKind::Object:
				{
					FPredictsCell* ObjectCell = RepContext.Cells->Find(CellID);
					check(ObjectCell);

					UObject* Obj = ObjectCell->Object.Obj.Get();
					check(Obj);

					TMap<FAnsiString, VersePredictsNet::FNodeSet>* Fields = DirtyCells.DirtyFields.Find(CellID);
					check(Fields);

					PredictsSerialize(CellID, RepContext);

					FPatch<uint32> SkipFieldsOffset{Ar, 0};
					FPatch<uint32> NumFields{Ar, 0};

					// A client that matches fields by layout gets each by wire index, with where it ends so a field it can't take is skipped.
					const VersePredictsNet::FClassFieldLayout* WireLayout = nullptr;
					if (RepContext.bServerWriteFieldLayouts)
					{
						const UVerseClass* VerseClass = Cast<UVerseClass>(Obj->GetClass());
						check(VerseClass);
						WireLayout = &VersePredictsNet::GetServerWireFieldLayout(*VerseClass);
					}

					for (auto& [VarKey, Nodes] : *Fields)
					{
						if (!Nodes.Remove(RepContext.ClientNode))
						{
							continue;
						}

						if (WireLayout)
						{
							const uint32 WireIndex = WireLayout->FindIndex(VarKey);
							if (WireIndex == VersePredictsNet::FClassFieldLayout::InvalidIndex)
							{
								continue;
							}
							++(*NumFields);
							uint16 Index = static_cast<uint16>(WireIndex);
							Ar << Index;
							FPatch<uint32> FieldEndOffset{Ar, 0};
							PredictsSaveFieldValue(CellID, VarKey, RepContext);
							*FieldEndOffset = Ar.Tell();
							FieldEndOffset.Commit();
							continue;
						}

						++(*NumFields);

						Ar << VarKey;
						PredictsSaveFieldValue(CellID, VarKey, RepContext);
					}

					check(*NumFields > 0 || WireLayout);
					NumFields.Commit();
					*SkipFieldsOffset = Ar.Tell();
					SkipFieldsOffset.Commit();
				}
				break;

				case EPredictsKind::Function:
				{
					FPredictsCell* Cell = RepContext.Cells->Find(CellID);
					check(Cell);
					PredictsSerialize(CellID, RepContext);
					PredictsSerialize(Cell->Func.Context, RepContext);
					PredictsSerialize(Cell->Func.SelfID, RepContext);
					PredictsSerialize(Cell->Func.FuncNameStringID, RepContext);
				}
				break;

				default:
					check(false);
					break;
				}
			});
		}
	}
}

void PredictsSerializeTopLevelLoad(FRepContext& RepContext)
{
	PREDICTS_LOG_SCOPE(Verbose, RepContext.CallerNode, "%s", __FUNCTION__);

	FArchive& Ar = *RepContext.Ar;

	while (!Ar.AtEnd())
	{
		const int64 CellStartPos = Ar.Tell();

		FVersePredictsID CellID;
		PredictsSerialize(CellID, RepContext);
		PREDICTS_LOG_SCOPE(Verbose, RepContext.CallerNode, "%ls", *DebugStr(CellID));

		if (CellID.IsDead())
		{
			RepContext.DeadCells->Add(CellID.ClearDead());
			continue;
		}

		switch (CellID.Kind())
		{
		case EPredictsKind::String:
		{
			checkf(!RepContext.Cells->Find(CellID), TEXT("duplicate cell %s"), *DebugStr(CellID));
			FAnsiString Str;
			Ar << Str;
			FPredictsCell Cell{new FAnsiString{MoveTemp(Str)}};
			RepContext.Cells->Add(CellID, Cell);
		}
		break;

		case EPredictsKind::Class:
		{
			checkf(!RepContext.Cells->Find(CellID), TEXT("duplicate cell %s"), *DebugStr(CellID));
			FVersePredictsID PathStringID;
			PredictsSerialize(PathStringID, RepContext);

			FString ClassPath = StringCast<TCHAR>(*StringCellValue(*RepContext.Cells, PathStringID)).Get();
			UClass* LoadedClass = RepContext.ClientTryLoadClass(ClassPath);
			if (!LoadedClass)
			{
				PREDICTS_LOG(Log, RepContext.CallerNode, "%ls: not available, waiting (%ls)",
					*DebugStr(CellID), *ClassPath);
				Ar.Seek(CellStartPos);
				return;
			}

			if (RepContext.ClientReceivedFieldLayouts)
			{
				RepContext.ClientReceivedFieldLayouts->Add(CellID, VersePredictsNet::LoadFieldLayout(Ar, LoadedClass));
			}

			FPredictsCell Cell{FPredictsCell::FClass{LoadedClass, PathStringID}};
			RepContext.Cells->Add(CellID, Cell);
		}
		break;

		case EPredictsKind::ObjectHeader:
		{
			FVersePredictsID ObjectCellID = ObjectCellIDFrom(CellID);

			FPredictsCell* HeaderCell = RepContext.Cells->Find(CellID);
			if (!HeaderCell)
			{
				// TODO: The server can give this header cell the slot of a header cell whose tombstone is in this same
				//       payload: TCellTable allocates the first free slot. The tombstone is applied only at commit, so
				//       this Add replaces the old header cell. Its ManagedID is never deleted, and until commit the
				//       object bound to the old object cell has no header cell.
				FPredictsCell NewCell{FPredictsCell::FObjectHeader{}};
				HeaderCell = &RepContext.Cells->Add(CellID, NewCell);
			}
			PredictsSerialize(HeaderCell->ObjectHeader, RepContext);

			if (const bool* bRelevant = RepContext.ClientObjectRelevancy->Find(ObjectCellID);
				bRelevant && !*bRelevant)
			{
				PREDICTS_LOG(Verbose, RepContext.CallerNode, "%ls: irrelevant, skipping",
					*DebugStr(ObjectCellID));
				break;
			}

			UObject* Obj = RepContext.ClientTryLoadObject(ObjectCellID);
			if (!Obj)
			{
				PREDICTS_LOG(Log, RepContext.CallerNode,
					"%ls: not available, waiting (class=%ls, nativectx=0x%08x)",
					*DebugStr(ObjectCellID), *ClientClassDebugStr(RepContext, HeaderCell->ObjectHeader),
					HeaderCell->ObjectHeader.ManagedContext);
				Ar.Seek(CellStartPos);
				return;
			}
			else
			{
				PREDICTS_LOG(VeryVerbose, RepContext.CallerNode, "%ls: loaded", *DebugStr(ObjectCellID));
			}
		}
		break;

		case EPredictsKind::Object:
		{
			uint32 SkipFieldsOffset{0};
			Ar << SkipFieldsOffset;
			check(SkipFieldsOffset);

			if (const bool* bNetRelevant = RepContext.ClientObjectRelevancy->Find(CellID);
				bNetRelevant && !*bNetRelevant)
			{
				PREDICTS_LOG(Verbose, RepContext.CallerNode, "%ls: irrelevant, skipping fields",
					*DebugStr(CellID));
				Ar.Seek(SkipFieldsOffset);
				break;
			}

			// The server resends the header and fields once the object is relevant to this client again.
			if (!RepContext.FindObjectWithID(CellID))
			{
				PREDICTS_LOG(Verbose, RepContext.CallerNode, "%ls: no client object, skipping fields",
					*DebugStr(CellID));
				Ar.Seek(SkipFieldsOffset);
				break;
			}

			check(RepContext.Cells->Contains(
				RepContext.Cells->FindChecked(HeaderCellIDFrom(CellID)).ObjectHeader.ClassCellID));

			uint32 NumKeys;
			Ar << NumKeys;
			if (RepContext.ClientReceivedFieldLayouts)
			{
				const FVersePredictsID ClassCellID = RepContext.Cells->FindChecked(HeaderCellIDFrom(CellID)).ObjectHeader.ClassCellID;
				const VersePredictsNet::FReceivedFieldLayout* Layout = RepContext.ClientReceivedFieldLayouts->Find(ClassCellID);
				for (uint32 J = 0; J < NumKeys && !Ar.IsError(); ++J)
				{
					uint16 WireIndex = 0;
					uint32 FieldEndOffset = 0;
					Ar << WireIndex;
					Ar << FieldEndOffset;
					const FAnsiString* VarKey = Layout ? Layout->FindName(WireIndex) : nullptr;
					if (!VarKey)
					{
						PREDICTS_LOG(Verbose, RepContext.CallerNode, "%ls: field index %u has no matching var on this client; dropped", *DebugStr(CellID), WireIndex);
						Ar.Seek(FieldEndOffset);
						continue;
					}
					PredictsLoadFieldValue(CellID, *VarKey, RepContext);
				}
				break;
			}
			for (uint32 J = 0; J < NumKeys; ++J)
			{
				FAnsiString VarKey;
				Ar << VarKey;
				PredictsLoadFieldValue(CellID, VarKey, RepContext);
			}
		}
		break;

		case EPredictsKind::Function:
		{
			FPredictsCell::FFunc FuncVal;
			PredictsSerialize(FuncVal.Context, RepContext);
			PredictsSerialize(FuncVal.SelfID, RepContext);
			PredictsSerialize(FuncVal.FuncNameStringID, RepContext);

			RepContext.ClientPendingFuncCells->Add({CellID, FuncVal});
		}
		break;

		default:
			checkf(false, TEXT("unexpected cell kind %d"), EnumToUnderlyingType(CellID.Kind()));
			break;
		}
	}
}

void PredictsSaveFieldValue(FVersePredictsID ObjectCellID, const FAnsiString& VarKey, FRepContext& RepContext)
{
	check(RepContext.Ar->IsSaving());

	FValueRef Ref;
	RepContext.GetObjectField(ObjectCellID, VarKey, Ref);
	check(Ref.IsValid());
	PredictsSerializeValue(Ref, RepContext);

	const FPredictsCell* ObjectCell = RepContext.Cells->Find(ObjectCellID);
	check(ObjectCell);
	UObject* Obj = ObjectCell->Object.Obj.Get();
	check(Obj);
	for (UObject* Referenced : RepContext.ServerCurrentFieldDependencies)
	{
		RepContext.NetRelevancyState->Dependents.FindOrAdd(Referenced).FindOrAdd(Obj).Add(VarKey);
	}
	RepContext.ServerCurrentFieldDependencies.Empty();
}

void PredictsLoadFieldValue(FVersePredictsID ObjectCellID, const FAnsiString& VarKey, FRepContext& RepContext)
{
	check(RepContext.Ar->IsLoading());

	FValueRef VarRef;
	RepContext.GetObjectField(ObjectCellID, VarKey, VarRef);
	check(VarRef.IsValid());
	PredictsSerializeValue(VarRef, RepContext);
}

static void PredictsSerializeValue(FValueRef& Value, FRepContext& RepContext)
{
	check(Value.IsValid());
	if (CastField<FObjectProperty>(Value.Prop))
	{
		PredictsSerializeObjectRef(Value, RepContext);
	}
#if WITH_VERSE_VM
	else if (CastField<FVRestValueProperty>(Value.Prop))
	{
		PredictsSerializeVRestValue(Value, RepContext);
	}
#endif
	else if (CastField<FInt64Property>(Value.Prop))
	{
		PredictsSerializePrimitiveValue<int64>(Value, RepContext);
	}
	else if (CastField<FVerseStringProperty>(Value.Prop))
	{
		PredictsSerializePrimitiveValue<Verse::FNativeString>(Value, RepContext);
	}
	else if (CastField<FDoubleProperty>(Value.Prop))
	{
		PredictsSerializePrimitiveValue<double>(Value, RepContext);
	}
	else if (CastField<FBoolProperty>(Value.Prop))
	{
		PredictsSerializePrimitiveValue<bool>(Value, RepContext);
	}
	else if (CastField<FOptionalProperty>(Value.Prop))
	{
		PredictsSerializeOption(Value, RepContext);
	}
	else if (CastField<FArrayProperty>(Value.Prop))
	{
		PredictsSerializeArray(Value, RepContext);
	}
	else if (CastField<FEnumProperty>(Value.Prop))
	{
		PredictsSerializeEnum(Value, RepContext);
	}
	else if (CastField<FStructProperty>(Value.Prop))
	{
		PredictsSerializeStruct(Value, RepContext);
	}
	else if (CastField<FMapProperty>(Value.Prop))
	{
		PredictsSerializeMap(Value, RepContext);
	}
	else
	{
		checkf(false, TEXT("unexpected property: %s"), *Value.Prop->GetClass()->GetName());
	}
}

template <typename SerializedType>
static void PredictsSerializePrimitiveValue(FValueRef& Value, FRepContext& RepContext)
{
	*RepContext.Ar << *static_cast<SerializedType*>(Value.Data);
}

static void PredictsSerializeOption(FValueRef& Value, FRepContext& RepContext)
{
	using namespace UE::Verse;

	auto* OptionProp = CastField<FOptionalProperty>(Value.Prop);
	check(OptionProp);

	uint8 HasValue;
	if (RepContext.Ar->IsSaving())
	{
		HasValue = OptionProp->IsSet(Value.Data);
	}
	*RepContext.Ar << HasValue;

	if (!HasValue)
	{
		if (RepContext.Ar->IsLoading())
		{
			OptionProp->MarkUnset(Value.Data);
		}
		return;
	}

	FValueRef InnerValue;
	InnerValue.Prop = OptionProp->GetValueProperty();
	InnerValue.Data = RepContext.Ar->IsSaving()
		? const_cast<void*>(OptionProp->GetValuePointerForRead(Value.Data))
		: OptionProp->MarkSetAndGetInitializedValuePointerToReplace(Value.Data);
	PredictsSerializeValue(InnerValue, RepContext);
}

static void PredictsSerializeEnum(FValueRef& Value, FRepContext& RepContext)
{
	auto* EnumProp = CastField<FEnumProperty>(Value.Prop);
	check(EnumProp);

	auto* NumericProp = CastField<FNumericProperty>(EnumProp->GetUnderlyingProperty());
	check(NumericProp);

	if (RepContext.Ar->IsSaving())
	{
		int64 EnumValue{NumericProp->GetSignedIntPropertyValue(Value.Data)};
		*RepContext.Ar << EnumValue;
	}
	else
	{
		int64 EnumValue;
		*RepContext.Ar << EnumValue;
		NumericProp->SetIntPropertyValue(Value.Data, EnumValue);
	}
}

static void PredictsSerializeArray(FValueRef& Value, FRepContext& RepContext)
{
	auto* ArrayProp = CastField<FArrayProperty>(Value.Prop);
	check(ArrayProp);

	FScriptArrayHelper ArrayHelper{ArrayProp, Value.Data};

	uint32 Count{0};
	if (RepContext.Ar->IsSaving())
	{
		Count = static_cast<uint32>(ArrayHelper.Num());
	}
	*RepContext.Ar << Count;

	if (RepContext.Ar->IsLoading())
	{
		ArrayHelper.Resize(Count);
	}

	for (uint32 Index = 0; Index < Count; ++Index)
	{
		FValueRef ElementValue{ArrayProp->Inner, ArrayHelper.GetRawPtr(Index)};
		PredictsSerializeValue(ElementValue, RepContext);
	}
}

static void PredictsSerializeStruct(FValueRef& Value, FRepContext& RepContext)
{
	FStructProperty* StructProp = CastField<FStructProperty>(Value.Prop);
	check(StructProp);
	UVerseStruct* VerseStruct = CastChecked<UVerseStruct>(StructProp->Struct);

	if (VerseStruct->PredictsAsNativeValue())
	{
		PredictsSerializeNativeValue(Value, RepContext);
		return;
	}
	ensureMsgf(!VerseStruct->IsUHTNative() || !VerseStruct->PredictsVars.IsEmpty(),
		TEXT("%s has no <predicts> members and replicates nothing; if its UPROPERTYs are its value, give it the predicts_native_value Verse specifier"),
		*VerseStruct->GetName());

	FArchive& Ar = *RepContext.Ar;
	if (Ar.IsSaving())
	{
		uint32 NumFields = VerseStruct->PredictsVars.Num();
		Ar << NumFields;

		PREDICTS_LOG(VeryVerbose, RepContext.CallerNode, "serializing struct %ls with %u fields",
					 *DebugStr(VerseStruct), NumFields);

		for (auto& [VarKey, PropertyName] : VerseStruct->PredictsVars)
		{
			Ar << VarKey;

			FProperty* FieldProp = VerseStruct->FindPropertyByName(PropertyName);
			check(FieldProp);
			FValueRef FieldValue{FieldProp, FieldProp->ContainerPtrToValuePtr<void>(Value.Data)};
			PredictsSerializeValue(FieldValue, RepContext);
		}
	}
	else
	{
		uint32 NumFields = 0;
		Ar << NumFields;

		for (uint32 FieldIndex = 0; FieldIndex < NumFields; ++FieldIndex)
		{
			FAnsiString VarKey;
			Ar << VarKey;

			FName* PropertyName = VerseStruct->PredictsVars.Find(VarKey);
			check(PropertyName);
			FProperty* FieldProp = VerseStruct->FindPropertyByName(*PropertyName);
			check(FieldProp);
			FValueRef FieldValue{FieldProp, FieldProp->ContainerPtrToValuePtr<void>(Value.Data)};
			PredictsSerializeValue(FieldValue, RepContext);
		}
	}
}

static bool IsPredictsNativeValueProperty(const FProperty* Prop)
{
	// A UPROPERTY whose FProperty::SerializeItem writes the same bytes on both ends of a memory archive: a scalar, a string, or a
	// non-Verse struct of such. An object reference has no wire form, and a Verse struct replicates by its own <predicts> walk.

	if (CastField<FNumericProperty>(Prop) || CastField<FBoolProperty>(Prop) || CastField<FEnumProperty>(Prop)
		|| CastField<FNameProperty>(Prop) || CastField<FStrProperty>(Prop) || CastField<FVerseStringProperty>(Prop))
	{
		return true;
	}
	if (const FStructProperty* StructProp = CastField<FStructProperty>(Prop))
	{
		// Conservative is what a native Serialize reports until its struct declares which object references it writes.
		const EPropertyObjectReferenceType AnyReferenceKind = EPropertyObjectReferenceType::Strong
			| EPropertyObjectReferenceType::Weak
			| EPropertyObjectReferenceType::Soft
			| EPropertyObjectReferenceType::Conservative;
		TArray<const FStructProperty*> EncounteredStructProps;
		if (Cast<UVerseStruct>(StructProp->Struct) != nullptr || StructProp->ContainsObjectReference(EncounteredStructProps, AnyReferenceKind))
		{
			return false;
		}

		// The nested struct is written by its own SerializeItem, whose per-property filter (FProperty::ShouldSerializeValue) ignores
		// CPF_RepSkip, keeps CPF_Transient on a non-persistent archive, and skips CPF_Deprecated when saving but not when loading.
		for (TFieldIterator<FProperty> It(StructProp->Struct); It; ++It)
		{
			if (It->HasAnyPropertyFlags(CPF_EditorOnly | CPF_RepSkip | CPF_Transient | CPF_Deprecated) || !IsPredictsNativeValueProperty(*It))
			{
				return false;
			}
		}
		return true;
	}
	return false;
}

static void PredictsSerializeNativeValue(FValueRef& Value, FRepContext& RepContext)
{
	FStructProperty* StructProp = CastField<FStructProperty>(Value.Prop);
	check(StructProp);
	FArchive& Ar = *RepContext.Ar;
	for (TFieldIterator<FProperty> It(StructProp->Struct); It; ++It)
	{
		FProperty* FieldProp = *It;
		if (FieldProp->HasAnyPropertyFlags(CPF_EditorOnly | CPF_RepSkip | CPF_Transient))
		{
			continue;
		}
		checkf(IsPredictsNativeValueProperty(FieldProp), TEXT("%s::%s: Predicts cannot carry a %s as part of a native value"),
			*StructProp->Struct->GetName(), *FieldProp->GetName(), *FieldProp->GetClass()->GetName());
		for (int32 Index = 0; Index < FieldProp->ArrayDim; ++Index)
		{
			FieldProp->SerializeItem(FStructuredArchiveFromArchive(Ar).GetSlot(), FieldProp->ContainerPtrToValuePtr<void>(Value.Data, Index), nullptr);
		}
	}
}

static void PredictsSerializeMap(FValueRef& Value, FRepContext& RepContext)
{
	FMapProperty* MapProp = CastField<FMapProperty>(Value.Prop);
	check(MapProp);

	FScriptMapHelper MapHelper{MapProp, Value.Data};

	uint32 Count = 0;
	if (RepContext.Ar->IsSaving())
	{
		Count = static_cast<uint32>(MapHelper.Num());
	}
	*RepContext.Ar << Count;

	if (RepContext.Ar->IsLoading())
	{
		MapHelper.EmptyValues();
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			int32 NewIndex = MapHelper.AddDefaultValue_Invalid_NeedsRehash();
			FValueRef KeyValue{MapProp->KeyProp, MapHelper.GetKeyPtr(NewIndex)};
			FValueRef ValValue{MapProp->ValueProp, MapHelper.GetValuePtr(NewIndex)};
			PredictsSerializeValue(KeyValue, RepContext);
			PredictsSerializeValue(ValValue, RepContext);
		}
		MapHelper.Rehash();
	}
	else
	{
		for (FScriptMapHelper::FIterator It = MapHelper.CreateIterator(); It; ++It)
		{
			FValueRef KeyValue{MapProp->KeyProp, MapHelper.GetKeyPtr(It.GetInternalIndex())};
			FValueRef ValValue{MapProp->ValueProp, MapHelper.GetValuePtr(It.GetInternalIndex())};
			PredictsSerializeValue(KeyValue, RepContext);
			PredictsSerializeValue(ValValue, RepContext);
		}
	}
}

static void PredictsSerializeObjectRefSave(UObject* Obj, FRepContext& RepContext)
{
	check(Obj);

	PREDICTS_LOG_SCOPE(VeryVerbose, FVersePredictsNode::Server(), "ObjectRefSave: %ls", *DebugStr(Obj));
	FVersePredictsID ObjectCellID = RepContext.ServerFindObjectID(Obj);
	PredictsSerialize(ObjectCellID, RepContext);

	// Obj has no object cell while the Iris handle its identity is built from is retired. The client reads the
	// invalid ID as null, and the field is sent again once Obj has a cell that is relevant to the client.
	if (!ObjectCellID.IsValid())
	{
		RepContext.ServerCurrentFieldDependencies.Add(Obj);
		return;
	}

	if (ObjectCellID.Kind() == EPredictsKind::Class)
	{
		return;
	}

	FPredictsCell* HeaderCell = RepContext.Cells->Find(HeaderCellIDFrom(ObjectCellID));
	check(HeaderCell);
	if (HeaderCell->ObjectHeader.ManagedContext != 0)
	{
		RepContext.ServerCurrentFieldDependencies.Add(Obj);
	}
}

static void PredictsSerializeObjectRefSave(FValueRef& Value, FRepContext& RepContext)
{
	UObject* Obj = *reinterpret_cast<UObject**>(Value.Data);
	PredictsSerializeObjectRefSave(Obj, RepContext);
}

static void PredictsSerializeObjectRefLoad(FValueRef& Value, FRepContext& RepContext)
{
	check(Value.IsValid());

	FVersePredictsID ObjectCellID;
	PredictsSerialize(ObjectCellID, RepContext);

	if (!ObjectCellID.IsValid())
	{
		*reinterpret_cast<TObjectPtr<UObject>*>(Value.Data) = nullptr;
		return;
	}

	UObject* Obj = RepContext.FindObjectWithID(ObjectCellID);
	if (!Obj && ObjectCellID.Kind() == EPredictsKind::VObjectStub)
	{
		Obj = RepContext.ClientTryLoadObject(ObjectCellID);
		check(Obj);
	}

	if (Obj)
	{
		*reinterpret_cast<TObjectPtr<UObject>*>(Value.Data) = Obj;
	}
	else if (ObjectCellID.IsValid())
	{
		const bool* bRelevant = RepContext.ClientObjectRelevancy ? RepContext.ClientObjectRelevancy->Find(ObjectCellID) : nullptr;
		if (bRelevant && !*bRelevant)
		{
			RepContext.bClientIrrelevantRef = true;
		}
		else
		{
			RepContext.bClientUnresolvedRef = true;
		}
	}
}

static void PredictsSerializeObjectRef(FValueRef& Value, FRepContext& RepContext)
{
	if (RepContext.Ar->IsSaving())
	{
		PredictsSerializeObjectRefSave(Value, RepContext);
	}
	else
	{
		PredictsSerializeObjectRefLoad(Value, RepContext);
	}
}

#if WITH_VERSE_VM
static void PredictsSerializeVRestValue(FValueRef& Value, FRepContext& RepContext)
{
	checkf(!RepContext.Ar->IsLoading(), TEXT("FVRestValue <predicts> net-send should only be invoked on servers"));

	// TODO: Consider AUTORTFM_DISABLE-ing this function rather than going into the open here.
	// This function is only called from the closed as a convenience for tests.
	Verse::VValue ActualValue = AutoRTFM::Open([&Value] {
		Verse::FRunningContext Context = Verse::FRunningContextPromise{};
		Verse::VRestValue* RestValue = static_cast<Verse::VRestValue*>(Value.Data);
		Verse::VValue ActualValue = RestValue->Get(Context);
		if (Verse::VRef* AsRef = ActualValue.DynamicCast<Verse::VRef>())
		{
			ActualValue = AsRef->Get(Context);
		}
		if (Verse::VClass* Class = ActualValue.DynamicCast<Verse::VClass>())
		{
			ActualValue = Verse::VValue{Class->GetUETypeChecked<UClass>()};
		}
		return ActualValue;
	});

	if (UObject* Obj = ActualValue.ExtractUObject())
	{
		PredictsSerializeObjectRefSave(Obj, RepContext);
	}
	else if (Verse::VObject* VObj = ActualValue.DynamicCast<Verse::VObject>())
	{
		PredictsSerializeVObjectStubSave(VObj, RepContext);
	}
	else
	{
		checkf(false, TEXT("unexpected VValue %s"), *DebugStr(ActualValue));
	}
}

static void PredictsSerializeVObjectStubSave(Verse::VObject* VObj, FRepContext& RepContext)
{
	PREDICTS_LOG_SCOPE(VeryVerbose, FVersePredictsNode::Server(), "save: %ls", *DebugStr(VObj));
	check(VObj);

	{
		Verse::VClass* Class = VObj->GetEmergentType()->Type->DynamicCast<Verse::VClass>();
		checkf(Class, TEXT("unexpected VValue %s"), *DebugStr(VObj));
		checkf(!Class->IsStruct(), TEXT("unexpected VValue %s"), *DebugStr(VObj));
	}

	FVersePredictsID SelfID = RepContext.ServerFindVObjectStubID(VObj);
	PredictsSerialize(SelfID, RepContext);
}
#endif

static void PredictsSerialize(FVersePredictsID& ID, FRepContext& RepContext)
{
	*RepContext.Ar << ID.Value;
}

static void PredictsSerialize(FPredictsCell::FObjectHeader& Header, FRepContext& RepContext)
{
	FArchive& Ar = *RepContext.Ar;

	PredictsSerialize(Header.ClassCellID, RepContext);
	uint8 HasManagedContext = Header.ManagedContext != 0;
	Ar << HasManagedContext;
	if (HasManagedContext)
	{
		Ar << Header.ManagedContext;
		if (Ar.IsLoading())
		{
			if (!Header.ManagedID)
			{
				Header.ManagedID = new TArray<uint8>();
			}
			else
			{
				Header.ManagedID->Reset();
			}
		}
		Ar << *Header.ManagedID;
	}
	else if (Ar.IsLoading() && Header.ManagedID)
	{
		delete Header.ManagedID;
		Header.ManagedID = nullptr;
		Header.ManagedContext = 0;
	}
}

void PredictsSerializeChunkHeader(VersePredictsNet::FChunkHeader& Header, FArchive& Ar)
{
	Ar << Header.bIsLastChunk;
	Ar << Header.ChunkOffset;
	Ar << Header.ChunkSize;
}

static bool IsValidRuntimeDiagnosticCode(uint16 DiagnosticCode)
{
	switch (static_cast<Verse::ERuntimeDiagnostic>(DiagnosticCode))
	{
#define VISIT_DIAGNOSTIC(Severity, EnumName, Description) case Verse::ERuntimeDiagnostic::EnumName:
		VERSE_RUNTIME_GLITCH_ENUM_DIAGNOSTICS(VISIT_DIAGNOSTIC)
#undef VISIT_DIAGNOSTIC
		return true;
	default:
		return false;
	}
}

static int32 GetClientErrorReportTextBudget()
{
	// Capped one below the int32 max so the load side's Size + 1 (for the null terminator) can't overflow.
	return FMath::Clamp(Verse::CVarPredictsClientErrorReportMaxTextSize.GetValueOnAnyThread(), 0, TNumericLimits<int32>::Max() - 1);
}

static bool PredictsLoadBoundedUtf8String(FUtf8String& OutString, FArchive& Ar, int32& InOutRemainingBudget)
{
	int32 Size{0};
	Ar << Size;
	if (Ar.IsError())
	{
		return false;
	}

	if (Size < 0 || Size > InOutRemainingBudget)
	{
		Ar.SetError();
		return false;
	}

	auto& StringData = OutString.GetCharArray();
	StringData.SetNumUninitialized(Size + 1);
	StringData[Size] = '\0';
	Ar.Serialize(StringData.GetData(), Size);
	if (Ar.IsError())
	{
		return false;
	}

	InOutRemainingBudget -= Size;
	return true;
}

static void PredictsSaveBoundedUtf8String(const FUtf8String& String, FArchive& Ar, int32& InOutRemainingBudget)
{
	constexpr FUtf8StringView TruncationMarker{UTF8TEXTVIEW("\n(truncated)")};

	FUtf8String TruncatedString{String};
	if (String.Len() > InOutRemainingBudget)
	{
		const int32 KeptLength{FMath::Max(0, InOutRemainingBudget - TruncationMarker.Len())};
		TruncatedString = String.Left(KeptLength);
		TruncatedString += TruncationMarker.Left(InOutRemainingBudget - KeptLength);
	}

	Ar << TruncatedString;
	InOutRemainingBudget -= TruncatedString.Len();
}

static bool PredictsSerializeClientErrorReportLoad(VersePredictsNet::FClientErrorReport& Report, FArchive& Ar)
{
	// nb: this deserializer is reading data that's typically sent from client->server; therefore
	//     the contents of Ar are untrusted.

	uint16 DiagnosticCode{0};
	Ar << DiagnosticCode;
	if (Ar.IsError())
	{
		return false;
	}

	if (!IsValidRuntimeDiagnosticCode(DiagnosticCode))
	{
		Ar.SetError();
		return false;
	}
	Report.Diagnostic = static_cast<Verse::ERuntimeDiagnostic>(DiagnosticCode);

	int32 RemainingTextBudget = GetClientErrorReportTextBudget();
	return PredictsLoadBoundedUtf8String(Report.Message, Ar, RemainingTextBudget)
		&& PredictsLoadBoundedUtf8String(Report.Callstack, Ar, RemainingTextBudget);
}

static void PredictsSerializeClientErrorReportSave(VersePredictsNet::FClientErrorReport& Report, FArchive& Ar)
{
	uint16 DiagnosticCode = static_cast<uint16>(Report.Diagnostic);
	Ar << DiagnosticCode;

	int32 RemainingTextBudget = GetClientErrorReportTextBudget();
	PredictsSaveBoundedUtf8String(Report.Message, Ar, RemainingTextBudget);
	PredictsSaveBoundedUtf8String(Report.Callstack, Ar, RemainingTextBudget);
}

bool PredictsSerializeClientErrorReport(VersePredictsNet::FClientErrorReport& Report, FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		return PredictsSerializeClientErrorReportLoad(Report, Ar);
	}
	PredictsSerializeClientErrorReportSave(Report, Ar);
	return true;
}
