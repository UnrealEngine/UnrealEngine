// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Containers/StringFwd.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h" // For UScriptStruct::ICppStructOps which can not be fwd-declared
#include "VerseVM/VVMArray.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMNamedType.h"
#include "VerseVM/VVMProcedure.h"
#include "VerseVM/VVMShape.h"

class UObject;
class UVerseClass;
class UVerseStruct;

namespace Verse
{
enum class EValueStringFormat;
struct FAbstractVisitor;
struct VObject;
struct VValueObject;
struct VNativeStruct;
struct VProcedure;
struct VPackage;
struct VFunction;
struct VScope;
struct VNativeConstructorWrapper;

/// This provides a custom comparison that allows us to do pointer-based compares of each unique string set, rather than hash-based comparisons.
struct FEmergentTypesCacheKeyFuncs : TDefaultMapKeyFuncs<TWriteBarrier<VUniqueStringSet>, TWriteBarrier<VEmergentType>, /*bInAllowDuplicateKeys*/ false>
{
public:
	static bool Matches(KeyInitType A, KeyInitType B);
	static bool Matches(KeyInitType A, const VUniqueStringSet& B);
	static uint32 GetKeyHash(KeyInitType Key);
	static uint32 GetKeyHash(const VUniqueStringSet& Key);
};

enum class EArchetypeEntryFlags : uint8
{
	None = 0,
	/// If the entry in the archetype represents a native field.
	Native = 1 << 0,
	/// If the entry in the archetype will be default-initialized by an expression.
	HasDefaultValueExpression = 1 << 1,
	/// If the field's FProperty should have the CPF_InstancedReference flag.
	IsInstanced = 1 << 2,
};
ENUM_CLASS_FLAGS(EArchetypeEntryFlags)

/// Represents the sequence of fields in a class body, a constructor function or an archetype instantiation.
struct VArchetype : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	struct VEntry
	{
		static VEntry Constant(FAllocationContext Context, VUniqueString& InField, bool bInNative, bool bIsInstanced, VValue InType, VValue InValue);
		static VEntry Field(FAllocationContext Context, VUniqueString& InField, bool bInNative, bool bIsInstanced, VValue InType);
		static VEntry InitializedField(FAllocationContext Context, VUniqueString& InField, bool bInNative, bool bIsInstanced, VValue InType);

		bool IsConstant() const;
		bool IsNative() const;
		bool HasDefaultValueExpression() const;
		bool IsInstanced() const;

		/// Checks if the entry refers to a method that is unbound (i.e. has no `Self`).
		COREUOBJECT_API bool IsMethod() const;

		TWriteBarrier<VUniqueString> Name;

		/// For data members, the declared type.
		TWriteBarrier<VValue> Type;

		/*
		  `Value` should be one of the following:

		  - An uninitialized `VValue`, for a field initializer (regardless of whether or not the field is actually uninitialized).

		  - A constant `VValue` representing a default field value. (This may be a `VFunction` without the `Self` member
			for methods, since they will bind `Self` lazily).
		 */
		TWriteBarrier<VValue> Value;

		EArchetypeEntryFlags Flags;
	};

	/*
	  This only gets initialized at the time of calling `NewClass` at runtime, since that's when the class definition is
	  actually concrete and we don't know it beforehand when creating the archetype with the entries for the class.
	  This is a placeholder since it might not yet be concrete until the module top-level procedures have finished executing.
	 */
	VRestValue Class;

	/*
	  For an archetype of a class, this represents (if any) the superclass archetype, or for a base class, this will be
	  set to an uninitialized `VRestValue`.

	  For a constructor function's archetype, if specified, this represents the archetype for a nested constructor call
	  within the body of an existing constructor function.

	  Currently, in Verse, archetype instantiation may have no more than one constructor invocation.

	  This is also a placeholder since it might not yet be concrete until the module top-level procedures have finished executing.
	 */
	VRestValue NextArchetype;

	/// The number of entries in this constructor object.
	uint32 NumEntries;
	VEntry Entries[];

