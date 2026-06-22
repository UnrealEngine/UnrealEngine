// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArchetypeHash/ArchetypeHash.h"

#include "Hash/Blake3.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/StructuredArchive.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "UObject/Object.h"
#include "UObject/OverridableManager.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/PropertyOptional.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/UnrealType.h"

// Gated on WITH_EDITORONLY_DATA (the override manager / FOverridableManager is WITH_EDITORONLY_DATA, not
// WITH_EDITOR). This lets ComputeArchetypeHash compile and run in editor-data-enabled low-level test
// targets (e.g. FoundationTests) that build with WITH_EDITOR=0.
#if WITH_EDITORONLY_DATA

namespace UE::ArchetypeHash::Private
{

// Declared up front so FBlake3HashArchive can route object references through the one canonical
// reference encoder (see operator<< overloads below). HashRoot is the single immutable top-level
// object; all ownership/path decisions are made against it, never a re-rooted sub-object.
static void HashReferenceInto(FBlake3& Hasher, UObject* Ref, const UObject* HashRoot, const FArchetypeHashOptions& Options, int32 Depth, TSet<const UObject*>& Visited);

/**FArchive that forwards every Serialize() call into an FBlake3 hasher. Object references reached
 * during SerializeItem are routed through HashReferenceInto so they hash identically to references
 * reached by the override walk (owned -> recurse content; external -> class + path; null -> [Null]). */
class FBlake3HashArchive final : public FArchiveUObject
{
public:
	FBlake3HashArchive(FBlake3& InHasher, const UObject* InHashRoot, const FArchetypeHashOptions& InOptions, int32 InDepth, TSet<const UObject*>& InVisited)
		: Hasher(InHasher)
		, HashRoot(InHashRoot)
		, Options(InOptions)
		, Depth(InDepth)
		, Visited(InVisited)
	{
		check(HashRoot);

		SetIsSaving(true);
		SetIsPersistent(false);
	}

	virtual void Serialize(void* Data, int64 Length) override
	{
		if (Data && Length > 0)
		{
			Hasher.Update(Data, static_cast<uint64>(Length));
		}
	}

	virtual FString GetArchiveName() const override
	{
		return TEXT("FBlake3HashArchive");
	}

	// Hard references: one canonical encoding via HashReferenceInto (owned sub-objects recurse their
	// content, external refs hash class + path, null hashes [Null]). This is what makes an owned
	// sub-object reached through SerializeItem contribute the same bytes as one reached directly.
	virtual FArchive& operator<<(UObject*& Obj) override
	{
		HashReferenceInto(Hasher, Obj, HashRoot, Options, Depth, Visited);
		return *this;
	}

	virtual FArchive& operator<<(FObjectPtr& Obj) override
	{
		HashReferenceInto(Hasher, Obj.Get(), HashRoot, Options, Depth, Visited);
		return *this;
	}

	virtual FArchive& operator<<(FWeakObjectPtr& Value) override
	{
		HashReferenceInto(Hasher, Value.Get(), HashRoot, Options, Depth, Visited);
		return *this;
	}

	virtual FArchive& operator<<(FLazyObjectPtr& Value) override
	{
		HashReferenceInto(Hasher, Value.Get(), HashRoot, Options, Depth, Visited);
		return *this;
	}

	// Soft references are path-identified and may be unloaded; hash the soft path string (stable
	// regardless of load state). A soft ref is never an owned sub-object, so it does not recurse.
	virtual FArchive& operator<<(FSoftObjectPath& Value) override
	{
		FString Path = Value.ToString();
		*this << Path;
		return *this;
	}

	virtual FArchive& operator<<(FSoftObjectPtr& Value) override
	{
		FString Path = Value.ToSoftObjectPath().ToString();
		*this << Path;
		return *this;
	}

