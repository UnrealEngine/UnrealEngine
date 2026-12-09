// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadencePredictsVarStateSource.h"

#include "CadenceEntityStateSource.h"
#include "CadenceSceneGraphMemory.h"
#include "Component.h"
#include "Engine/World.h"
#include "Entity.h"
#include "HAL/IConsoleManager.h"
#include "IVersePredictsModule.h"
#include "PlaybackPresentation.h"
#include "PossessableComponent.h"
#include "TransformEntityComponent.h"
#include "UObject/EnumProperty.h"
#include "UObject/Package.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseStruct.h"

#include <type_traits>

DEFINE_LOG_CATEGORY_STATIC(LogCadencePredictsVarCache, Log, All);

namespace UE::CadenceSceneGraph::Private
{
	static float GPredictsVarFloatTolerance = 0.0001f;
	static FAutoConsoleVariableRef CVarPredictsVarFloatTolerance(
		TEXT("cadence.SceneGraph.PredictsVarFloatTolerance"),
		GPredictsVarFloatTolerance,
		TEXT("Largest difference between a predicted and a received float <predicts> var that still counts as a match."));

	static bool GLogPredictsVarCorrections = false;
	static FAutoConsoleVariableRef CVarLogPredictsVarCorrections(
		TEXT("cadence.SceneGraph.LogPredictsVarCorrections"),
		GLogPredictsVarCorrections,
		TEXT("Log every received <predicts> var state that differs from what the client predicted for that frame."));

	/** A capture is bytes the garbage collector never traces and that outlive the frame they were taken on, so an object reference is captured as an FWeakObjectPtr. */
	static_assert(std::is_trivially_copyable_v<FWeakObjectPtr>, "A captured object reference is copied in and out of a capture's bytes with Memcpy.");

	static bool IsCopyableVar(const FProperty& Property);
	static int32 GetCapturedSize(const FProperty& Property);

	/** One member of a struct that a capture holds, and where its capture starts within the struct's. */
	struct FCapturedStructMember
	{
		const FProperty* Property = nullptr;
		int32 CapturedOffset = 0;
	};

	/** How a capture holds a value of one struct: its members' captures back to back, in the order GetCapturedStructMembers lists them. */
	struct FCapturedStruct
	{
		/** Empty unless bCopyable. */
		TArray<FCapturedStructMember> Members;

		int32 CapturedSize = 0;

		/** Whether every member is of a type a capture can copy. */
		bool bCopyable = false;

		/** The struct this was worked out for. Invalid once that struct is regenerated or collected, when another struct may have taken its address. */
		TWeakObjectPtr<const UScriptStruct> Struct;
	};

	/** Game thread only. Keyed by the address of the struct a property holds values of, so a capture finds a struct's entry by hashing a pointer. */
	static TMap<const UScriptStruct*, FCapturedStruct>& GetCapturedStructs()
	{
		static TMap<const UScriptStruct*, FCapturedStruct> CapturedStructs;
		return CapturedStructs;
	}

	/**
	 * The members of Struct that a capture holds, in capture order; null for one the struct lists and does not have. A Verse struct's are its
	 * <predicts> members, in the order its PredictsVars lists them: nothing replicates its other members, and <predicts> code cannot read
	 * them. A struct Predicts replicates as one native value has no <predicts> members, and neither has a struct that is not a Verse struct,
	 * which only such a value holds: theirs are the properties Predicts writes for the value (PredictsSerializeNativeValue), every one but
	 * the editor-only, the unreplicated and the transient. Cadence's visual debugger lists a struct's members with its own copy of this rule
	 * (CadenceVDRecords.cpp), which has to match it.
	 */
	static void GetCapturedStructMembers(const UScriptStruct& Struct, TArray<const FProperty*, TInlineAllocator<8>>& OutMembers)
	{
		const UVerseStruct* VerseStruct = Cast<UVerseStruct>(&Struct);
		if (VerseStruct != nullptr && !VerseStruct->PredictsAsNativeValue())
		{
			for (const TPair<FAnsiString, FName>& PredictsVar : VerseStruct->PredictsVars)
			{
				OutMembers.Add(VerseStruct->FindPropertyByName(PredictsVar.Value));
			}
			return;
		}

		for (TFieldIterator<FProperty> It(&Struct); It; ++It)
		{
			if (!It->HasAnyPropertyFlags(CPF_EditorOnly | CPF_RepSkip | CPF_Transient))
			{
				OutMembers.Add(*It);
			}
		}
	}

