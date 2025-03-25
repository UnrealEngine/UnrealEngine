// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMClass.h"
#include "Async/ExternalMutex.h"
#include "UObject/Class.h"
#include "UObject/CoreRedirects.h"
#include "UObject/GarbageCollectionSchema.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/VerseValueProperty.h"
#include "VerseVM/Inline/VVMClassInline.h"
#include "VerseVM/Inline/VVMEnterVMInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/Inline/VVMNativeConstructorWrapperInline.h"
#include "VerseVM/Inline/VVMNativeStructInline.h"
#include "VerseVM/Inline/VVMObjectInline.h"
#include "VerseVM/Inline/VVMScopeInline.h"
#include "VerseVM/Inline/VVMShapeInline.h"
#include "VerseVM/Inline/VVMUniqueStringInline.h"
#include "VerseVM/Inline/VVMValueObjectInline.h"
#include "VerseVM/VVMAttribute.h"
#include "VerseVM/VVMEngineEnvironment.h"
#include "VerseVM/VVMFunction.h"
#include "VerseVM/VVMGlobalTrivialEmergentTypePtr.h"
#include "VerseVM/VVMInstantiationContext.h"
#include "VerseVM/VVMNativeFunction.h"
#include "VerseVM/VVMNativeStruct.h"
#include "VerseVM/VVMProcedure.h"
#include "VerseVM/VVMValuePrinting.h"
#include "VerseVM/VVMVar.h"
#include "VerseVM/VVMVerse.h"
#include "VerseVM/VVMVerseFunction.h"

namespace Verse
{

template <typename TVisitor>
void Visit(TVisitor& Visitor, VArchetype::VEntry& Entry)
{
	Visitor.Visit(Entry.Name, TEXT("Name"));
	Visitor.Visit(Entry.Type, TEXT("Type"));
	Visitor.Visit(Entry.Value, TEXT("Value"));
	Visitor.Visit(reinterpret_cast<std::underlying_type_t<EArchetypeEntryFlags>&>(Entry.Flags), TEXT("Flags"));
}

bool VArchetype::VEntry::IsMethod() const
{
	VValue EntryValue = Value.Get();
	if (VFunction* EntryFunction = EntryValue.DynamicCast<VFunction>())
	{
		return !EntryFunction->HasSelf();
	}
	else if (VNativeFunction* EntryNativeFunction = EntryValue.DynamicCast<VNativeFunction>())
	{
		return !EntryNativeFunction->HasSelf();
	}
	return false;
}

DEFINE_DERIVED_VCPPCLASSINFO(VArchetype);
TGlobalTrivialEmergentTypePtr<&VArchetype::StaticCppClassInfo> VArchetype::GlobalTrivialEmergentType;

template <typename TVisitor>
void VArchetype::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Class, TEXT("Class"));
	Visitor.Visit(NextArchetype, TEXT("NextArchetype"));
	Visitor.Visit(Entries, NumEntries, TEXT("Entries"));
}

void VArchetype::SerializeLayout(FAllocationContext Context, VArchetype*& This, FStructuredArchiveVisitor& Visitor)
{
	uint32 NumEntries = 0;
	if (!Visitor.IsLoading())
	{
		NumEntries = This->NumEntries;
	}

	Visitor.Visit(NumEntries, TEXT("NumEntries"));
	if (Visitor.IsLoading())
	{
		This = &VArchetype::NewUninitialized(Context, NumEntries);
	}
}

void VArchetype::SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor)
{
	Visitor.Visit(Class, TEXT("Class"));
	Visitor.Visit(NextArchetype, TEXT("NextArchetype"));
	Visitor.Visit(Entries, NumEntries, TEXT("Entries"));
}

void VArchetype::AppendToStringImpl(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	if (IsCellFormat(Format))
	{
		Builder.Append(UTF8TEXT("\n"));
		for (uint32 Index = 0; Index < NumEntries; ++Index)
		{
			const VEntry& Entry = Entries[Index];
			Builder << UTF8TEXT("\t");
			Builder.Appendf(UTF8TEXT("UniqueString(\"%s\")"), Verse::Names::RemoveQualifier(Entry.Name->AsStringView()).GetData());
			Builder << UTF8TEXT(" : Entry(Value: ");
			Entry.Value.Get().AppendToString(Builder, Context, Format, RecursionDepth + 1);
			Builder << UTF8TEXT(", IsConstant: ");
			Builder << (Entry.IsConstant() ? UTF8TEXT("true") : UTF8TEXT("false"));
			Builder << UTF8TEXT(", HasDefaultValueExpression: ");
			Builder << (Entry.HasDefaultValueExpression() ? UTF8TEXT("true") : UTF8TEXT("false"));
			Builder << UTF8TEXT(", IsNative: ");
			Builder << (Entry.IsNative() ? UTF8TEXT("true") : UTF8TEXT("false"));
			Builder << UTF8TEXT("))\n");
		}
	}
}

VFunction* VArchetype::LoadFunction(FAllocationContext Context, VUniqueString& FieldName, VValue SelfObject)
{
	// TODO: (yiliang.siew) This should probably be improved with inline caching or a hashtable instead for constructors
	// with lots of entries.
	for (uint32 Index = 0; Index < NumEntries; ++Index)
	{
		VEntry& CurrentEntry = Entries[Index];
		if (*CurrentEntry.Name.Get() != FieldName)
		{
			continue;
		}
		if (VFunction* Procedure = Entries[Index].Value.Get().DynamicCast<VFunction>(); Procedure && !Procedure->HasSelf())
		{
			// At this point `(super:)`/captures for the scope should already be filled in.
			VFunction& NewFunction = Procedure->Bind(Context, SelfObject);
			return &NewFunction;
		}
	}
	return nullptr;
}

DEFINE_DERIVED_VCPPCLASSINFO(VClass)
TGlobalTrivialEmergentTypePtr<&VClass::StaticCppClassInfo> VClass::GlobalTrivialEmergentType;