	virtual FArchive& operator<<(FName& Name) override
	{
		FString NameString = Name.ToString();
		*this << NameString;
		return *this;
	}

private:
	FBlake3& Hasher;
	const UObject* HashRoot;
	const FArchetypeHashOptions& Options;
	int32 Depth;
	TSet<const UObject*>& Visited;
};

// Domain bytes separating the two emission namespaces so a user value can never forge a structural
// token: HashString (user-controlled paths/names/values) is tagged 0x00, HashToken (fixed structural
// markers like [Sub]/[Ext]/[Map]) is tagged 0x01. A first-byte mismatch disambiguates the streams
// even when the remaining bytes are identical (e.g. an FName whose text is literally "[Sub]").
static constexpr uint8 GHashDomainValue = 0x00;
static constexpr uint8 GHashDomainToken = 0x01;

/**
 * Feed an FString into the hasher with a domain tag + length prefix so "ab" + "c" hashes differently
 * from "a" + "bc". Used for user-controlled values: class path / archetype path / property name /
 * ref path. The length prefix is always emitted, including for empty strings (a 4-byte zero length),
 * so an empty segment still self-frames and cannot vanish into an adjacent one.
 */
static void HashString(FBlake3& Hasher, const FString& Value)
{
	Hasher.Update(&GHashDomainValue, sizeof(GHashDomainValue));
	const uint32 Length = static_cast<uint32>(Value.Len());
	Hasher.Update(&Length, sizeof(Length));
	if (Length > 0)
	{
		Hasher.Update(*Value, Length * sizeof(TCHAR));
	}
}

/** Emit a fixed structural marker in the token domain (0x01), distinct from any user value. */
static void HashToken(FBlake3& Hasher, FStringView Token)
{
	Hasher.Update(&GHashDomainToken, sizeof(GHashDomainToken));
	const uint32 Length = static_cast<uint32>(Token.Len());
	Hasher.Update(&Length, sizeof(Length));
	if (Length > 0)
	{
		Hasher.Update(Token.GetData(), Length * sizeof(TCHAR));
	}
}

/** True if Prop is a struct whose UScriptStruct declares a custom (structured) serializer. Such a
 *  struct may keep identity in non-reflected members (e.g. FInstancedStruct), so it must be hashed
 *  via SerializeItem rather than field-walked or memhashed - even when it is CPF_IsPlainOldData. This
 *  check therefore gates the POD fast path: a POD struct that also declares WithSerializer must not
 *  take the memhash path. */
static bool IsCustomSerializerStruct(const FProperty* Prop)
{
	const FStructProperty* StructProp = CastField<FStructProperty>(Prop);
	const UScriptStruct* Struct = StructProp ? StructProp->Struct.Get() : nullptr;
	const UScriptStruct::ICppStructOps* Ops = Struct ? Struct->GetCppStructOps() : nullptr;
	return Ops && (Ops->HasSerializer() || Ops->HasStructuredSerializer());
}

/** Per-call path-name fetch returning empty for null (NOT "None" - an empty path contributes only
 *  HashString's zero-length prefix, which still distinguishes it structurally). The prior implementation cached results
 *  in a process-lifetime TMap<const UObject*, FString>, which is a use-after-free hazard: GC
 *  can recycle a pointer before its FString entry is evicted, and the next lookup returns the
 *  wrong path. The archetype-hash code path is not hot enough to need caching. */
static FString PathNameForHash(const UObject* Object)
{
	return Object ? Object->GetPathName() : FString();
}

// Forward declarations: HashStructFieldsInto and HashPodPropertyInto are mutually recursive;
// HashReferenceInto and HashObjectInto are mutually recursive; HashLeafValueInto and the container
// helpers (Map/Set/Array) are mutually recursive so nested containers compose.
static void HashPodPropertyInto(FBlake3& Hasher, const FProperty* Prop, const void* Data);
// HashRoot is the single immutable top-level object hashed; it is threaded UNCHANGED through all
// recursion. Object (in HashObjectInto) is the object currently being walked and changes per level,
// but every ownership / IsIn / relative-path decision is made against HashRoot so two equivalent
// sibling instances produce identical bytes regardless of their per-instance transient outer names.
static void HashObjectInto(FBlake3& Hasher, const UObject* Object, const UObject* HashRoot, const FArchetypeHashOptions& Options, int32 Depth, TSet<const UObject*>& Visited);
static void HashLeafValueInto(FBlake3& OutHasher, const FProperty* Prop, void* ValuePtr, const UObject* HashRoot, const FArchetypeHashOptions& Options, int32 Depth, TSet<const UObject*>& Visited);
static void HashMapInto(FBlake3& Hasher, const FMapProperty* MapProp, void* ValuePtr, const UObject* HashRoot, const FArchetypeHashOptions& Options, int32 Depth, TSet<const UObject*>& Visited);
static void HashSetInto(FBlake3& Hasher, const FSetProperty* SetProp, void* ValuePtr, const UObject* HashRoot, const FArchetypeHashOptions& Options, int32 Depth, TSet<const UObject*>& Visited);
static void HashArrayElementsInto(FBlake3& Hasher, const FArrayProperty* ArrayProp, void* ValuePtr, const UObject* HashRoot, const FArchetypeHashOptions& Options, int32 Depth, TSet<const UObject*>& Visited);

/**
 * Best-effort human-readable rendering of a property value for diagnostic dumps. ExportTextItem
 * covers numerics, enums, FName/FString, native bool, and most structs. Trimmed to 256 chars so
 * a single bloated value can't drown out the trace. NOT used by the hash path itself.
 */
static FString FormatPropertyValueForDump(const FProperty* Prop, const void* ValuePtr)
{
	if (!Prop || !ValuePtr)
	{
		return TEXT("<null>");
	}
	FString Out;
	Prop->ExportTextItem_Direct(Out, ValuePtr, nullptr, nullptr, PPF_None);
	if (Out.Len() > 256)
	{
		Out.LeftInline(256);
		Out += TEXT("...<truncated>");
	}
	return Out;
}

static const TCHAR* OverrideOpToString(EOverriddenPropertyOperation Op)
{
	switch (Op)
	{
	case EOverriddenPropertyOperation::None:                return TEXT("None");
	case EOverriddenPropertyOperation::Modified:            return TEXT("Modified");
	case EOverriddenPropertyOperation::Replace:             return TEXT("Replace");
	case EOverriddenPropertyOperation::Add:                 return TEXT("Add");
	case EOverriddenPropertyOperation::Remove:              return TEXT("Remove");
	case EOverriddenPropertyOperation::SubObjectsShadowing: return TEXT("SubObjectsShadowing");
	case EOverriddenPropertyOperation::Externalized:        return TEXT("Externalized");
	default:                                                return TEXT("Other");
	}
}

/**
 * Walk a POD struct's fields and hash each one individually. Skips padding bytes between
 * fields (which would corrupt a memcpy hash since their contents aren't deterministic).
 * Required because TIsPODType<T> propagates to CPF_IsPlainOldData on the struct property,
 * but POD structs can still have trailing/internal padding (e.g. FBox = FVector + FVector +
 * uint8 with 7 bytes of trailing pad). All fields of a POD struct are themselves POD by
 * definition, so the recursion terminates on non-struct PODs.
 */
static void HashStructFieldsInto(FBlake3& Hasher, const FStructProperty* StructProp, const void* Data)
{
	const UScriptStruct* Struct = StructProp->Struct;
	for (TFieldIterator<FProperty> It(Struct); It; ++It)
	{
		const FProperty* Field = *It;
		// A field may itself be a fixed C-array (ArrayDim > 1); walk each element. HashPodPropertyInto
		// hashes a single element, so iterate here rather than relying on it to span the whole field.
		for (int32 ArrayIdx = 0; ArrayIdx < Field->ArrayDim; ++ArrayIdx)
		{
			HashPodPropertyInto(Hasher, Field, Field->ContainerPtrToValuePtr<void>(Data, ArrayIdx));
		}
	}
}

/**
 * Hash a single POD element's bytes (one ArrayDim slot, NOT the whole property). For POD structs
 * delegates to HashStructFieldsInto to skip padding. FName is CPF_IsPlainOldData but its in-memory
 * bytes (name-table index + number) are not stable across runs, so it is hashed by string instead.
 * Uses GetElementSize() (one element) rather than GetSize() (ElementSize * ArrayDim): callers that
 * reach a fixed C-array hand us one element at a time, so GetSize() would over-read past the slot.
 */
static void HashPodPropertyInto(FBlake3& Hasher, const FProperty* Prop, const void* Data)
{
	if (const FStructProperty* StructProp = CastField<FStructProperty>(Prop))
	{
		HashStructFieldsInto(Hasher, StructProp, Data);
	}
	else if (const FNameProperty* NameProp = CastField<FNameProperty>(Prop))
	{
		HashString(Hasher, NameProp->GetPropertyValue(Data).ToString());
	}
	else
	{
		Hasher.Update(Data, Prop->GetElementSize());
	}
}

/**
 * Hash a single object reference: owned-vs-external decision via IsIn against the SINGLE immutable
 * top-level HashRoot (not a re-rooted sub-object). Owned (Ref == HashRoot or Ref IsIn HashRoot) ->
 * recurse content with HashRoot UNCHANGED; otherwise hash class path + object path. Anchoring on the
 * one top root means a child property that references a parent-owned sibling is still recognized as
 * owned and emitted as a root-relative path, instead of falling to an absolute [Ext] path whose
 * per-instance transient outer (..._0 / ..._1) would defeat sibling dedup.
 *
 * Object redirectors are NOT resolved in V1 - two refs that point to the same logical target
 * through different redirector chains will produce different hash contributions. Known gap.
 */
static void HashReferenceInto(FBlake3& Hasher, UObject* Ref, const UObject* HashRoot, const FArchetypeHashOptions& Options, int32 Depth, TSet<const UObject*>& Visited)
{
	if (!Ref)
	{
		HashToken(Hasher, TEXTVIEW("[Null]"));
		if (Options.OnContribution)
		{
			Options.OnContribution(Depth, TEXTVIEW("REF [Null]"));
		}
		return;
	}
	if (Ref == HashRoot || Ref->IsIn(HashRoot))
	{
		HashToken(Hasher, TEXTVIEW("[Sub]"));

		// Caller-supplied opaque predicate: when true, the ref is treated as a black box -
		// hash a class-path marker in place of recursing into its properties, and skip the
		// OnSubObjectVisited notification. The archetype-pack pipeline binds this to
		// Cast<IArchetypePackable> + SupportsArchetypePacking: packable refs pack into their
		// own archetype + tree node, re-attached at unpack via slot-reattach over an EMPTY
		// parent slot array. Recursing into them here would over-fragment parent archetypes -
		// the class-path marker keeps structural composition (which CHILD CLASSES this parent
		// has) discriminating, while per-instance variation in those children does not.
		const bool bIsOpaque = Options.IsObjectOpaque && Options.IsObjectOpaque(Ref);
		if (Options.OnSubObjectVisited && !bIsOpaque)
		{
			Options.OnSubObjectVisited(Ref);
		}
		if (bIsOpaque)
		{
			HashToken(Hasher, TEXTVIEW("[Opaque]"));
			HashString(Hasher, PathNameForHash(Ref->GetClass()));
			if (Options.OnContribution)
			{
				Options.OnContribution(Depth, FString::Printf(TEXT("REF [Opaque] class=%s path=%s"),
					*PathNameForHash(Ref->GetClass()), *PathNameForHash(Ref)));
			}
			return;
		}

		if (Options.OnContribution)
		{
			Options.OnContribution(Depth, FString::Printf(TEXT("REF [Sub] relpath=%s"), *Ref->GetPathName(HashRoot)));
		}
		// Recurse with HashRoot UNCHANGED so the sub-object's own refs to siblings remain owned.
		HashObjectInto(Hasher, Ref, HashRoot, Options, Depth + 1, Visited);
		return;
	}
	HashToken(Hasher, TEXTVIEW("[Ext]"));
	HashString(Hasher, PathNameForHash(Ref->GetClass()));
	HashString(Hasher, PathNameForHash(Ref));
	if (Options.OnContribution)
	{
		Options.OnContribution(Depth, FString::Printf(TEXT("REF [Ext] class=%s path=%s"),
			*PathNameForHash(Ref->GetClass()), *PathNameForHash(Ref)));
	}
}

/**
 * Hash one leaf value (a TMap key/value, TSet element, or TArray element) into OutHasher, reusing
 * the same decision tree as the main property walk: object refs route through HashReferenceInto
 * (owned vs external), FName by string, byte-stable POD by bytes, nested containers through the
 * Map/Set/Array helpers (so the order-independent treatment composes at any nesting depth), and
 * everything else through SerializeItem over a hash archive rooted at HashRoot. Used to build
 * per-entry digests for order-independent container hashing.
 */
static void HashLeafValueInto(FBlake3& OutHasher, const FProperty* Prop, void* ValuePtr, const UObject* HashRoot, const FArchetypeHashOptions& Options, int32 Depth, TSet<const UObject*>& Visited)
{
	if (const FObjectProperty* ObjProp = CastField<FObjectProperty>(Prop))
	{
		HashReferenceInto(OutHasher, ObjProp->GetObjectPropertyValue(ValuePtr), HashRoot, Options, Depth, Visited);
		return;
	}
	if (const FNameProperty* NameProp = CastField<FNameProperty>(Prop))
	{
		HashString(OutHasher, NameProp->GetPropertyValue(ValuePtr).ToString());
		return;
	}
	// Nested containers must recurse through the same sorted-digest (map/set) or ordered (array)
	// treatment rather than fall through to SerializeItem, which would reintroduce storage-order
	// instability one level down (e.g. TMap<int32, TSet<int32>>).
	if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Prop))
	{
		HashArrayElementsInto(OutHasher, ArrayProp, ValuePtr, HashRoot, Options, Depth, Visited);
		return;
	}
	if (const FMapProperty* MapProp = CastField<FMapProperty>(Prop))
	{
		HashMapInto(OutHasher, MapProp, ValuePtr, HashRoot, Options, Depth, Visited);
		return;
	}
	if (const FSetProperty* SetProp = CastField<FSetProperty>(Prop))
	{
		HashSetInto(OutHasher, SetProp, ValuePtr, HashRoot, Options, Depth, Visited);
		return;
	}
	// Structs are decided BEFORE the POD fast path: a struct may be CPF_IsPlainOldData yet declare a
	// custom serializer (WithSerializer), in which case memhashing / field-walking would miss its
	// non-reflected state - it must reach SerializeItem. Plain reflected structs (POD or not) are
	// field-walked so any TMap/TSet member routes through the sorted-digest helpers rather than
	// SerializeItem's storage order, and a struct holding an FInstancedStruct composes correctly.
	if (const FStructProperty* StructProp = CastField<FStructProperty>(Prop))
	{
		if (!IsCustomSerializerStruct(StructProp))
		{
			HashToken(OutHasher, TEXTVIEW("[Struct]"));
			for (TFieldIterator<FProperty> It(StructProp->Struct); It; ++It)
			{
				const FProperty* Field = *It;
				for (int32 ArrayIdx = 0; ArrayIdx < Field->ArrayDim; ++ArrayIdx)
				{
					HashLeafValueInto(OutHasher, Field, Field->ContainerPtrToValuePtr<void>(ValuePtr, ArrayIdx), HashRoot, Options, Depth, Visited);
				}
			}
			return;
		}
		// Custom-serializer struct (even if POD-flagged): fall through to SerializeItem below.
	}
	else if (Prop->HasAnyPropertyFlags(CPF_IsPlainOldData))
	{
		// Non-struct POD (numerics, enums, native bool): hash bytes directly.
		HashPodPropertyInto(OutHasher, Prop, ValuePtr);
		return;
	}
	// Last resort (delegates, FText, custom-serializer / reflected-field-less structs): tagged binary
	// serialize. Disable overridable serialization across the call so SerializeTaggedProperties does
	// not inject per-instance override-extension bytes that would spuriously fragment equal values.
	// The archive routes any object refs it encounters through HashReferenceInto against HashRoot.
	FEnableOverridableSerializationScope DisableOverridableSerialization(/*bEnable*/ false, /*OverriddenProperties*/ nullptr);
	FBlake3HashArchive Archive(OutHasher, HashRoot, Options, Depth, Visited);
	FStructuredArchiveFromArchive Adapter(Archive);
	Prop->SerializeItem(Adapter.GetSlot(), ValuePtr);
}