	/** Whether a capture can hold a value of StructProperty's struct. The first call for a struct works out how, and comes before any value of it is captured: only the vars GetCachedPredictsVars found copyable are. */
	static bool IsCopyableStruct(const FStructProperty& StructProperty)
	{
		TMap<const UScriptStruct*, FCapturedStruct>& CapturedStructs = GetCapturedStructs();
		const UScriptStruct* Struct = StructProperty.Struct.Get();
		const FCapturedStruct* Cached = CapturedStructs.Find(Struct);
		if (Cached != nullptr && Cached->Struct.Get() == Struct)
		{
			return Cached->bCopyable;
		}

		/** Entries of structs that are gone are dropped before a new struct is added, the one at this struct's address among them, so the map holds live structs only. */
		LLM_SCOPE_BYTAG(Cadence_SceneGraph);
		for (auto It = CapturedStructs.CreateIterator(); It; ++It)
		{
			if (!It->Value.Struct.IsValid())
			{
				It.RemoveCurrent();
			}
		}

		/** Worked out aside and added when done: a member that is a struct adds its own entry meanwhile. */
		FCapturedStruct Captured;
		Captured.bCopyable = true;

		TArray<const FProperty*, TInlineAllocator<8>> Members;
		GetCapturedStructMembers(*Struct, Members);
		for (const FProperty* Member : Members)
		{
			/** A static array is several values, which a capture has no rule for. */
			if (Member == nullptr || Member->ArrayDim != 1 || !IsCopyableVar(*Member))
			{
				/** TODO: one member a capture cannot hold (a string, an array, a map) leaves the whole struct uncached. Caching its other members needs that member's received value written to the live struct when the field is claimed. */
				Captured = FCapturedStruct();
				break;
			}

			Captured.Members.Add(FCapturedStructMember{Member, Captured.CapturedSize});
			Captured.CapturedSize += GetCapturedSize(*Member);
		}

		Captured.Struct = Struct;
		const bool bCopyable = Captured.bCopyable;
		CapturedStructs.Add(Struct, MoveTemp(Captured));
		return bCopyable;
	}

	/** How a capture holds a value of StructProperty's struct, which IsCopyableStruct found copyable while this struct was the one at its address, so the entry found is this struct's. */
	static const FCapturedStruct& GetCapturedStruct(const FStructProperty& StructProperty)
	{
		return GetCapturedStructs().FindChecked(StructProperty.Struct.Get());
	}