	static VArchetype& New(FAllocationContext Context, const TArray<VEntry>& InEntries);

	void AppendToStringImpl(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth);

	static void SerializeLayout(FAllocationContext Context, VArchetype*& This, FStructuredArchiveVisitor& Visitor);
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

	/// This loads the method that matches the given name. If it does not exist, returns `nullptr`.
	COREUOBJECT_API VFunction* LoadFunction(FAllocationContext Context, VUniqueString& FieldName, VValue SelfObject);

private:
	static VArchetype& NewUninitialized(FAllocationContext Context, const uint32 InNumEntries)
	{
		size_t NumBytes = offsetof(VArchetype, Entries) + InNumEntries * sizeof(Entries[0]);
		return *new (Context.AllocateFastCell(NumBytes)) VArchetype(Context, InNumEntries);
	}

	VArchetype(FAllocationContext Context, const TArray<VEntry>& InEntries);
	VArchetype(FAllocationContext Context, const uint32 InNumEntries);

	friend struct VClass;
};

struct VClass : VNamedType
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VNamedType);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	enum class EKind : uint8
	{
		Class,
		Struct,
		Interface
	};

	EKind GetKind() const { return Kind; }
	bool IsNativeRepresentation() const { return bNativeRepresentation; }
	bool IsNativeStructWithObjectReferences() const { return bNativeStructWithObjectReferences; }
	bool IsStruct() const { return GetKind() == EKind::Struct; }
	bool IsNativeStruct() const { return IsNativeRepresentation() && IsStruct(); }
	bool IsInterface() const { return GetKind() == EKind::Interface; }

	// Fetches the class name from the full class name
	COREUOBJECT_API FUtf8StringView ExtractClassName() const;

	/// Allocates a new `VValueObject` that has enough space to accomodate the entries in the archetype.
	COREUOBJECT_API VValueObject& NewVObject(FAllocationContext Context, VArchetype& InArchetype);

	FOpResult NewNativeStruct(FAllocationContext Context);

	/// Allocate a new VNativeStruct and move an existing struct into it
	template <class CppStructType>
	VNativeStruct& NewNativeStruct(FAllocationContext Context, CppStructType&& Struct);

	/// Allocate a new `UObject`. This is returned wrapped in a data structure that allows us to know which fields
	/// for it have already been initialized.
	COREUOBJECT_API VNativeConstructorWrapper& NewUObject(FAllocationContext Context);

	COREUOBJECT_API VEmergentType& GetOrCreateEmergentTypeForVObject(FAllocationContext Context, VCppClassInfo* CppClassInfo, VArchetype& InArchetype);
	VEmergentType& GetOrCreateEmergentTypeForNativeStruct(FAllocationContext Context);

	template <class SubTypeOfUStruct>
	SubTypeOfUStruct* GetOrCreateUEType(FAllocationContext Context);

	/// Returns the constructor for the class - this is the "unflattened" constructor that can contain nested calls to other
	/// constructor functions within its entries.
	COREUOBJECT_API VArchetype& GetArchetype() const;

	COREUOBJECT_API VFunction& GetConstructor() const;

	/**
	   Creates a new class.

	   @param InPackageScope        Containing package or null.
	   @param InRelativePath        Path within containing package.
	   @param InClassName           Unqualified name.
	   @param InAttributeIndices
	   @param InAttributes
	   @param InImportStruct        The Unreal class/struct that is being reflected by this Verse VM type.
	   @param bNativeBound
	   @param bNativeRepresentation `true` if this represents a native class (i.e. defined in C++).
	   @param InKind                Class, Struct or Interface.
	   @param InInherited           An array of base classes, in order of inheritance.
	   @param InArchetype           The sequence of fields and blocks in the class body.
	   @param InConstructor         The class body's bytecode that initializes its fields.
	 */
	static VClass& New(
		FAllocationContext Context,
		VPackage* InPackageScope,
		VArray* InRelativePath,
		VArray* InClassName,
		VArray* InAttributeIndices,
		VArray* InAttributes,
		UStruct* InImportStruct,
		const bool bNativeBound,
		const bool bNativeRepresentation,
		const EKind InKind,
		const TArray<VClass*>& InInherited,
		VArchetype& InArchetype,
		VProcedure& InConstructor);

	static void SerializeLayout(FAllocationContext Context, VClass*& This, FStructuredArchiveVisitor& Visitor);
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