/**
 * Hash a TMap as an order-independent multiset of (key, value) entries: build a per-entry digest
 * via HashLeafValueInto on key then value, sort the digests, then feed them in sorted order. This
 * is the single implementation shared by the top-level visitor and nested-container recursion.
 */
static void HashMapInto(FBlake3& Hasher, const FMapProperty* MapProp, void* ValuePtr, const UObject* HashRoot, const FArchetypeHashOptions& Options, int32 Depth, TSet<const UObject*>& Visited)
{
	FScriptMapHelper Helper(MapProp, ValuePtr);
	const int32 Num = Helper.Num();
	HashToken(Hasher, TEXTVIEW("[Map]"));
	Hasher.Update(&Num, sizeof(Num));
	TArray<FBlake3Hash> EntryHashes;
	EntryHashes.Reserve(Num);
	// Each entry digest must be computed from the SAME Visited state (the state on entry), or an
	// owned-object value shared across two entries would be hashed in full by whichever entry comes
	// first in storage order and [Revisit]-stubbed in the other - making the digest multiset depend
	// on storage order, defeating the sort. Snapshot Visited, reset to it per entry, then union back
	// everything discovered so the global cycle-breaker still sees all visited objects afterwards.
	const TSet<const UObject*> VisitedSnapshot = Visited;
	TSet<const UObject*> VisitedUnion = Visited;
	const int32 MaxIndex = Helper.GetMaxIndex();
	for (int32 Idx = 0; Idx < MaxIndex; ++Idx)
	{
		if (!Helper.IsValidIndex(Idx))
		{
			continue;
		}
		Visited = VisitedSnapshot;
		FBlake3 Entry;
		HashLeafValueInto(Entry, MapProp->KeyProp, Helper.GetKeyPtr(Idx), HashRoot, Options, Depth, Visited);
		HashLeafValueInto(Entry, MapProp->ValueProp, Helper.GetValuePtr(Idx), HashRoot, Options, Depth, Visited);
		EntryHashes.Add(Entry.Finalize());
		VisitedUnion.Append(Visited);
	}
	Visited = MoveTemp(VisitedUnion);
	EntryHashes.Sort();
	for (const FBlake3Hash& EntryHash : EntryHashes)
	{
		Hasher.Update(EntryHash.GetBytes(), sizeof(FBlake3Hash::ByteArray));
	}
	if (Options.OnContribution)
	{
		Options.OnContribution(Depth, FString::Printf(TEXT("MAP count=%d (sorted entry digests)"), Num));
	}
}