	/** Plain values a capture copies byte for byte, object references, structs whose members are all copyable, and options of any of those. */
	static bool IsCopyableVar(const FProperty& Property)
	{
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(&Property))
		{
			return IsCopyableVar(*OptionalProperty->GetValueProperty());
		}
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(&Property))
		{
			return IsCopyableStruct(*StructProperty);
		}
		return Property.IsA<FInt64Property>() || Property.IsA<FDoubleProperty>() || Property.IsA<FBoolProperty>() || Property.IsA<FEnumProperty>() || Property.IsA<FObjectProperty>();
	}

	/** Bools are copied through their accessors, since a bool property may be a bitfield. An option is captured as a set byte followed by its value's capture, whichever layout its property gives it. A struct is captured as its members' captures back to back (FCapturedStruct). Cadence's visual debugger decodes captures with its own copy of this rule (CadenceVDRecords.cpp), which has to match it. */
	static int32 GetCapturedSize(const FProperty& Property)
	{
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(&Property))
		{
			return 1 + GetCapturedSize(*OptionalProperty->GetValueProperty());
		}
		if (Property.IsA<FBoolProperty>())
		{
			return 1;
		}
		if (Property.IsA<FObjectProperty>())
		{
			return sizeof(FWeakObjectPtr);
		}
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(&Property))
		{
			return GetCapturedStruct(*StructProperty).CapturedSize;
		}
		return Property.GetSize();
	}

	/** A capture packs its values back to back, so a captured reference is not aligned for an FWeakObjectPtr. */
	static FWeakObjectPtr ReadCapturedObject(const uint8* Captured)
	{
		FWeakObjectPtr Reference;
		FMemory::Memcpy(&Reference, Captured, sizeof(FWeakObjectPtr));
		return Reference;
	}

	/** Whether a captured option of a ValueProperty restores as set. A set option of a class type holds an object, so one whose captured object is gone restores as unset. */
	static bool IsCapturedOptionSet(const FProperty& ValueProperty, const uint8* Captured)
	{
		return *Captured != 0 && (!ValueProperty.IsA<FObjectProperty>() || ReadCapturedObject(Captured + 1).Get() != nullptr);
	}

	static void CaptureValue(const FProperty& Property, const void* Value, uint8* Captured)
	{
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(&Property))
		{
			const FProperty& ValueProperty = *OptionalProperty->GetValueProperty();
			const bool bSet = OptionalProperty->IsSet(Value);
			*Captured = bSet ? 1 : 0;
			if (bSet)
			{
				CaptureValue(ValueProperty, OptionalProperty->GetValuePointerForRead(Value), Captured + 1);
			}
			else
			{
				FMemory::Memzero(Captured + 1, GetCapturedSize(ValueProperty));
			}
		}
		else if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(&Property))
		{
			*Captured = BoolProperty->GetPropertyValue(Value) ? 1 : 0;
		}
		else if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(&Property))
		{
			const FWeakObjectPtr Reference(ObjectProperty->GetObjectPropertyValue(Value));
			FMemory::Memcpy(Captured, &Reference, sizeof(FWeakObjectPtr));
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(&Property))
		{
			for (const FCapturedStructMember& Member : GetCapturedStruct(*StructProperty).Members)
			{
				CaptureValue(*Member.Property, Member.Property->ContainerPtrToValuePtr<void>(Value), Captured + Member.CapturedOffset);
			}
		}
		else
		{
			FMemory::Memcpy(Captured, Value, Property.GetSize());
		}
	}

	static void RestoreValue(const FProperty& Property, const uint8* Captured, void* Value)
	{
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(&Property))
		{
			const FProperty& ValueProperty = *OptionalProperty->GetValueProperty();
			if (IsCapturedOptionSet(ValueProperty, Captured))
			{
				RestoreValue(ValueProperty, Captured + 1, OptionalProperty->MarkSetAndGetInitializedValuePointerToReplace(Value));
			}
			else
			{
				OptionalProperty->MarkUnset(Value);
			}
		}
		else if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(&Property))
		{
			BoolProperty->SetPropertyValue(Value, *Captured != 0);
		}
		else if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(&Property))
		{
			/** Null once the referenced object is destroyed or marked as garbage. Assigned through the value itself: SetObjectPropertyValue leaves a non-nullable property, which a Verse class-typed var is, unchanged when handed null. */
			ObjectProperty->GetObjectPtrPropertyValueRef(Value) = ReadCapturedObject(Captured).Get();
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(&Property))
		{
			for (const FCapturedStructMember& Member : GetCapturedStruct(*StructProperty).Members)
			{
				RestoreValue(*Member.Property, Captured + Member.CapturedOffset, Member.Property->ContainerPtrToValuePtr<void>(Value));
			}
		}
		else
		{
			FMemory::Memcpy(Value, Captured, Property.GetSize());
		}
	}

	/** A capture packs its values back to back, so a captured float is read through a copy. */
	static double ReadCapturedFloat(const uint8* Captured)
	{
		double Value = 0.0;
		FMemory::Memcpy(&Value, Captured, sizeof(double));
		return Value;
	}

	/** Where the floats of a value captured at CapturedOffset sit: the value itself when it is a float, and every float member of a struct, the structs inside it included; an option's value is none. */
	static void AppendCapturedFloatOffsets(const FProperty& Property, int32 CapturedOffset, TArray<int32>& OutOffsets)
	{
		if (Property.IsA<FDoubleProperty>())
		{
			OutOffsets.Add(CapturedOffset);
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(&Property))
		{
			for (const FCapturedStructMember& Member : GetCapturedStruct(*StructProperty).Members)
			{
				AppendCapturedFloatOffsets(*Member.Property, CapturedOffset + Member.CapturedOffset, OutOffsets);
			}
		}
	}

	static bool CapturedValuesMatch(const FProperty& Property, const uint8* A, const uint8* B)
	{
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(&Property))
		{
			const FProperty& ValueProperty = *OptionalProperty->GetValueProperty();
			const bool bSetA = IsCapturedOptionSet(ValueProperty, A);
			const bool bSetB = IsCapturedOptionSet(ValueProperty, B);
			return bSetA == bSetB && (!bSetA || CapturedValuesMatch(ValueProperty, A + 1, B + 1));
		}
		if (Property.IsA<FDoubleProperty>())
		{
			double ValueA = 0.0;
			double ValueB = 0.0;
			FMemory::Memcpy(&ValueA, A, sizeof(double));
			FMemory::Memcpy(&ValueB, B, sizeof(double));
			/** Equal values agree before the subtraction: two equal infinities differ by NaN, and two NaNs never compare equal, so without this every such payload would count as a mispredict. */
			return ValueA == ValueB || (FMath::IsNaN(ValueA) && FMath::IsNaN(ValueB)) || FMath::Abs(ValueA - ValueB) <= GPredictsVarFloatTolerance;
		}
		if (Property.IsA<FObjectProperty>())
		{
			/** Two references whose objects are gone both restore as null, and FWeakObjectPtr counts them equal. */
			return ReadCapturedObject(A) == ReadCapturedObject(B);
		}
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(&Property))
		{
			for (const FCapturedStructMember& Member : GetCapturedStruct(*StructProperty).Members)
			{
				if (!CapturedValuesMatch(*Member.Property, A + Member.CapturedOffset, B + Member.CapturedOffset))
				{
					return false;
				}
			}
			return true;
		}
		return FMemory::Memcmp(A, B, GetCapturedSize(Property)) == 0;
	}

	static FString FormatCapturedValue(const FProperty& Property, const uint8* Captured)
	{
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(&Property))
		{
			const FProperty& ValueProperty = *OptionalProperty->GetValueProperty();
			if (!IsCapturedOptionSet(ValueProperty, Captured))
			{
				return TEXT("false");
			}
			return FString::Printf(TEXT("option{%s}"), *FormatCapturedValue(ValueProperty, Captured + 1));
		}
		if (Property.IsA<FBoolProperty>())
		{
			return *Captured != 0 ? TEXT("true") : TEXT("false");
		}
		if (Property.IsA<FObjectProperty>())
		{
			return GetNameSafe(ReadCapturedObject(Captured).Get());
		}
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(&Property))
		{
			TArray<FString> Members;
			for (const FCapturedStructMember& Member : GetCapturedStruct(*StructProperty).Members)
			{
				Members.Add(FString::Printf(TEXT("%s=%s"), *Member.Property->GetName(), *FormatCapturedValue(*Member.Property, Captured + Member.CapturedOffset)));
			}
			return FString::Printf(TEXT("{%s}"), *FString::Join(Members, TEXT(", ")));
		}

		/** A capture packs its values back to back, so a captured number is not aligned for its type: the typed reads below get a copy that is. */
		alignas(8) uint8 AlignedValue[8] = {};
		if (Property.GetSize() > static_cast<int32>(sizeof(AlignedValue)))
		{
			return TEXT("?");
		}
		FMemory::Memcpy(AlignedValue, Captured, Property.GetSize());

		if (const FDoubleProperty* DoubleProperty = CastField<FDoubleProperty>(&Property))
		{
			return FString::Printf(TEXT("%f"), DoubleProperty->GetFloatingPointPropertyValue(AlignedValue));
		}
		if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(&Property))
		{
			return FString::Printf(TEXT("%lld"), EnumProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(AlignedValue));
		}
		if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(&Property))
		{
			return FString::Printf(TEXT("%lld"), NumericProperty->GetSignedIntPropertyValue(AlignedValue));
		}
		return TEXT("?");
	}
}