template <typename TVisitor>
void VClass::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Archetype, TEXT("Archetype"));
	Visitor.Visit(Constructor, TEXT("Constructor"));
	Visitor.Visit(Inherited, NumInherited, TEXT("Inherited"));

	UE::FExternalMutex ExternalMutex(Mutex);
	UE::TUniqueLock Lock(ExternalMutex);
	Visitor.Visit(EmergentTypesCache, TEXT("EmergentTypesCache"));
}

void VClass::SerializeLayout(FAllocationContext Context, VClass*& This, FStructuredArchiveVisitor& Visitor)
{
	uint32 NumInherited = 0;
	if (!Visitor.IsLoading())
	{
		NumInherited = This->NumInherited;
	}

	Visitor.Visit(NumInherited, TEXT("NumInherited"));
	if (Visitor.IsLoading())
	{
		size_t NumBytes = offsetof(VClass, Inherited) + NumInherited * sizeof(Inherited[0]);
		This = new (Context.Allocate(FHeap::DestructorSpace, NumBytes)) VClass(Context, NumInherited);
	}
}

void VClass::SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor)
{
	VNamedType::SerializeImpl(Context, Visitor);
	Visitor.Visit(reinterpret_cast<std::underlying_type_t<EKind>&>(Kind), TEXT("Kind"));
	Visitor.Visit(reinterpret_cast<std::underlying_type_t<EFlags>&>(Flags), TEXT("Flags"));
	Visitor.Visit(Archetype, TEXT("Archetype"));
	Visitor.Visit(Constructor, TEXT("Constructor"));
	Visitor.Visit(Inherited, NumInherited, TEXT("Inherited"));
}

VClass::VClass(
	FAllocationContext Context,
	VPackage* InPackageScope,
	VArray* InPath,
	VArray* InClassName,
	VArray* InAttributeIndices,
	VArray* InAttributes,
	UStruct* InImportStruct,
	bool bInNativeBound,
	EKind InKind,
	EFlags InFlags,
	const TArray<VClass*>& InInherited,
	VArchetype& InArchetype,
	VProcedure& InConstructor)
	: VNamedType(
		Context,
		&GlobalTrivialEmergentType.Get(Context),
		InPackageScope,
		InPath,
		InClassName,
		InAttributeIndices,
		InAttributes,
		InImportStruct,
		bInNativeBound)
	, Kind(InKind)
	, Flags(InFlags)
	, bUETypeHasBeenCreated(false)
	, NumInherited(InInherited.Num())
{
	checkSlow(!IsNativeBound() || IsNativeRepresentation());
	/*
	  We stuff the `(super:)` information into the constant functions for this class pointing directly to the
	  superclass, since that is the same for all instances. We're doing it here since this is the first occurrence where
	  the function entries first gets associated with the class by virtue of the constructor being passed
	  here. Additionally, we only run this for the entries of the current constructor being passed in since the base
	  classes don't need to have their entries updated. (They should be updated when they themselves are being
	  constructed.)

	  For every entry in the archetype that is a procedure, it's only when we create the `VClass` at runtime that we know
	  the superclass. We therefore create a single `VScope` object for each class that contains its superclass information
	  (if any), and rebind each procedure in the class's archetype into a function that points to said scope; thus we only
	  need to allocate a single scope per-class that is shared between all the methods of the class.

	  If we get a procedure, we wrap it in a function that can store the given scope - we differentiate between _actual_
	  functions that are in entries (e.g. if a field points to a free function, for example), whose scopes we _don't_
	  want to modify (since they already presumably capture whatever their lexical scope is outside of the fact that
	  this class field is pointing to said function.)

	  The constructor being passed in shouldn't be responsible for filling in the `(super:)` since it doesn't know what
	  class it's creating it for - it's only here, when we construct the class, that we know.

	  The reason we do all this on a copy of the constructor being passed in, and not the constructor itself, is because
	  the constructor that's passed in is the "template" constructor for this class, and we want to be able to re-use it
	  in the future for other things (such as parametric classes that will also need to have their own constructor with
	  potentially same fields with different entry types).
	*/

	for (uint32 Index = 0; Index < NumInherited; ++Index)
	{
		new (&Inherited[Index]) TWriteBarrier<VClass>(Context, InInherited[Index]);
	}

	Archetype.Set(Context, VArchetype::NewUninitialized(Context, InArchetype.NumEntries));

	// We only link the archetypes of base-classes as we rely on them to run ctors correctly
	// For inherited interfaces we look directly at our `Inherited` array when walking archetype fields as we have no ctor ordering to worry about
	VClass* BaseClass = nullptr;
	if (NumInherited > 0 && Inherited[0]->GetKind() == VClass::EKind::Class)
	{
		// `(super:)` only refers to the first superclass in the inheritance hierarchy - `(super:)` can't be chained.
		// There are no captures here because anything that the class can capture right now (e.g. module-level variables)
		// are going to be available in the frame.
		BaseClass = Inherited[0].Get();

		// Also point the current class's delegating archetype to point to the superclass's archetype,
		// since after we finish construction of this class, we should be continuing with the immediate superclass.
		Archetype->NextArchetype.Set(Context, *BaseClass->Archetype.Get());
	}

	VScope& ClassScope = VScope::New(Context, BaseClass);

	// NOTE: (yiliang.siew) We mark the constructor with a backpointer to the current class it was used to construct with
	// since we need this information in constructor functions.
	Archetype->Class.Set(Context, *this);

	for (uint32 Index = 0; Index < InArchetype.NumEntries; ++Index)
	{
		new (&Archetype->Entries[Index]) VArchetype::VEntry(InArchetype.Entries[Index]); // Copy the entry over from the template archetype to the current class.
		VArchetype::VEntry& CurrentEntry = Archetype->Entries[Index];
		// We put `VProcedure`s in the constructors for methods during codegen time.
		// Unless it's a native function, in which case the full `VNativeFunction` is put in the constructor entry.
		if (VProcedure* CurrentProcedure = CurrentEntry.Value.Get().DynamicCast<VProcedure>())
		{
			VFunction& NewFunctionWithSuper = VFunction::NewUnbound(Context, *CurrentProcedure, ClassScope);
			CurrentEntry.Value.Set(Context, NewFunctionWithSuper);
		}
	}

	// For the class body procedure itself, we also need to wrap it with a scope that contains `(super:)` since class fields
	// can also reference the superclass.
	VFunction& NewConstructorFunctionWithSuper = VFunction::NewUnbound(Context, InConstructor, ClassScope);
	Constructor.Set(Context, NewConstructorFunctionWithSuper);
}