private:
	COREUOBJECT_API VClass(
		FAllocationContext Context,
		VPackage* InPackageScope,
		VArray* InRelativePath,
		VArray* InClassName,
		VArray* InAttributeIndices,
		VArray* InAttributes,
		UStruct* InImportStruct,
		const bool bInNativeBound,
		const bool bInNativeRepresentation,
		const EKind InKind,
		const TArray<VClass*>& InInherited,
		VArchetype& InArchetype,
		VProcedure& InConstructor);

	COREUOBJECT_API VClass(FAllocationContext Context, uint32 NumInherited);

	/// Append to `Entries` those elements of `Base` which are not already overridden, indicated by `Fields`.
	COREUOBJECT_API static void Extend(TSet<VUniqueString*>& Fields, TArray<VArchetype::VEntry>& Entries, const VArchetype& Base);

	/// Walks a chain of archetypes recursively, calling FieldCallbackProc for each entry.
	/// BaseIndex is added to the entry indices passed to FieldCallbackProc; initial callers probably just want 0.
	static void WalkArchetypeFields(
		FAllocationContext Context,
		VArchetype& InArchetype,
		int32 BaseIndex,
		bool bConstructBases,
		TFunction<void(VArchetype::VEntry&, int32)> FieldCallbackProc);

	/// Creates an associated UClass or UScriptStruct for this VClass
	COREUOBJECT_API UStruct* CreateUEType(FAllocationContext Context);

	COREUOBJECT_API VEmergentType& GetOrCreateEmergentTypeForImportedNativeStruct(FAllocationContext Context);

	/// Initialize an instance using the constructor
	FOpResult InitInstance(FAllocationContext Context, VShape& Shape, void* Data) const;

	bool SubsumesImpl(FAllocationContext, VValue);

	void CreateShapeForUStruct(
		FAllocationContext Context,
		TFunction<FProperty*(VArchetype::VEntry&, int32)>&& CreateProperty,
		TFunction<UFunction*(VArchetype::VEntry&)>&& CreateFunction);
	void ValidateShape();
	void CreateShapeForExistingUStruct(FAllocationContext Context);
	UFunction* MaybeCreateUFunctionForCallee(Verse::FAllocationContext Context, VValue Callee);

	EKind Kind;

	bool bNativeRepresentation;
	bool bNativeStructWithObjectReferences;

	// Super classes and interfaces. The single superclass is always first.
	uint32 NumInherited;

	/// Represents the fields in the class. May contain entries that point to other delegating archetypes (if this is a
	/// subclass).
	TWriteBarrier<VArchetype> Archetype;

	/// This is the body function (wrapped with `(super:)`) that contains the bytecode which handles initialization of
	/// the class fields.
	TWriteBarrier<VFunction> Constructor;

	// TODO: (yiliang.siew) This should be a weak map when we can support it in the GC. https://jira.it.epicgames.com/browse/SOL-5312
	/// This is a cache that allows for fast vending of emergent types based on the fields being overridden.
	TMap<TWriteBarrier<VUniqueStringSet>, TWriteBarrier<VEmergentType>, FDefaultSetAllocator, FEmergentTypesCacheKeyFuncs> EmergentTypesCache;

	/// The in-order list of superclasses that this class inherits from.
	TWriteBarrier<VClass> Inherited[];

	friend class FInterpreter;
	friend class UVerseClass;
};

template <class SubTypeOfUStruct>
inline SubTypeOfUStruct* VClass::GetOrCreateUEType(FAllocationContext Context)
{
	return HasUEType() ? GetUETypeChecked<SubTypeOfUStruct>() : CastChecked<SubTypeOfUStruct>(CreateUEType(Context));
}

} // namespace Verse
#endif // WITH_VERSE_VM