/** Hash a TSet as an order-independent multiset of elements - same sorted-digest scheme as HashMapInto. */
static void HashSetInto(FBlake3& Hasher, const FSetProperty* SetProp, void* ValuePtr, const UObject* HashRoot, const FArchetypeHashOptions& Options, int32 Depth, TSet<const UObject*>& Visited)
{
	FScriptSetHelper Helper(SetProp, ValuePtr);
	const int32 Num = Helper.Num();
	HashToken(Hasher, TEXTVIEW("[Set]"));
	Hasher.Update(&Num, sizeof(Num));
	TArray<FBlake3Hash> EntryHashes;
	EntryHashes.Reserve(Num);
	// Per-entry Visited scoping - see the rationale in HashMapInto.
	const TSet<const UObject*> VisitedSnapshot = Visited;
	TSet<const UObject*> VisitedUnion = Visited;
	const int32 MaxIndex = Helper.GetMaxIndex();
	for (int32 Idx = 0; Idx < MaxIndex; ++Idx)
	{
		if (!Helper.IsValidIndex(Idx))
		{
			continue;
		}
		Visited = VisitedSnapshot;
		FBlake3 Entry;
		HashLeafValueInto(Entry, SetProp->ElementProp, Helper.GetElementPtr(Idx), HashRoot, Options, Depth, Visited);
		EntryHashes.Add(Entry.Finalize());
		VisitedUnion.Append(Visited);
	}
	Visited = MoveTemp(VisitedUnion);
	EntryHashes.Sort();
	for (const FBlake3Hash& EntryHash : EntryHashes)
	{
		Hasher.Update(EntryHash.GetBytes(), sizeof(FBlake3Hash::ByteArray));
	}
	if (Options.OnContribution)
	{
		Options.OnContribution(Depth, FString::Printf(TEXT("SET count=%d (sorted entry digests)"), Num));
	}
}

/** Hash a TArray in ORDER (element position is semantically meaningful, unlike map/set), routing
 *  each element through HashLeafValueInto so nested containers/objects compose. Used by the nested-
 *  container recursion; the top-level visitor keeps its own object-array / POD-array fast paths. */