VClass::VClass(FAllocationContext Context, uint32 InNumInherited)
	: VNamedType(Context, &GlobalTrivialEmergentType.Get(Context), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, false)
	, NumInherited(InNumInherited)
{
	for (uint32 Index = 0; Index < NumInherited; ++Index)
	{
		new (&Inherited[Index]) TWriteBarrier<VClass>{};
	}
}

VValueObject& VClass::NewVObject(FAllocationContext Context, VArchetype& InArchetype)
{
	V_DIE_IF(IsNativeRepresentation());

	VEmergentType& NewEmergentType = GetOrCreateEmergentTypeForVObject(Context, &VValueObject::StaticCppClassInfo, InArchetype);
	VValueObject* NewObject = &VValueObject::NewUninitialized(Context, NewEmergentType);

	if (Kind == EKind::Struct)
	{
		NewObject->SetIsStruct();
	}

	// TODO(SOL-7928): Remove this check. It is a hack for BPVM compatibility.
	if (EnumHasAllFlags(FInstantiationScope::Context.Flags, RF_ArchetypeObject))
	{
		NewObject->Misc2 |= VCell::ArchetypeTag;
	}

	return *NewObject;
}

FOpResult VClass::NewNativeStruct(FAllocationContext Context)
{
	V_DIE_UNLESS(IsNativeStruct());

	VEmergentType& ExistingEmergentType = *GetUETypeChecked<UVerseStruct>()->EmergentType;
	VNativeStruct* NewObject = &VNativeStruct::NewUninitialized(Context, ExistingEmergentType);
	FOpResult Result = InitInstance(Context, *ExistingEmergentType.Shape, NewObject->GetData(*ExistingEmergentType.CppClassInfo));
	if (!Result.IsReturn())
	{
		return Result;
	}

	VNativeConstructorWrapper& ObjectWrapper = VNativeConstructorWrapper::New(Context, *NewObject);
	V_RETURN(ObjectWrapper);
}

VNativeConstructorWrapper& VClass::NewUObject(FAllocationContext Context)
{
	V_DIE_IF(IsStruct());

	UObject* Outer = FInstantiationScope::Context.Outer;
	// TODO: Should this use FContentScope's GetInstantiationOuter before falling back to the transient package?
	if (!Outer)
	{
		Outer = GetTransientPackage();
	}

	UVerseClass* ObjectUClass = GetOrCreateUEType<UVerseClass>(Context);
	FStaticConstructObjectParameters Parameters(ObjectUClass);
	// Note: Object will get a default name based on class name
	// TODO: Set instancing graph properly
	Parameters.Outer = Outer;
	// We are using RF_BeingRegenerated to signal to UVerseClass::PostInitInstance that we don't want the root constructor to run on this object
	// It is safe to repurpose this flag since it is otherwise just used for UClasses, and this object is guaranteed to not be a UClass
	checkSlow(!ObjectUClass->IsChildOf(UClass::StaticClass()));
	Parameters.SetFlags = FInstantiationScope::Context.Flags | RF_BeingRegenerated;
	UObject* NewObject = StaticConstructObject_Internal(Parameters);
	V_DIE_UNLESS(NewObject);
	NewObject->ClearFlags(RF_BeingRegenerated); // No longer needed once the object has been created

	VNativeConstructorWrapper& WrappedObject = VNativeConstructorWrapper::New(Context, *NewObject);
	return WrappedObject;
}