TArray<FProperty*> UE::CadenceSceneGraph::GetCachedPredictsVars(const UVerseClass& Class)
{
	using namespace UE::CadenceSceneGraph::Private;

	static TMap<TWeakObjectPtr<const UVerseClass>, TArray<FProperty*>> CachedVarsByClass;
	if (const TArray<FProperty*>* Cached = CachedVarsByClass.Find(&Class))
	{
		return *Cached;
	}

	LLM_SCOPE_BYTAG(Cadence_SceneGraph);
	/** A regenerated or collected class leaves a dead key behind; dropped before a new class is added, so the map holds live classes only. */
	for (auto It = CachedVarsByClass.CreateIterator(); It; ++It)
	{
		if (!It->Key.IsValid())
		{
			It.RemoveCurrent();
		}
	}

	TArray<FProperty*>& Vars = CachedVarsByClass.Add(&Class);
	Class.ForEachClassInHierarchy([&Class, &Vars](const UVerseClass* Declaring)
	{
		for (const TPair<FAnsiString, FPredictsVarInfo>& Var : Declaring->PredictsVars)
		{
			FProperty* Property = Var.Value.bExtern ? nullptr : Class.FindPropertyByName(Var.Value.PropertyName);

			/** Verse emits every non-var member read-only, and a constant never needs restoring. */
			if (Property == nullptr || Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly) || Vars.Contains(Property))
			{
				continue;
			}

			if (!IsCopyableVar(*Property))
			{
				UE_LOGF(LogCadencePredictsVarCache, Log, "%ls.%ls is not cached for resimulation: only int, float, logic, enum and object reference <predicts> vars, structs made of those, and options of those, are.",
					*Class.GetName(), *Property->GetName());
				continue;
			}

			Vars.Add(Property);
		}
		return true;
	});
	return Vars;
}

bool UE::CadenceSceneGraph::HasUncachedPredictsVars(const UVerseClass& Class)
{
	bool bUncached = false;
	Class.ForEachClassInHierarchy([&Class, &bUncached](const UVerseClass* Declaring)
	{
		for (const TPair<FAnsiString, FPredictsVarInfo>& Var : Declaring->PredictsVars)
		{
			const FProperty* Property = Var.Value.bExtern ? nullptr : Class.FindPropertyByName(Var.Value.PropertyName);
			bUncached |= Property != nullptr && !Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly) && !UE::CadenceSceneGraph::Private::IsCopyableVar(*Property);
		}
		return !bUncached;
	});
	return bUncached;
}

FCadencePredictsVarStateSource::FCadencePredictsVarStateSource(UObject& InObject, const TArray<FProperty*>& InVars)
	: Object(&InObject)
	, Vars(InVars)
{
	Offsets.Reserve(Vars.Num());
	for (const FProperty* Property : Vars)
	{
		Offsets.Add(StateSize);
		UE::CadenceSceneGraph::Private::AppendCapturedFloatOffsets(*Property, StateSize, FloatOffsets);
		StateSize += UE::CadenceSceneGraph::Private::GetCapturedSize(*Property);
	}
	ServerKnown.Init(false, Vars.Num());
}

void FCadencePredictsVarStateSource::FillUnknownVarsFromLive(const UObject& Live)
{
	for (int32 VarIndex = 0; VarIndex < Vars.Num(); ++VarIndex)
	{
		if (!ServerKnown[VarIndex])
		{
			UE::CadenceSceneGraph::Private::CaptureValue(*Vars[VarIndex], Vars[VarIndex]->ContainerPtrToValuePtr<void>(&Live), ServerState.GetData() + Offsets[VarIndex]);
		}
	}
}