static void HashArrayElementsInto(FBlake3& Hasher, const FArrayProperty* ArrayProp, void* ValuePtr, const UObject* HashRoot, const FArchetypeHashOptions& Options, int32 Depth, TSet<const UObject*>& Visited)
{
	FScriptArrayHelper Helper(ArrayProp, ValuePtr);
	const int32 Num = Helper.Num();
	HashToken(Hasher, TEXTVIEW("[Arr]"));
	Hasher.Update(&Num, sizeof(Num));
	for (int32 Idx = 0; Idx < Num; ++Idx)
	{
		HashLeafValueInto(Hasher, ArrayProp->Inner, Helper.GetRawPtr(Idx), HashRoot, Options, Depth, Visited);
	}
}

/**
 * Recursive core of ComputeArchetypeHash. Emits (class, archetype) and - only when the override
 * manager is tracking this object - walks the property tree via UStruct::Visit and contributes
 * bytes for properties the manager reports as overridden. Plain instances (no manager) collapse
 * to (class, archetype); the caller's pack pipeline is responsible for ensuring manager opt-in
 * on any class that carries per-instance state worth packing.
 *
 * Emission rules per visited property (manager-enabled only):
 *   - CPF_Transient | CPF_SkipSerialization -> StepOver (no bytes).
 *   - Options.ShouldSkipProperty (caller-supplied predicate) true -> StepOver (no bytes).
 *   - CPF_ExperimentalAlwaysOverriden -> StepOver (no bytes; class-side encode handles state).
 *   - Op == None -> StepOver, EXCEPT: (a) an owned instanced object/array ref whose own override
 *     state is non-default recurses via HashReferenceInto under a [ChildOverrides] marker (the
 *     manager leaves a scalar instanced pointer at None even when its child carries overrides); and
 *     (b) a None property that transitively contains instanced refs (CPF_ContainsInstancedReference,
 *     e.g. a struct/array wrapping an instanced sub-object) StepInto's so a nested child-only
 *     override is reached rather than skipped with the wrapper.
 *   - Op == Modified on object-ref / array<object-ref>: emit (name, op) and recurse via
 *     HashReferenceInto (UStruct::Visit does not traverse into UObject refs, so child-only
 *     overrides would otherwise be invisible to the parent hash).
 *   - Op == Modified on anything else -> StepInto (a descendant carries the actual override).
 *   - Op is Replace/Add/Remove/SubObjectsShadowing/Externalized:
 *       - FObjectProperty leaf: emit (name, op), then route ref through HashReferenceInto.
 *       - FArrayProperty whose inner is an instanced FObjectProperty: emit (name, op, count),
 *         then iterate elements and route each through HashReferenceInto.
 *       - Anything else: emit (name, op), then binary-serialize the value via
 *         FStructuredArchiveFromArchive over the FBlake3HashArchive.
 *
 * HashRoot is the single immutable top-level object passed to ComputeArchetypeHash. It is threaded
 * UNCHANGED through all recursion (Object changes per level, HashRoot does not), so every IsIn /
 * ownership / relative-path decision is anchored on the one true root. A child that references a
 * parent-owned sibling therefore stays "owned" instead of decaying to an absolute external path.
 */