void VClass::WalkArchetypeFields(
	FAllocationContext Context,
	VArchetype& InArchetype,
	int32 BaseIndex,
	bool bConstructBases,
	TFunction<void(VArchetype::VEntry&, int32)> FieldCallbackProc)
{
	/*
	  This function walks the entries of the given archetype recursively and helps to figure out the final shape for the
	  object to be allocated. The reason we track the object-only fields is so that we can calculate a hash for the emergent
	  type that distinguishes between different archetype instantiations that may override a field's default value (thus
	  demoting the data to be stored in the object instead of the shape).

	  It accounts for both actual class archetypes, and ones for constructor functions - those that represent the
	  initializers within a body of said function.

	  We can identify if we are currently walking a archetype that represents a class body, because of the backpointer
	  each archetype has to its class, along with each class also having a pointer to its archetype - we check that
	  the archetype points to a class that again points to said archetype for the former case.

	  In the case of a constructor function with no nested constructor function calls, the delegating archetype is set
	  to the class archetype that the constructor function is creating an instance of. This is because it needs to
	  finish initialization of the fields in the class since the class body itself may initialize fields that the
	  constructor function does not.

	  In the case of a constructor function that has a nested constructor call, but the nested constructor call returns
	  the same class type, the delegating archetype of the current archetype is set to that nested archetype as
	  per-normal, since _that_ archetype will be of the case mentioned directly prior.

	  In the case of a constructor function that has a nested constructor call that returns a superclass type, the
	  delegating archetype will be set to the delegating constructor function's archetype - however, as we iterate
	  over it here, we first walk the _current_ class body's archetype first. This follows the object archetype
	  construction semantics.

	  The `bShouldConstructBases` flag essentially acts as a check to help implement that fact that we're going to call
	  the current subclass's body constructor first to finish initializing the fields that the subclass would normally,
	  but we don't want it to also call the base class body constructor as part of its procedure since that would be
	  handled by the delegating constructor of the base class type. (Each class body procedure takes an argument for
	  this as well, which is done in the code generator.)

	  For a subclass's archetype - the delegating archetype should be set to the base class's archetype.
	  For a base class's archetype - there is no next constructor to be called, and thus we can finish walking at this point.
	 */
	for (int32 Index = 0; Index < InArchetype.NumEntries; ++Index)
	{
		FieldCallbackProc(InArchetype.Entries[Index], BaseIndex + Index);
	}
	BaseIndex += InArchetype.NumEntries;

	VClass& InArchetypeClass = InArchetype.Class.Get(Context).StaticCast<VClass>();
	VArchetype* NextArchetype = InArchetype.NextArchetype.Get(Context).DynamicCast<VArchetype>();
	if (NextArchetype)
	{
		VClass& NextArchetypeClass = NextArchetype->Class.Get(Context).StaticCast<VClass>();
		// If NextArchetype corresponds to a constructor function for a base class, finish constructing the current class first.
		bool bNextArchetypeForConstructor = NextArchetype != &NextArchetypeClass.GetArchetype();
		bool bNextArchetypeForBase = &InArchetypeClass != &NextArchetypeClass;
		if (bNextArchetypeForConstructor && bNextArchetypeForBase)
		{
			WalkArchetypeFields(Context, InArchetypeClass.GetArchetype(), BaseIndex, /*bConstructBases*/ false, FieldCallbackProc);
			BaseIndex += NextArchetype->NumEntries;
		}

		if (bConstructBases)
		{
			WalkArchetypeFields(Context, *NextArchetype, BaseIndex, /*bConstructBases*/ true, FieldCallbackProc);
		}
	}

	bool bIsClassArchetype = &InArchetype == &InArchetypeClass.GetArchetype();
	if (bConstructBases && bIsClassArchetype && InArchetypeClass.NumInherited > 0)
	{
		uint32 Index = InArchetypeClass.Inherited[0]->GetKind() == VClass::EKind::Class;
		for (; Index < InArchetypeClass.NumInherited; ++Index)
		{
			WalkArchetypeFields(Context, InArchetypeClass.Inherited[Index]->GetArchetype(), BaseIndex, /*bConstructBases*/ true, FieldCallbackProc);
		}
	}
}

VEmergentType& VClass::GetOrCreateEmergentTypeForVObject(FAllocationContext Context, VCppClassInfo* CppClassInfo, VArchetype& InArchetype)
{
	V_DIE_IF_MSG(IsNativeRepresentation(), "This code path for archetype instantiation should only be executed for non-native Verse objects!");

	// TODO: This in the future shouldn't even require a hash table lookup when we introduce inline caching for this.
	TSet<VUniqueString*> ObjectFields;
	ObjectFields.Reserve(InArchetype.NumEntries);
	VShape::FieldsMap ShapeFields;
	ShapeFields.Reserve(InArchetype.NumEntries);
	WalkArchetypeFields(Context, InArchetype, 0, /*bConstructBases*/ true,
		[&ShapeFields, &ObjectFields, &Context](VArchetype::VEntry& Entry, int32) {
			// e.g. for `c := class { var X:int = 0 }`, `X`'s data is stored in the object, not the shape.
			if (!Entry.IsConstant())
			{
				const VShape::VEntry& ExistingEntry = ShapeFields.FindOrAdd({Context, *Entry.Name}, VShape::VEntry::Offset());
				// If it already was added as a constant field, don't add it to the fields that would live on the object.
				if (ExistingEntry.Type != EFieldType::Constant)
				{
					ObjectFields.FindOrAdd(Entry.Name.Get());
				}
			}
			else
			{
				ShapeFields.FindOrAdd({Context, *Entry.Name}, VShape::VEntry::Constant(Context, Entry.Value.Get()));
			}
		});

	// At this point, we have all the fields and their types, so we can now create an emergent type representing it.
	VUniqueStringSet& ObjectFieldNames = VUniqueStringSet::New(Context, ObjectFields);
	const uint32 ArcheTypeHash = GetSetVUniqueStringTypeHash(ObjectFields);
	// Note: We can look up the emergent type without locking our Mutex since this thread is the only one mutating the hash table
	if (TWriteBarrier<VEmergentType>* ExistingEmergentType = EmergentTypesCache.FindByHash(ArcheTypeHash, ObjectFieldNames))
	{
		return *ExistingEmergentType->Get();
	}

	// Compute the shape by interning the set of fields.
	VShape* NewShape = VShape::New(Context, MoveTemp(ShapeFields));
	VEmergentType* NewEmergentType = VEmergentType::New(Context, NewShape, this, CppClassInfo);
	V_DIE_IF(NewEmergentType == nullptr);

	UE::FExternalMutex ExternalMutex(Mutex);
	UE::TUniqueLock Lock(ExternalMutex);

	// This new type will then be kept alive in the cache to re-vend if ever the exact same set of fields are used for
	// archetype instantiation of a different object.
	EmergentTypesCache.AddByHash(ArcheTypeHash, {Context, ObjectFieldNames}, {Context, *NewEmergentType});

	return *NewEmergentType;
}