bool FCadencePredictsVarStateSource::NoteReceivedFieldsUntracked(TArrayView<FPredictsReceivedField> Fields)
{
	using namespace UE::CadenceSceneGraph::Private;
	const UObject* Live = Object.Get();
	if (Live == nullptr)
	{
		return false;
	}
	if (ServerState.Num() != StateSize)
	{
		LLM_SCOPE_BYTAG(Cadence_SceneGraph);
		ServerState.SetNumZeroed(StateSize);
		FillUnknownVarsFromLive(*Live);
	}
	bool bCarriedRecordedVar = false;
	for (const FPredictsReceivedField& Field : Fields)
	{
		const int32 VarIndex = Vars.IndexOfByKey(Field.Property);
		if (VarIndex != INDEX_NONE && Field.Value != nullptr)
		{
			CaptureValue(*Vars[VarIndex], Field.Value, ServerState.GetData() + Offsets[VarIndex]);
			ServerKnown[VarIndex] = true;
			bCarriedRecordedVar = true;
		}
	}
	return bCarriedRecordedVar;
}

void FCadencePredictsVarStateSource::ReviseCapturedPlaybackState(UCadenceStateCacheSubsystem& Cache, uint64 CallFrame)
{
	const UObject* Live = Object.Get();
	if (Live == nullptr || !Cache.IsTrackedBy(Live, *this))
	{
		return;
	}

	TArray<uint8> CurrentBytes;
	SaveOpaqueState_GameThread(CurrentBytes);
	if (CurrentBytes.Num() != StateSize)
	{
		return;
	}

	Cache.ReviseCapturedStates(Live, [CallFrame, &CurrentBytes](uint64 Frame, FCadenceSourceState& State)
	{
		if (Frame <= CallFrame)
		{
			return false;
		}
		State.Opaque = CurrentBytes;
		return true;
	});
}

bool FCadencePredictsVarStateSource::ConsumeReceivedFields(UCadenceStateCacheSubsystem& Cache, uint64 LocalFrame, TArrayView<FPredictsReceivedField> Fields, int64 ServerStamp)
{
	using namespace UE::CadenceSceneGraph::Private;

	UObject* Live = Object.Get();
	if (Live == nullptr)
	{
		return false;
	}

	/** The frame's recorded prediction: what a var no payload has ever carried keeps saying, since the server's value for it is unknown and judging the client against its own earlier guess corrected it to that guess for the rest of the session (SOL-10480); the vars the payloads before tracking carried are known already (NoteReceivedFieldsUntracked). */
	TArray<uint8> Predicted;
	/** Read only when something needs it: a var still server-unknown, an unsized state, or the correction log; a capture a coalesced resim stepped over holds the forward pass, not a prediction a resim stands behind, so the live values stand in there. */
	const bool bNeedsPrediction = ServerState.Num() != StateSize || ServerKnown.CountSetBits() < Vars.Num() || GLogPredictsVarCorrections;
	const bool bPredicted = bNeedsPrediction && !Cache.IsCaptureStale(LocalFrame) && Cache.ReadRecordedOpaqueState(Live, LocalFrame, Predicted) && Predicted.Num() == StateSize;
	if (ServerState.Num() != StateSize)
	{
		if (!bPredicted)
		{
			ServerState.Reset();
			return false;
		}
		LLM_SCOPE_BYTAG(Cadence_SceneGraph);
		ServerState = Predicted;
	}
	else if (bPredicted)
	{
		for (int32 VarIndex = 0; VarIndex < Vars.Num(); ++VarIndex)
		{
			if (!ServerKnown[VarIndex])
			{
				FMemory::Memcpy(ServerState.GetData() + Offsets[VarIndex], Predicted.GetData() + Offsets[VarIndex], GetCapturedSize(*Vars[VarIndex]));
			}
		}
	}
	else
	{
		/** No prediction recorded at the frame: the live values stand in, never a stale or a zero-filled one. */
		FillUnknownVarsFromLive(*Live);
	}

	TArray<int32, TInlineAllocator<8>> MergedFields;
	for (int32 FieldIndex = 0; FieldIndex < Fields.Num(); ++FieldIndex)
	{
		const int32 VarIndex = Vars.IndexOfByKey(Fields[FieldIndex].Property);
		if (VarIndex != INDEX_NONE && Fields[FieldIndex].Value != nullptr)
		{
			CaptureValue(*Vars[VarIndex], Fields[FieldIndex].Value, ServerState.GetData() + Offsets[VarIndex]);
			ServerKnown[VarIndex] = true;
			MergedFields.Add(FieldIndex);
		}
	}

	if (MergedFields.IsEmpty())
	{
		return false;
	}

	if (GLogPredictsVarCorrections && bPredicted && !OpaqueStatesMatch_GameThread(Predicted, ServerState))
	{
		const UWorld* World = Live->GetWorld();
		UE_LOGF(LogCadencePredictsVarCache, Log, "[%ls PIE%d] %ls landed state differs from the prediction at LocalFrame=%llu, before alignment: %ls",
			World ? *World->GetName() : TEXT("None"), World ? World->GetOutermost()->GetPIEInstanceID() : INDEX_NONE,
			*Live->GetName(), LocalFrame, *DescribeDifferences(Predicted, ServerState));
	}

	/** Claimed only when the cache took the state: otherwise the stock write applies the values now, as before tracking. */
	const bool bTaken = Cache.TryConsumeAuthoritativeOpaqueState(Live, LocalFrame, ServerState, ServerStamp);
	if (bTaken)
	{
		for (const int32 FieldIndex : MergedFields)
		{
			Fields[FieldIndex].bClaimed = true;
		}
	}
	return bTaken;
}