static void HashObjectInto(FBlake3& Hasher, const UObject* Object, const UObject* HashRoot, const FArchetypeHashOptions& Options, int32 Depth, TSet<const UObject*>& Visited)
{
	if (!Object)
	{
		return;
	}

	// Defense-in-depth cap on top of the Visited cycle-breaker: a pathologically deep (acyclic)
	// owned-object chain could otherwise overflow the stack. Editor-only diagnostic path; a real
	// graph never approaches this. Emits a structural marker so the truncation is deterministic.
	constexpr int32 MaxArchetypeHashDepth = 100;
	if (Depth > MaxArchetypeHashDepth)
	{
		HashToken(Hasher, TEXTVIEW("[MaxDepth]"));
		if (Options.OnContribution)
		{
			Options.OnContribution(Depth, TEXTVIEW("MAXDEPTH"));
		}
		return;
	}

	bool bAlreadyVisited = false;
	Visited.Add(Object, &bAlreadyVisited);
	if (bAlreadyVisited)
	{
		// Cycle-breaker: emit a deterministic marker for an already-hashed object instead of
		// recursing again. Re-hashing is unnecessary since its full contribution was already emitted.
		HashToken(Hasher, TEXTVIEW("[Revisit]"));
		if (Object == HashRoot)
		{
			// A back-ref to the top-level root itself: GetPathName(HashRoot) would be the relative
			// path of the root to itself - an empty/"None" sentinel that is ambiguous and shares
			// framing with a real path. Emit a dedicated structural token instead.
			HashToken(Hasher, TEXTVIEW("[RevisitRoot]"));
			if (Options.OnContribution)
			{
				Options.OnContribution(Depth, TEXTVIEW("REVISIT root"));
			}
		}
		else
		{
			// Otherwise the object is a sub-object: emit its path RELATIVE to the single top-level
			// HashRoot (sibling-stable - scrubs per-instance outers - and discriminating across
			// distinct sub-objects, since HashRoot no longer re-roots to self).
			const FString RevisitPath = Object->GetPathName(HashRoot);
			HashString(Hasher, RevisitPath);
			if (Options.OnContribution)
			{
				Options.OnContribution(Depth, FString::Printf(TEXT("REVISIT relpath=%s"), *RevisitPath));
			}
		}
		return;
	}

	// (1) Class identity.
	HashString(Hasher, PathNameForHash(Object->GetClass()));
	if (Options.OnContribution)
	{
		Options.OnContribution(Depth, FString::Printf(TEXT("CLASS %s"), *PathNameForHash(Object->GetClass())));
	}

	// (2) Immediate archetype identity.
	const UObject* Archetype = Object->GetArchetype();
	HashString(Hasher, PathNameForHash(Archetype));
	if (Options.OnContribution)
	{
		Options.OnContribution(Depth, FString::Printf(TEXT("ARCHETYPE %s"), *PathNameForHash(Archetype)));
	}

	FOverridableManager* Manager = FOverridableManager::TryGet();
	const bool bManagerEnabled = Manager && Manager->IsEnabled(Object);

	// Minimum-representation contract: the hash captures only the inputs the unpack step needs
	// to reconstruct an instance from its archetype, namely (class, archetype, override-set
	// entries with their values). When the override manager is not tracking this object there
	// is no per-instance delta - the hash collapses to (class, archetype) and bucketing relies
	// on the pack pipeline ensuring manager opt-in for any class with real per-instance state.
	if (!bManagerEnabled)
	{
		return;
	}

	UObject* MutableObject = const_cast<UObject*>(Object);

	auto Callback = [&](const FPropertyVisitorContext& Context) -> EPropertyVisitorControlFlow
	{
		const FProperty* Prop = Context.Path.Top().Property;
		if (!Prop)
		{
			return EPropertyVisitorControlFlow::StepOver;
		}

		// Flag filter: Transient / SkipSerialization are not serialized.
		if (Prop->HasAnyPropertyFlags(CPF_Transient | CPF_SkipSerialization))
		{
			return EPropertyVisitorControlFlow::StepOver;
		}

		// Caller-supplied skip predicate: when true, the property contributes no bytes and the
		// walk doesn't descend into it. The archetype-pack pipeline binds this to its
		// EArchetypePackDisposition enum (Skip / OwnerBackref -> predicate returns true; the
		// disposition's slot-array structural rule layers in there too). Pure-hash callers
		// leave the predicate empty and every non-transient property contributes.
		if (Options.ShouldSkipProperty && Options.ShouldSkipProperty(MutableObject, Prop))
		{
			return EPropertyVisitorControlFlow::StepOver;
		}

		// AlwaysOverriden: skip from hash. The flag is a class-author signal that this property
		// is always per-instance state, so it must not contribute to archetype identity. Callers
		// that pack instances re-encode the value out-of-band; the hash has no opinion on how.
		if (Prop->HasAnyPropertyFlags(CPF_ExperimentalAlwaysOverriden))
		{
			return EPropertyVisitorControlFlow::StepOver;
		}

		// Manager's per-path op query - the override set tells us which properties carry
		// per-instance state, and only those contribute bytes to the hash. The non-manager case
		// is short-circuited above; the prior Identical-vs-archetype fallback was retired
		// because it hashed the full value tree of any plain instance that diverged from its
		// archetype, violating the minimum-representation contract (and as a side effect
		// papered over manager-opt-in gaps that the pack pipeline is responsible for catching).
		const EOverriddenPropertyOperation Op = Manager->GetOverriddenPropertyOperation(MutableObject, Context.Path);

		if (Op == EOverriddenPropertyOperation::None)
		{
			// An owned instanced sub-object can carry per-instance overrides on its OWN override set
			// while the parent's pointer op stays None - the manager does not reliably propagate a
			// Modified marker up to a scalar instanced pointer (it does for arrays, but not scalars).
			// Gating recursion purely on the parent op therefore makes a child-only override invisible
			// to the parent hash, so two instances that differ only inside such a child mis-bucket.
			// Recurse into an owned sub-object whose OWN state is non-default; a child with no
			// overrides of its own still steps over, preserving the minimum-representation contract.
			void* NoneValuePtr = Context.Path.GetPropertyDataPtr(MutableObject);
			const auto IsOwnedAndOverridden = [&](UObject* Ref) -> bool
			{
				return Ref && (Ref == Object || Ref->IsIn(HashRoot)) && Manager->IsEnabled(Ref)
					&& Manager->GetOverriddenState(Ref) != EOverriddenState::NoOverrides;
			};

			if (const FObjectProperty* ObjProp = CastField<FObjectProperty>(Prop); ObjProp && NoneValuePtr)
			{
				UObject* Ref = ObjProp->GetObjectPropertyValue(NoneValuePtr);
				if (IsOwnedAndOverridden(Ref))
				{
					HashString(Hasher, Prop->GetFName().ToString());
					HashToken(Hasher, TEXTVIEW("[ChildOverrides]"));
					if (Options.OnContribution)
					{
						Options.OnContribution(Depth, FString::Printf(TEXT("PROP %s CHILD-OVERRIDES"), *Prop->GetFName().ToString()));
					}
					HashReferenceInto(Hasher, Ref, HashRoot, Options, Depth, Visited);
				}
				return EPropertyVisitorControlFlow::StepOver;
			}

			// Defense-in-depth: in practice the manager DOES propagate a Modified marker to an instanced
			// object ARRAY whose element carries a child-only override, so such a property reaches the
			// Modified-op array branch below (Op != None) rather than this None arm. This arm is kept as a
			// safety net in case that propagation ever changes; if profiling/coverage confirms it is
			// permanently unreachable it can be removed. Scalars are the case this None branch actually
			// services (the manager does not propagate Modified to a scalar instanced pointer).
			if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Prop); ArrayProp && NoneValuePtr)
			{
				if (const FObjectProperty* InnerObjProp = CastField<FObjectProperty>(ArrayProp->Inner))
				{
					FScriptArrayHelper Helper(ArrayProp, NoneValuePtr);
					const int32 Num = Helper.Num();
					bool bAnyOwnedOverridden = false;
					for (int32 Idx = 0; Idx < Num && !bAnyOwnedOverridden; ++Idx)
					{
						bAnyOwnedOverridden = IsOwnedAndOverridden(InnerObjProp->GetObjectPropertyValue(Helper.GetRawPtr(Idx)));
					}
					if (bAnyOwnedOverridden)
					{
						HashString(Hasher, Prop->GetFName().ToString());
						HashToken(Hasher, TEXTVIEW("[ChildOverrides]"));
						HashToken(Hasher, TEXTVIEW("[SubArr]"));
						Hasher.Update(&Num, sizeof(Num));
						if (Options.OnContribution)
						{
							Options.OnContribution(Depth, FString::Printf(TEXT("PROP %s CHILD-OVERRIDES subarr count=%d"), *Prop->GetFName().ToString(), Num));
						}
						for (int32 Idx = 0; Idx < Num; ++Idx)
						{
							HashReferenceInto(Hasher, InnerObjProp->GetObjectPropertyValue(Helper.GetRawPtr(Idx)), HashRoot, Options, Depth, Visited);
						}
					}
					return EPropertyVisitorControlFlow::StepOver;
				}
			}

			// A struct/array/map/set whose op is None can still WRAP an owned instanced sub-object
			// that carries its own child-only overrides (e.g. a struct member holding an instanced
			// pointer whose child property was edited - the wrapper's op stays None). Descend so the
			// nested object property hits the [ChildOverrides] arm above; otherwise the nested
			// override is invisible. Gated by CPF_ContainsInstancedReference so non-instanced struct
			// trees still StepOver. (Direct object / object-array properties are handled above.)
			if (Prop->HasAnyPropertyFlags(CPF_ContainsInstancedReference))
			{
				return EPropertyVisitorControlFlow::StepInto;
			}

			return EPropertyVisitorControlFlow::StepOver;
		}

		// Modified: descendant carries the actual override. For struct-like properties the
		// visitor walks children and their own (name, op, value) emissions discriminate. For
		// object refs UStruct::Visit does NOT traverse INTO the referenced UObject - per-
		// instance overrides recorded only on the child sub-object's own override set (with
		// the parent's set carrying just a Modified ancestor marker) would otherwise be
		// invisible to the parent hash. Mirror the Replace path for that case: emit (name, op)
		// and route the ref through HashReferenceInto so the sub-object's (class, archetype,
		// overrides) contribute. Includes FArrayProperty<FObjectProperty> by symmetry.
		if (Op == EOverriddenPropertyOperation::Modified)
		{
			void* ModifiedValuePtr = Context.Path.GetPropertyDataPtr(MutableObject);

			if (const FObjectProperty* ObjProp = CastField<FObjectProperty>(Prop); ObjProp && ModifiedValuePtr)
			{
				HashString(Hasher, Prop->GetFName().ToString());
				Hasher.Update(&Op, sizeof(Op));
				if (Options.OnContribution)
				{
					Options.OnContribution(Depth, FString::Printf(TEXT("PROP %s OP=%s type=%s"),
						*Prop->GetFName().ToString(), OverrideOpToString(Op), *Prop->GetCPPType()));
				}
				UObject* Ref = ObjProp->GetObjectPropertyValue(ModifiedValuePtr);
				HashReferenceInto(Hasher, Ref, HashRoot, Options, Depth, Visited);
				return EPropertyVisitorControlFlow::StepOver;
			}

			if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Prop); ArrayProp && ModifiedValuePtr)
			{
				if (const FObjectProperty* InnerObjProp = CastField<FObjectProperty>(ArrayProp->Inner))
				{
					HashString(Hasher, Prop->GetFName().ToString());
					Hasher.Update(&Op, sizeof(Op));
					FScriptArrayHelper Helper(ArrayProp, ModifiedValuePtr);
					const int32 Num = Helper.Num();
					HashToken(Hasher, TEXTVIEW("[SubArr]"));
					Hasher.Update(&Num, sizeof(Num));
					if (Options.OnContribution)
					{
						Options.OnContribution(Depth, FString::Printf(TEXT("PROP %s OP=%s subarr count=%d"),
							*Prop->GetFName().ToString(), OverrideOpToString(Op), Num));
					}
					for (int32 Idx = 0; Idx < Num; ++Idx)
					{
						UObject* Ref = InnerObjProp->GetObjectPropertyValue(Helper.GetRawPtr(Idx));
						HashReferenceInto(Hasher, Ref, HashRoot, Options, Depth, Visited);
					}
					return EPropertyVisitorControlFlow::StepOver;
				}
			}

			return EPropertyVisitorControlFlow::StepInto;
		}

		// Replace / Add / Remove / SubObjectsShadowing / Externalized - emit (name, op, value).
		HashString(Hasher, Prop->GetFName().ToString());
		Hasher.Update(&Op, sizeof(Op));

		void* ValuePtr = Context.Path.GetPropertyDataPtr(MutableObject);
		if (!ValuePtr)
		{
			if (Options.OnContribution)
			{
				Options.OnContribution(Depth, FString::Printf(TEXT("PROP %s OP=%s <no-value-ptr>"),
					*Prop->GetFName().ToString(), OverrideOpToString(Op)));
			}
			return EPropertyVisitorControlFlow::StepOver;
		}

		if (Options.OnContribution)
		{
			Options.OnContribution(Depth, FString::Printf(TEXT("PROP %s OP=%s type=%s"),
				*Prop->GetFName().ToString(), OverrideOpToString(Op), *Prop->GetCPPType()));
		}

		// Scalar object property -> IsIn routing.
		if (const FObjectProperty* ObjProp = CastField<FObjectProperty>(Prop))
		{
			UObject* Ref = ObjProp->GetObjectPropertyValue(ValuePtr);
			HashReferenceInto(Hasher, Ref, HashRoot, Options, Depth, Visited);
			return EPropertyVisitorControlFlow::StepOver;
		}

		// Array of instanced objects -> per-element IsIn routing (don't binary-serialize the paths).
		if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Prop))
		{
			if (const FObjectProperty* InnerObjProp = CastField<FObjectProperty>(ArrayProp->Inner))
			{
				FScriptArrayHelper Helper(ArrayProp, ValuePtr);
				const int32 Num = Helper.Num();
				HashToken(Hasher, TEXTVIEW("[SubArr]"));
				Hasher.Update(&Num, sizeof(Num));
				if (Options.OnContribution)
				{
					Options.OnContribution(Depth, FString::Printf(TEXT("SUBARR count=%d"), Num));
				}
				for (int32 Idx = 0; Idx < Num; ++Idx)
				{
					UObject* Ref = InnerObjProp->GetObjectPropertyValue(Helper.GetRawPtr(Idx));
					HashReferenceInto(Hasher, Ref, HashRoot, Options, Depth, Visited);
				}
				return EPropertyVisitorControlFlow::StepOver;
			}

			// POD-element TArray fast path: hash count + element bytes. Non-struct POD elements
			// are contiguous and padding-free, so one memhash covers them all. Struct elements
			// need per-element field walks (HashPodPropertyInto) to skip inter-field padding.
			// NOTE: this fast path intentionally does NOT emit the [Arr] structural token that the
			// nested-container path (HashArrayElementsInto) does. The two encodings are distinct but
			// never collide because a given property is only ever reached via one path. If a future
			// refactor routes top-level POD arrays through the unified HashLeafValueInto, drop this
			// fast path rather than letting both encodings coexist for the same shape.
			if (ArrayProp->Inner->HasAnyPropertyFlags(CPF_IsPlainOldData))
			{
				FScriptArrayHelper Helper(ArrayProp, ValuePtr);
				const int32 Num = Helper.Num();
				Hasher.Update(&Num, sizeof(Num));
				if (Options.OnContribution)
				{
					Options.OnContribution(Depth, FString::Printf(TEXT("POD-ARRAY count=%d value=%s"),
						Num, *FormatPropertyValueForDump(Prop, ValuePtr)));
				}
				if (Num > 0)
				{
					// Struct elements need per-element field walks (padding skip); FName elements need
					// per-element string hashing (raw bytes are not run-stable). Other PODs are
					// contiguous and byte-stable, so one memhash covers the whole element span.
					const FProperty* Inner = ArrayProp->Inner;
					if (CastField<FStructProperty>(Inner) || CastField<FNameProperty>(Inner))
					{
						for (int32 Idx = 0; Idx < Num; ++Idx)
						{
							HashPodPropertyInto(Hasher, Inner, Helper.GetRawPtr(Idx));
						}
					}
					else
					{
						Hasher.Update(Helper.GetRawPtr(0), int64(Num) * Inner->GetElementSize());
					}
				}
				return EPropertyVisitorControlFlow::StepOver;
			}
		}

		// TOptional with handled inner type → emit bIsSet, then route the inner contribution.
		// Covers TOptional<UObject*> instanced (recurse via HashReferenceInto) and TOptional<POD>
		// (memhash the inner bytes). Other inner types fall through to SerializeItem.
		if (const FOptionalProperty* OptProp = CastField<FOptionalProperty>(Prop))
		{
			// Always emit an explicit set/unset token, then (when set) route the inner value through
			// the unified leaf hasher. Emitting bIsSet here - rather than relying on the inner type's
			// SerializeItem to frame it - keeps unset distinguishable from set-to-default for EVERY
			// inner type (object, POD, struct, string, container), not just object/POD.
			FProperty* InnerProp = OptProp->GetValueProperty();
			const bool bIsSet = OptProp->IsSet(ValuePtr);
			Hasher.Update(&bIsSet, sizeof(bIsSet));
			if (Options.OnContribution)
			{
				Options.OnContribution(Depth, FString::Printf(TEXT("OPT set=%s"), bIsSet ? TEXT("true") : TEXT("false")));
			}
			if (bIsSet)
			{
				void* InnerValuePtr = OptProp->GetValuePointerForReplaceIfSet(ValuePtr);
				check(InnerValuePtr);
				HashLeafValueInto(Hasher, InnerProp, InnerValuePtr, HashRoot, Options, Depth, Visited);
			}
			return EPropertyVisitorControlFlow::StepOver;
		}

		// POD fast path: hash bytes directly. Skips SerializeItem's tagged-property machinery
		// and the disable-overridable-serialization scope (no SerializeItem call → no override-
		// extension bytes to suppress). CPF_IsPlainOldData is UE's own memcpy-safety gate;
		// HashPodPropertyInto handles POD structs (which can have inter-field padding) by
		// walking their fields rather than memhashing the raw bytes. A POD struct that ALSO declares
		// a custom serializer is excluded here (its identity may live in non-reflected members) and
		// falls through to the unified HashLeafValueInto, which routes it to SerializeItem.
		if (Prop->HasAnyPropertyFlags(CPF_IsPlainOldData) && !IsCustomSerializerStruct(Prop))
		{
			HashPodPropertyInto(Hasher, Prop, ValuePtr);
			if (Options.OnContribution)
			{
				Options.OnContribution(Depth, FString::Printf(TEXT("POD size=%d value=%s"),
					Prop->GetElementSize(), *FormatPropertyValueForDump(Prop, ValuePtr)));
			}
			return EPropertyVisitorControlFlow::StepOver;
		}

		// TMap: hash as an order-independent multiset of (key, value) entries. FMapProperty::SerializeItem
		// iterates in FScriptMapHelper storage order (a function of insert/remove history), so two
		// logically-equal maps built differently would serialize different bytes and mis-bucket. Build a
		// per-entry digest, sort the digests, then feed them in sorted order so equal maps hash equal.
		if (const FMapProperty* MapProp = CastField<FMapProperty>(Prop))
		{
			HashMapInto(Hasher, MapProp, ValuePtr, HashRoot, Options, Depth, Visited);
			return EPropertyVisitorControlFlow::StepOver;
		}

		// TSet: same storage-order instability and the same sorted-digest fix as TMap, over single elements.
		if (const FSetProperty* SetProp = CastField<FSetProperty>(Prop))
		{
			HashSetInto(Hasher, SetProp, ValuePtr, HashRoot, Options, Depth, Visited);
			return EPropertyVisitorControlFlow::StepOver;
		}

		// Everything else (non-POD struct, struct-wrapped container, etc.): delegate to the unified
		// leaf hasher. It field-walks structs and recurses TArray/TMap/TSet so the stable
		// (sorted-digest for map/set, ordered for array) treatment composes at any depth; only
		// genuinely opaque types (delegates, FText, structs with no reflected fields) bottom out in
		// SerializeItem there. This is the only reached for an OVERRIDDEN property (Op != None).
		HashLeafValueInto(Hasher, Prop, ValuePtr, HashRoot, Options, Depth, Visited);
		if (Options.OnContribution)
		{
			Options.OnContribution(Depth, FString::Printf(TEXT("VALUE value=%s"),
				*FormatPropertyValueForDump(Prop, ValuePtr)));
		}
		return EPropertyVisitorControlFlow::StepOver;
	};

	Object->GetClass()->Visit(MutableObject, Callback);
}

} // namespace UE::ArchetypeHash::Private

namespace UE::ArchetypeHash
{

FBlake3Hash ComputeArchetypeHash(const UObject* Object, const FArchetypeHashOptions& Options)
{
	using namespace UE::ArchetypeHash::Private;

	if (!Object)
	{
		return FBlake3Hash();
	}

	FBlake3 Hasher;
	TSet<const UObject*> Visited;
	HashObjectInto(Hasher, Object, /*HashRoot*/ Object, Options, /*Depth*/ 0, Visited);
	return Hasher.Finalize();
}

} // namespace UE::ArchetypeHash

#endif // WITH_EDITORONLY_DATA