VEmergentType& VClass::GetOrCreateEmergentTypeForImportedNativeStruct(FAllocationContext Context)
{
	V_DIE_UNLESS(IsNativeStruct());

	// Note: We can look up the emergent type without locking our Mutex since this thread is the only one mutating the hash table
	const uint32 SingleHash = 0; // For native structs, we only ever store one emergent type, regardless of archetype
	if (TWriteBarrier<VEmergentType>* ExistingEmergentType = EmergentTypesCache.FindByHash(SingleHash, TWriteBarrier<VUniqueStringSet>{}))
	{
		return *ExistingEmergentType->Get();
	}

	// Make sure alignment holds for this native struct
	UScriptStruct::ICppStructOps* CppStructOps = GetUETypeChecked<UScriptStruct>()->GetCppStructOps();
	V_DIE_UNLESS(CppStructOps->GetAlignment() <= VObject::DataAlignment);

	// Imported structs have no shape since their internals are opaque
	VEmergentType* NewEmergentType = VEmergentType::New(Context, nullptr, this, &VNativeStruct::StaticCppClassInfo);

	UE::FExternalMutex ExternalMutex(Mutex);
	UE::TUniqueLock Lock(ExternalMutex);

	// Keep alive in cache for future requests
	EmergentTypesCache.AddByHash(SingleHash, {Context, nullptr}, {Context, NewEmergentType});

	return *NewEmergentType;
}

void VClass::CreateShapeForUStruct(
	Verse::FAllocationContext Context,
	TFunction<FProperty*(VArchetype::VEntry&, int32)>&& CreateProperty,
	TFunction<UFunction*(VArchetype::VEntry&)>&& CreateFunction)
{
	UStruct* UeClassOrStruct = GetUETypeChecked<UStruct>(); // will fail if not set, must be set

	VShape* SuperShape = nullptr;
	if (UClass* UeClass = Cast<UClass>(UeClassOrStruct))
	{
		if (UVerseClass* SuperVerseUClass = Cast<UVerseClass>(UeClass->GetSuperStruct()))
		{
			SuperShape = SuperVerseUClass->Shape.Get();
		}
	}

	VShape::FieldsMap ShapeFields;
	ShapeFields.Reserve(Archetype->NumEntries);

	WalkArchetypeFields(Context, *Archetype.Get(), 0, /*bConstructBases*/ true,
		[this, Context, &CreateProperty, &CreateFunction, SuperShape, &ShapeFields](VArchetype::VEntry& Entry, int32 Index) {
			// UObjects store data fields as properties in the object, and methods in the function map.
			if (!Entry.IsMethod())
			{
				const VShape::VEntry* SuperEntry = SuperShape ? SuperShape->GetField(*Entry.Name) : nullptr;
				if (SuperEntry)
				{
					// If the super shape has it, recycle the same property
					V_DIE_UNLESS(SuperEntry->IsProperty());
					ShapeFields.FindOrAdd({Context, *Entry.Name}, *SuperEntry);
				}
				else
				{
					VValue FieldType = Entry.Type.Follow();
					V_DIE_UNLESS(!FieldType.IsUninitialized() && !FieldType.IsPlaceholder());
					FProperty* FieldProperty = CreateProperty(Entry, Index);
					V_DIE_UNLESS(FieldProperty != nullptr);
					if (FieldType.IsCellOfType<VPointerType>())
					{
						ShapeFields.FindOrAdd({Context, *Entry.Name}, VShape::VEntry::PropertyVar(FieldProperty));
					}
					else
					{
						ShapeFields.FindOrAdd({Context, *Entry.Name}, VShape::VEntry::Property(FieldProperty));
					}
				}
			}
			else
			{
				if (!ShapeFields.Contains({Context, *Entry.Name}))
				{
					CreateFunction(Entry);
				}
				ShapeFields.FindOrAdd({Context, *Entry.Name}, VShape::VEntry::Constant(Context, Entry.Value.Get()));
			}
		});
	VShape* Shape = VShape::New(Context, MoveTemp(ShapeFields));
	if (UVerseClass* UeClass = Cast<UVerseClass>(UeClassOrStruct))
	{
		UeClass->Shape.Set(Context, *Shape);
	}
	else if (UVerseStruct* UeStruct = Cast<UVerseStruct>(UeClassOrStruct))
	{
		UeStruct->EmergentType.Set(Context, VEmergentType::New(Context, Shape, this, &VNativeStruct::StaticCppClassInfo));
	}
}

void VClass::ValidateShape()
{
	UStruct* UeClassOrStruct = GetUETypeChecked<UStruct>(); // will fail if not set, must be set

	if (UVerseStruct* UeStruct = Cast<UVerseStruct>(UeClassOrStruct))
	{
		UScriptStruct::ICppStructOps* CppStructOps = UeStruct->GetCppStructOps();
		V_DIE_UNLESS(CppStructOps->GetAlignment() <= VObject::DataAlignment);

		for (auto It = UeStruct->EmergentType->Shape->CreateFieldsIterator(); It; ++It)
		{
			switch (It->Value.Type)
			{
				case EFieldType::FProperty:
				case EFieldType::FVerseProperty:
					// These are traced by VNativeStruct.
					break;
				case EFieldType::Offset:
				case EFieldType::FPropertyVar:
				case EFieldType::Constant:
					V_DIE("Unexpected field type in a native struct");
					break;
			}
		}
	}
}

void VClass::CreateShapeForExistingUStruct(FAllocationContext Context)
{
	UStruct* UeType = GetUEType<UStruct>();
	auto CreateProperty = [this, UeType](VArchetype::VEntry& Entry, int32) {
		FString Name = Entry.Name.Get()->AsString();
		FStringView PropName = Verse::Names::RemoveQualifier(Name);
		FStringView CrcPropName = Entry.UseCRCName() ? Name : PropName;
		FName UePropName = Verse::Names::VersePropToUEFName(PropName, CrcPropName);
		FProperty* FieldProperty = UeType->FindPropertyByName(UePropName);
		check(FieldProperty); // should have been verified at script compile time
		return FieldProperty;
	};
	auto CreateFunction = [](VArchetype::VEntry&) {
		return nullptr;
	};
	CreateShapeForUStruct(Context, CreateProperty, CreateFunction);
}