const FBodyInstance* FCadencePredictsVarStateSource::FindRecordsPhysicsBodyForVD() const
{
	/** The visual debugger files the vars under the particle of the entity they belong to: the object itself when it is an entity, else its component's entity. Any other object has none. */
	const UObject* Live = Object.Get();
	const verse::entity* Entity = Cast<verse::entity>(Live);
	if (Entity == nullptr)
	{
		const verse::component* Component = Cast<verse::component>(Live);
		Entity = Component ? Component->GetEntity() : nullptr;
	}
	return UE::CadenceSceneGraph::FindEntityOrDescendantBody(Entity);
}

const UObject* FCadencePredictsVarStateSource::GetRecordsOwnerObjectForVD() const
{
	/** The entity's own source correlates on its transform_component, so the vars are filed under that source's game-thread particle. */
	const UObject* Live = Object.Get();
	const verse::entity* Entity = Cast<verse::entity>(Live);
	if (Entity == nullptr)
	{
		const verse::component* Component = Cast<verse::component>(Live);
		Entity = Component ? Component->GetEntity() : nullptr;
	}
	return Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;
}

bool FCadencePredictsVarStateSource::RecordsInputsForVD() const
{
	/** The object belongs to an entity whose own source files the inputs; this source reports the entity's player only so a resim re-fires its input. */
	return false;
}

bool FCadencePredictsVarStateSource::ReadState_GameThread(FCadenceBodyState& OutState) const
{
	return Object.IsValid();
}

bool FCadencePredictsVarStateSource::RestoreState_GameThread(const FCadenceBodyState& State)
{
	return Object.IsValid();
}

bool FCadencePredictsVarStateSource::IsValid_GameThread() const
{
	return Object.IsValid();
}

bool FCadencePredictsVarStateSource::IsServerStateInFlight_GameThread() const
{
	const UObject* Live = Object.Get();
	return Live != nullptr && VersePredicts().ClientIsStateInFlight(*Live);
}

ECadenceStateFields FCadencePredictsVarStateSource::GetComparedFields() const
{
	return ECadenceStateFields::None;
}

ECadenceServerSends FCadencePredictsVarStateSource::GetServerSends_GameThread() const
{
	/** A sound or particle cue confirms or takes back its own predicted playback at its own deadline (UE::SceneGraphPlayback): the misprediction timeout leaves its vars to it. */
	const UObject* Live = Object.Get();
	if (Live != nullptr && UE::SceneGraphPlayback::IsCue(*Live))
	{
		return ECadenceServerSends::Never;
	}
	return HoldsEveryServerVar() ? ECadenceServerSends::OnChange : ECadenceServerSends::Unknown;
}

void FCadencePredictsVarStateSource::ReadServerState_GameThread(TOptional<FCadenceBodyState>& OutSummary, TArray<uint8>& OutOpaque) const
{
	/** The values the payloads so far carried, once they carried every var: a state holding a var none carried would put that var back to a guess of the client's when it lands. */
	if (HoldsEveryServerVar())
	{
		OutOpaque = ServerState;
	}
}

void FCadencePredictsVarStateSource::SaveOpaqueState_GameThread(TArray<uint8>& OutBytes) const
{
	const UObject* Live = Object.Get();
	if (Live == nullptr)
	{
		return;
	}

	OutBytes.SetNumUninitialized(StateSize);
	for (int32 VarIndex = 0; VarIndex < Vars.Num(); ++VarIndex)
	{
		UE::CadenceSceneGraph::Private::CaptureValue(*Vars[VarIndex], Vars[VarIndex]->ContainerPtrToValuePtr<void>(Live), OutBytes.GetData() + Offsets[VarIndex]);
	}
}

void FCadencePredictsVarStateSource::LoadOpaqueState_GameThread(TConstArrayView<uint8> Bytes)
{
	/** Empty for a frame captured before this source was tracked: the vars keep their values. A source with no vars has nothing to restore. */
	UObject* Live = Object.Get();
	if (Live == nullptr || Bytes.Num() != StateSize || Vars.IsEmpty())
	{
		return;
	}

	for (int32 VarIndex = 0; VarIndex < Vars.Num(); ++VarIndex)
	{
		UE::CadenceSceneGraph::Private::RestoreValue(*Vars[VarIndex], Bytes.GetData() + Offsets[VarIndex], Vars[VarIndex]->ContainerPtrToValuePtr<void>(Live));
	}

	UE::SceneGraphPlayback::MarkPlaybackDirtyIfCue(*Live);
}