namespace
{
DEFINE_FUNCTION(InvokeCalleeThunk)
{
	Verse::FOpResult OpResult{Verse::FOpResult::Error};

	AutoRTFM::Open([&] {
		// TODO: Marshal arguments
		Verse::VFunction::Args ArgValues;
		P_FINISH;

		FRunningContext VMContext{FRunningContextPromise{}};
		UVerseFunction* ThisFunction = CastChecked<UVerseFunction>(Stack.CurrentNativeFunction);
		Verse::VValue Self(Context);

		// Invoke the callee
		VMContext.EnterVM([VMContext, ThisFunction, Self, &ArgValues, &OpResult] {
			Verse::VValue Callee = ThisFunction->Callee.Get();
			if (Verse::VFunction* Function = Callee.DynamicCast<Verse::VFunction>())
			{
				OpResult = Function->InvokeWithSelf(VMContext, Self, MoveTemp(ArgValues));
			}
			else if (Verse::VNativeFunction* NativeFunction = Callee.DynamicCast<Verse::VNativeFunction>())
			{
				OpResult = NativeFunction->Thunk(VMContext, Self, ArgValues);
			}
		});
	});

	// TODO: Marshal return value and handle other outcomes
	ensure(OpResult.IsReturn());
}
} // namespace

UFunction* VClass::MaybeCreateUFunctionForCallee(Verse::FAllocationContext Context, VValue Callee)
{
	VUniqueString* Name = nullptr;
	uint32 NumPositionalParameters = 0;
	uint32 NumNamedParameters = 0;
	if (VFunction* Function = Callee.DynamicCast<VFunction>())
	{
		Name = Function->Procedure->Name.Get();
		NumPositionalParameters = Function->Procedure->NumPositionalParameters;
		NumNamedParameters = Function->Procedure->NumNamedParameters;
	}
	else if (VNativeFunction* NativeFunction = Callee.DynamicCast<VNativeFunction>())
	{
		Name = NativeFunction->Name.Get();
		NumPositionalParameters = NativeFunction->NumPositionalParameters;
		NumNamedParameters = 0;
	}

	// For now, we support only functions with no arguments
	const bool bShouldGenerateUFunction = (NumPositionalParameters + NumNamedParameters == 0);
	if (!bShouldGenerateUFunction)
	{
		return nullptr;
	}

	// Create a new UFunction and add it the class's field list and function map
	UClass* UeClass = GetUETypeChecked<UClass>();
	FName FunctionName = Verse::Names::VerseFuncToUEFName(FString(Name->AsStringView()));
	ensure(!StaticFindObjectFast(UVerseFunction::StaticClass(), UeClass, FunctionName));
	UVerseFunction* CalleeFunction = NewObject<UVerseFunction>(UeClass, FunctionName);
	CalleeFunction->FunctionFlags |= FUNC_Public | FUNC_Native;
	CalleeFunction->SetNativeFunc(&InvokeCalleeThunk);
	CalleeFunction->InitializeDerivedMembers();
	CalleeFunction->Callee.Set(Context, Callee);
	return CalleeFunction;
}

void VClass::ValidateImportAs(FAllocationContext Context)
{
	UStruct* UeClassOrStruct = GetUETypeChecked<UStruct>(); // will fail if not set, must be set

	// Loop over entries and validate they match our imports properties
	// TODO: Log validation errors and throw a runtime_error after we've reported them all
	for (uint32 Index = 0; Index < Archetype->NumEntries; ++Index)
	{
		VArchetype::VEntry& Entry = Archetype->Entries[Index];
		if (!Entry.IsMethod()) // only validate data members
		{
			FString Name = Entry.Name.Get()->AsString();
			FStringView PropName = Verse::Names::RemoveQualifier(Name);
			FStringView CrcPropName = Entry.UseCRCName() ? Name : PropName;
			FName UEVerseName = Verse::Names::VersePropToUEFName(PropName, CrcPropName);
			if (FProperty* ExistingProperty = UeClassOrStruct->FindPropertyByName(UEVerseName))
			{
				VType* PropertyType = Entry.Type.Get().Follow().DynamicCast<VType>();
				if (!VerseVM::GetEngineEnvironment()->ValidateProperty(Context, FName(PropName.GetData()), PropertyType, ExistingProperty, Entry.IsInstanced()))
				{
					V_DIE("The imported type: `%s` does not have the required property type for the property `%s`", *GetBaseName().AsString(), PropName.GetData());
				}
			}
			else
			{
				V_DIE("The imported type: `%s` does not contain the required property `%s`", *GetBaseName().AsString(), PropName.GetData());
			}
		}
	}
}

UStruct* VClass::CreateUEType(FAllocationContext Context)
{
	ensure(!HasUEType());           // Caller must ensure that this is not already set
	ensure(!bUETypeHasBeenCreated); // We should only get here through `GetOrCreateUEType`, and this should be false
	bUETypeHasBeenCreated = true;

	// Create the new UClass/UScriptStruct object

	IEngineEnvironment* Environment = VerseVM::GetEngineEnvironment();
	check(Environment);

	// Create package for the class/struct
	UPackage* UePackage = Package->GetOrCreateUPackage(Context);

	EVersePackageType PackageType;
	Names::GetUPackagePath(Package->GetName().AsStringView(), &PackageType);
	UTF8CHAR Separator = PackageType == EVersePackageType::VNI ? UTF8CHAR('_') : UTF8CHAR('-');

	TUtf8StringBuilder<Names::DefaultNameLength> UeName;
	AppendMangledName(UeName, Separator);

	// Create the UE class/struct
	UStruct* UeClassOrStruct = nullptr;
	UVerseStruct* UeStruct = nullptr;
	UVerseClass* UeClass = nullptr;
	if (IsStruct())
	{
		// Create the UE script struct

		AddRedirect(ECoreRedirectFlags::Type_Struct);

		TUtf8StringBuilder<Names::DefaultNameLength> QualifiedName;
		AppendQualifiedName(QualifiedName);

		UeClassOrStruct = UeStruct = NewObject<UVerseStruct>(UePackage, FName(UeName), RF_Public /* | RF_Transient*/);
		UeStruct->QualifiedName = MoveTemp(QualifiedName);
		AssociatedUEType.Set(Context, UeStruct);

		if (IsNativeBound())
		{
			UeStruct->VerseClassFlags |= VCLASS_NativeBound;
		}
	}
	else
	{
		// Create the UE class

		AddRedirect(ECoreRedirectFlags::Type_Class);

		UeClassOrStruct = UeClass = NewObject<UVerseClass>(UePackage, FName(UeName), RF_Public /* | RF_Transient*/);

		checkf(UeClass->GetDefaultObject(false) == nullptr, TEXT("Class `%s` instantiated twice!"), *UeClass->GetName());

		UeClass->Class.Set(Context, this);
		AssociatedUEType.Set(Context, UeClass);

		if (IsNativeBound())
		{
			UeClass->SolClassFlags |= VCLASS_NativeBound;
		}

		if (GetKind() == VClass::EKind::Interface)
		{
			UeClass->ClassFlags |= CLASS_Interface;
		}

		if (EnumHasAllFlags(Flags, EFlags::Concrete))
		{
			UeClass->SolClassFlags |= VCLASS_Concrete;
		}
		if (EnumHasAllFlags(Flags, EFlags::FinalSuper))
		{
			UeClass->SolClassFlags |= VCLASS_FinalSuper;
		}
		if (EnumHasAllFlags(Flags, EFlags::ExplicitlyCastable))
		{
			UeClass->SolClassFlags |= VCLASS_Castable;
		}

		// Also create UE classes for the superclass and for interfaces
		UClass* SuperUClass;
		uint32 FirstInterfaceIndex;
		if (NumInherited > 0 && Inherited[0]->GetKind() == VClass::EKind::Class)
		{
			SuperUClass = Inherited[0]->GetOrCreateUEType<UClass>(Context);
			FirstInterfaceIndex = 1;
		}
		else
		{
			SuperUClass = UObject::StaticClass();
			FirstInterfaceIndex = 0;
		}
		UeClass->SetSuperStruct(SuperUClass);
		UeClass->PropertyLink = SuperUClass->PropertyLink;

		uint32 NumDirectInterfaces = NumInherited - FirstInterfaceIndex;
		UeClass->Interfaces.Reserve(NumDirectInterfaces);
		for (uint32 Index = FirstInterfaceIndex; Index < NumInherited; ++Index)
		{
			VClass* SuperInterface = Inherited[Index].Get();
			V_DIE_UNLESS(SuperInterface->GetKind() == VClass::EKind::Interface);

			UClass* InheritedUClass = SuperInterface->GetOrCreateUEType<UClass>(Context);

			// Note: We always set PointerOffset to 0 here even though the interface might be native and have non-zero PointerOffset
			// This is because PointerOffset is not currently used anywhere with relevance to Verse generated code
			UeClass->Interfaces.Emplace(InheritedUClass, 0, false);
		}

		// Compute transitive closure of interface hierarchy
		// Each of the added interfaces already has a respective transitive closure so all we need is to merge
		for (uint32 Index = 0; Index < NumDirectInterfaces; ++Index)
		{
			uint32 NumCurrentInterfaces = UeClass->Interfaces.Num();
			for (const FImplementedInterface& SuperInterface : UeClass->Interfaces[Index].Class->Interfaces)
			{
				for (uint32 CompareIndex = 0; CompareIndex < NumCurrentInterfaces; ++CompareIndex)
				{
					if (UeClass->Interfaces[CompareIndex].Class == SuperInterface.Class)
					{
						goto AlreadyExists;
					}
				}
				// Note: We just copy PointerOffset from the super interface here which is technically wrong
				// But since it's unused this should cause no issues
				UeClass->Interfaces.Emplace(SuperInterface);
			AlreadyExists:;
			}
		}
	}

#if WITH_EDITOR
	UeClassOrStruct->SetMetaData(TEXT("IsBlueprintBase"), TEXT("false"));
#endif

	TArray<TPair<int32, FAttributeElement>> AttributeElements;
	AttributeElements.Reserve(Archetype->NumEntries);

	AttributeElements.Emplace(0, FAttributeElement(UeClassOrStruct));

	// Populate shape and class members
	{
		FField::FLinkedListBuilder PropertyListBuilder(&UeClassOrStruct->ChildProperties);
		auto ChildrenScope = MutableView(UeClassOrStruct->Children);
		UField::FLinkedListBuilder ChildrenBuilder(ToRawPtr(ChildrenScope));
		auto CreateProperty = [this, Context, Environment, UeClassOrStruct, &AttributeElements, &PropertyListBuilder](VArchetype::VEntry& Entry, int32 Index) {
			// Create the property
			bool bHasAttributes = AttributeIndices && AttributeIndices->GetValue(1 + Index + 0).AsInt32() < AttributeIndices->GetValue(1 + Index + 1).AsInt32();
			FUtf8StringView PropName = Verse::Names::RemoveQualifier(Entry.Name.Get()->AsStringView());
			FUtf8StringView CrcPropName = Entry.UseCRCName() ? Entry.Name.Get()->AsStringView() : PropName;
			FProperty* FieldProperty = Environment->CreateProperty(
				Context,
				Package.Get(),
				UeClassOrStruct,
				PropName,
				CrcPropName,
				&Entry.Type.Follow().StaticCast<VType>(),
				Entry.IsNative() || bHasAttributes,
				Entry.IsInstanced());

			// If needed update the property flags prior to finalizing the UClass
			if (!Entry.HasDefaultValueExpression())
			{
				// For the editor: This property has no default and therefore must be specified
				FieldProperty->PropertyFlags |= EPropertyFlags::CPF_RequiredParm;
			}

			if (bHasAttributes)
			{
				AttributeElements.Emplace(1 + Index, FAttributeElement(FieldProperty));
			}

			// Link the newly created property to the property list
			PropertyListBuilder.AppendNoTerminate(*FieldProperty);

			return FieldProperty;
		};
		auto CreateFunction = [this, Context, UeClass, &ChildrenBuilder](VArchetype::VEntry& Entry) {
			UFunction* Function = MaybeCreateUFunctionForCallee(Context, Entry.Value.Get());
			if (Function != nullptr)
			{
				ChildrenBuilder.AppendNoTerminate(*Function);
				UeClass->AddFunctionToFunctionMap(Function, Function->GetFName());
			}
			return Function;
		};
		CreateShapeForUStruct(Context, CreateProperty, CreateFunction);
	}

	// Finalize class/struct

	UeClassOrStruct->Bind();
	UeClassOrStruct->StaticLink(/*bRelinkExistingProperties =*/true);

	if (UeClass)
	{
		UeClass->ClassConfigName = UeClass->GetSuperClass()->ClassConfigName;
	}

	// Bind the class if native.  This will adjust the offsets for all the properties to point
	// to the actual location of the data in the native C++ class.
	if (IsNativeBound())
	{
		Environment->TryBindVniType(Package.Get(), UeClassOrStruct);
	}

	ValidateShape();

	if (Attributes)
	{
		TArray<FString> Errors;
		V_DIE_UNLESS(Attributes->GetArrayType() == Verse::EArrayType::VValue || Attributes->GetArrayType() == Verse::EArrayType::None);
		VValue* AttributeValues = Attributes->GetData<VValue>();
		for (TPair<int32, FAttributeElement>& Element : AttributeElements)
		{
			int32 Begin = AttributeIndices->GetValue(Element.Key + 0).AsInt32();
			int32 End = AttributeIndices->GetValue(Element.Key + 1).AsInt32();
			for (VValue AttributeValue : TArrayView<VValue>(AttributeValues + Begin, End - Begin))
			{
				Element.Value.Apply(Context, AttributeValue.Follow(), Errors);
			}
		}
		FStringBuilderBase ErrorMessages;
		for (const FString& Error : Errors)
		{
			ErrorMessages.Append(Error);
		}
		V_DIE_UNLESS_MSG(Errors.IsEmpty(), "%s", ErrorMessages.ToString());
	}

	if (UeClass)
	{
		// Collect all UObjects referenced by FProperties and assemble the GC token stream

		UeClass->CollectBytecodeAndPropertyReferencedObjectsRecursively();
		UeClass->AssembleReferenceTokenStream(/*bForce=*/true);

		// Setup the CDO

		UObject* CDO = UeClass->GetDefaultObject();
		V_DIE_UNLESS(CDO);

		// TODO(SOL-7928): Don't run default field initializers on CDOs. This is a hack for BPVM compatibility.
		// Serialized instances of Verse classes use these subobjects as their archetypes.
		{
			FRunningContext RunningContext = FRunningContextPromise{};

			FInstantiationScope InitCtx(CDO, RF_Public | RF_Transactional | RF_ArchetypeObject | RF_DefaultSubObject);
			VNativeConstructorWrapper& Wrapper = VNativeConstructorWrapper::New(RunningContext, *CDO);
			FOpResult InitResult = GetConstructor().InvokeWithSelf(RunningContext, VValue(Wrapper), {/*SkipSupers = */ GlobalTrue(), /*SkipBlocks = */ GlobalTrue()});
			V_DIE_UNLESS(InitResult.IsReturn());

			UVerseClass::RenameDefaultSubobjects(CDO);
		}
	}
	else
	{
		UeStruct->AssembleReferenceTokenStream(/*bForce=*/true);
		if (!UeStruct->ReferenceSchema.Get().IsEmpty())
		{
			EnumAddFlags(Flags, EFlags::NativeStructWithObjectReferences);
		}
	}

	return UeClassOrStruct;
}