bool FCadencePredictsVarStateSource::OpaqueStatesMatch_GameThread(TConstArrayView<uint8> Predicted, TConstArrayView<uint8> Authoritative) const
{
	if (Predicted.Num() != StateSize || Authoritative.Num() != StateSize)
	{
		return false;
	}

	/** A var no payload has carried has no server value to differ from: it never fails a compare, the landing's or the misprediction timeout's. */
	for (int32 VarIndex = 0; VarIndex < Vars.Num(); ++VarIndex)
	{
		if (ServerKnown.IsValidIndex(VarIndex) && !ServerKnown[VarIndex])
		{
			continue;
		}
		if (!UE::CadenceSceneGraph::Private::CapturedValuesMatch(*Vars[VarIndex], Predicted.GetData() + Offsets[VarIndex], Authoritative.GetData() + Offsets[VarIndex]))
		{
			return false;
		}
	}
	return true;
}

bool FCadencePredictsVarStateSource::InterpolateOpaqueState_GameThread(TConstArrayView<uint8> Base, TConstArrayView<uint8> Start, TConstArrayView<uint8> End, double Alpha, TArray<uint8>& OutBytes) const
{
	using namespace UE::CadenceSceneGraph::Private;

	if (FloatOffsets.IsEmpty() || Base.Num() != StateSize || Start.Num() != StateSize || End.Num() != StateSize)
	{
		return false;
	}
	OutBytes.Reset(StateSize);
	OutBytes.Append(Base.GetData(), Base.Num());
	const double T = FMath::Clamp(Alpha, 0.0, 1.0);
	for (const int32 FloatOffset : FloatOffsets)
	{
		const double StartValue = ReadCapturedFloat(Start.GetData() + FloatOffset);
		const double EndValue = ReadCapturedFloat(End.GetData() + FloatOffset);
		const double Value = FMath::Lerp(StartValue, EndValue, T);
		if (FMath::IsFinite(StartValue) && FMath::IsFinite(EndValue) && FMath::IsFinite(Value))
		{
			FMemory::Memcpy(OutBytes.GetData() + FloatOffset, &Value, sizeof(double));
		}
	}
	return true;
}

bool FCadencePredictsVarStateSource::JudgeAlignedOpaqueState_GameThread(TConstArrayView<uint8> Predicted, TConstArrayView<uint8> Aligned, TConstArrayView<uint8> Landed, TConstArrayView<uint8> PreviousLanded, double StepsSincePreviousLanded, double FractionTolerance, FString* OutDifferences) const
{
	using namespace UE::CadenceSceneGraph::Private;

	if (Predicted.Num() != StateSize || Aligned.Num() != StateSize || Landed.Num() != StateSize)
	{
		return false;
	}
	const bool bHasPrevious = PreviousLanded.Num() == StateSize;
	const bool bJudgeFloatsAligned = FractionTolerance > 0.0;

	/** A flag, count or reference is not integrated by the step, whose extra handler run may flip it: it is judged as it landed, on a copy of the prediction whose floats hold the landed values, those being judged once aligned. */
	TArray<uint8> PredictedAsLanded(Predicted.GetData(), Predicted.Num());
	if (bJudgeFloatsAligned)
	{
		for (const int32 FloatOffset : FloatOffsets)
		{
			FMemory::Memcpy(PredictedAsLanded.GetData() + FloatOffset, Landed.GetData() + FloatOffset, sizeof(double));
		}
	}

	bool bMatches = true;
	int32 FloatIndex = 0;
	for (int32 VarIndex = 0; VarIndex < Vars.Num(); ++VarIndex)
	{
		/** The var's floats are the next ones listed, up to where its capture ends. */
		const int32 FirstFloat = FloatIndex;
		const int32 VarEnd = Offsets.IsValidIndex(VarIndex + 1) ? Offsets[VarIndex + 1] : StateSize;
		while (FloatIndex < FloatOffsets.Num() && FloatOffsets[FloatIndex] < VarEnd)
		{
			++FloatIndex;
		}
		if (ServerKnown.IsValidIndex(VarIndex) && !ServerKnown[VarIndex])
		{
			continue;
		}
		const FProperty& Var = *Vars[VarIndex];
		const uint8* PredictedValue = Predicted.GetData() + Offsets[VarIndex];
		const uint8* AlignedValue = Aligned.GetData() + Offsets[VarIndex];
		const uint8* LandedValue = Landed.GetData() + Offsets[VarIndex];
		bool bVarMatches = CapturedValuesMatch(Var, PredictedAsLanded.GetData() + Offsets[VarIndex], LandedValue);
		for (int32 Index = FirstFloat; bVarMatches && bJudgeFloatsAligned && Index < FloatIndex; ++Index)
		{
			const int32 FloatOffset = FloatOffsets[Index];
			const double AlignedFloat = ReadCapturedFloat(Aligned.GetData() + FloatOffset);
			const double LandedFloat = ReadCapturedFloat(Landed.GetData() + FloatOffset);
			/** The scale is what the server moved the float by per step since its previous landing, two landings in one slot or a gap after a resim counting for their steps: one the server left alone is compared exactly; without a previous landing, what the alignment step moved it by. */
			const double Moved = bHasPrevious ? FMath::Abs(LandedFloat - ReadCapturedFloat(PreviousLanded.GetData() + FloatOffset)) / StepsSincePreviousLanded : FMath::Abs(AlignedFloat - LandedFloat);
			bVarMatches = FMath::Abs(ReadCapturedFloat(Predicted.GetData() + FloatOffset) - AlignedFloat) <= static_cast<double>(GPredictsVarFloatTolerance) + FractionTolerance * Moved;
		}
		if (bVarMatches)
		{
			continue;
		}
		bMatches = false;
		if (OutDifferences == nullptr)
		{
			return false;
		}
		OutDifferences->Append(FString::Printf(TEXT("%s%s predicted=%s aligned=%s landed=%s"), OutDifferences->IsEmpty() ? TEXT("") : TEXT(", "), *Var.GetName(),
			*FormatCapturedValue(Var, PredictedValue), *FormatCapturedValue(Var, AlignedValue), *FormatCapturedValue(Var, LandedValue)));
	}
	return bMatches;
}

void FCadencePredictsVarStateSource::LoadOpaqueStateAfterSkip_GameThread(TConstArrayView<uint8> Predicted, TConstArrayView<uint8> Landed)
{
	using namespace UE::CadenceSceneGraph::Private;

	if (Predicted.Num() != StateSize || Landed.Num() != StateSize)
	{
		LoadOpaqueState_GameThread(Landed);
		return;
	}
	/** The floats the step integrated keep the prediction the judge accepted, so their timeline stays whole; a flag, count or reference takes the server's value, as a skip always gave it. */
	TArray<uint8> Merged(Landed.GetData(), Landed.Num());
	for (const int32 FloatOffset : FloatOffsets)
	{
		FMemory::Memcpy(Merged.GetData() + FloatOffset, Predicted.GetData() + FloatOffset, sizeof(double));
	}
	LoadOpaqueState_GameThread(Merged);
}

FString FCadencePredictsVarStateSource::DescribeDifferences(TConstArrayView<uint8> Predicted, TConstArrayView<uint8> Authoritative) const
{
	using namespace UE::CadenceSceneGraph::Private;

	if (Predicted.Num() != StateSize || Authoritative.Num() != StateSize)
	{
		return TEXT("no prediction cached for that frame");
	}

	TArray<FString> Differences;
	for (int32 VarIndex = 0; VarIndex < Vars.Num(); ++VarIndex)
	{
		const uint8* PredictedValue = Predicted.GetData() + Offsets[VarIndex];
		const uint8* AuthoritativeValue = Authoritative.GetData() + Offsets[VarIndex];
		if ((!ServerKnown.IsValidIndex(VarIndex) || ServerKnown[VarIndex]) && !CapturedValuesMatch(*Vars[VarIndex], PredictedValue, AuthoritativeValue))
		{
			Differences.Add(FString::Printf(TEXT("%s predicted=%s server=%s"), *Vars[VarIndex]->GetName(),
				*FormatCapturedValue(*Vars[VarIndex], PredictedValue), *FormatCapturedValue(*Vars[VarIndex], AuthoritativeValue)));
		}
	}
	return FString::Join(Differences, TEXT(", "));
}

const APlayerState* FCadencePredictsVarStateSource::GetDrivingPlayer_GameThread() const
{
	/** A var-only divergence replays the input of whoever possesses the object's entity. */
	const verse::entity* Entity = Cast<verse::entity>(FindDriverKey());
	const verse::possessable_component* Possessable = Entity ? Entity->GetComponentByType<verse::possessable_component>() : nullptr;
	return Possessable ? Possessable->ResolvePossessingPlayerState() : nullptr;
}

UObject* FCadencePredictsVarStateSource::FindDriverKey() const
{
	verse::component* Component = Cast<verse::component>(Object.Get());
	UObject* ComponentEntity = Component ? Component->GetEntity() : nullptr;
	return ComponentEntity != nullptr ? ComponentEntity : UE::CadenceSceneGraph::GetDriverKey(Object.Get());
}

void FCadencePredictsVarStateSource::GetDrivingPlayers_GameThread(TArray<const APlayerState*>& OutPlayers) const
{
	/** A var-only divergence replays the input of whoever drives the object's entity, or the object itself when no entity holds it: the players its handlers subscribe to, and the one possessing it. */
	const UObject* DriverKey = FindDriverKey();
	const verse::entity* Entity = Cast<verse::entity>(DriverKey);
	UE::CadenceSceneGraph::ResolveDrivingPlayers(DriverKey, Entity ? Entity->GetComponentByType<verse::possessable_component>() : nullptr, OutPlayers);
}

FString FCadencePredictsVarStateSource::GetDebugName() const
{
	return FString::Printf(TEXT("%s (predicts vars)"), *GetNameSafe(Object.Get()));
}