FOpResult VClass::InitInstance(FAllocationContext Context, VShape& Shape, void* Data) const
{
	for (uint32 Index = 0; Index < Archetype->NumEntries; ++Index)
	{
		VArchetype::VEntry& Entry = Archetype->Entries[Index];
		if (const VUniqueString* FieldName = Entry.Name.Get())
		{
			// NOTE: (yiliang.siew) Methods which are already-bound (i.e. with `Self` initialized) are stored in the object,
			// while unbound methods/functions stay in the shape (since they don't change).
			// If the entry has a default value initializer for it, this is where we set it in the object that's being created.
			if (Entry.IsConstant() && !Entry.IsMethod())
			{
				FOpResult Result = VObject::SetField(Context, Shape, *FieldName, Data, Entry.Value.Follow());
				if (!Result.IsReturn())
				{
					return Result;
				}
			}
		}
	}
	return {FOpResult::Return};
}

bool VClass::SubsumesImpl(FAllocationContext Context, VValue Value)
{
	VClass* InputType = nullptr;
	if (VObject* Object = Value.DynamicCast<VObject>())
	{
		VCell* TypeCell = Object->GetEmergentType()->Type.Get();
		checkSlow(TypeCell->IsA<VClass>());
		InputType = static_cast<VClass*>(TypeCell);
	}
	else if (Value.IsUObject())
	{
		InputType = CastChecked<UVerseClass>(Value.AsUObject()->GetClass())->Class.Get();
	}
	else
	{
		return false;
	}

	if (InputType == this)
	{
		return true;
	}

	TArray<VClass*, TInlineAllocator<8>> ToCheck;
	auto PushInherited = [&ToCheck](VClass* Class) {
		for (uint32 I = 0; I < Class->NumInherited; ++I)
		{
			ToCheck.Push(Class->Inherited[I].Get());
		}
	};

	PushInherited(InputType);
	while (ToCheck.Num())
	{
		VClass* Class = ToCheck.Pop();
		if (Class == this)
		{
			return true;
		}
		PushInherited(Class);
	}

	return false;
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
