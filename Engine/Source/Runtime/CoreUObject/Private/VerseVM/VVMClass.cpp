// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMClass.h"
#include "Async/ExternalMutex.h"
#include "UObject/Class.h"
#include "UObject/CoreRedirects.h"
#include "UObject/GarbageCollectionSchema.h"
#include "UObject/Interface.h"
#include "UObject/ObjectInstancingGraph.h"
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
#include "VerseVM/VVMAccessor.h"
#include "VerseVM/VVMAttribute.h"
#include "VerseVM/VVMEngineEnvironment.h"
#include "VerseVM/VVMFunction.h"
#include "VerseVM/VVMGlobalTrivialEmergentTypePtr.h"
#include "VerseVM/VVMInstantiationContext.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMNativeFunction.h"
#include "VerseVM/VVMNativeStruct.h"
#include "VerseVM/VVMProcedure.h"
#include "VerseVM/VVMRef.h"
#include "VerseVM/VVMTypeInitOrValidate.h"
#include "VerseVM/VVMValuePrinting.h"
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

	UE::TExternalMutex<Private::VCellMutexParams> ExternalMutex(Mutex);
	UE::TUniqueLock Lock(ExternalMutex);
	Visitor.Visit(EmergentTypesCache, TEXT("EmergentTypesCache"));
}

void VClass::SerializeLayout(FAllocationContext Context, VClass*& This, FStructuredArchiveVisitor& Visitor)
{
	int32 NumInherited = 0;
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
	, NumInherited(InInherited.Num())
{
	checkSlow(!IsNativeBound() || IsNativeRepresentation());

	for (int32 Index = 0; Index < NumInherited; ++Index)
	{
		new (&Inherited[Index]) TWriteBarrier<VClass>(Context, InInherited[Index]);
	}

	// `InArchetype` is an immutable template, typically part of a module's top-level bytecode.
	// Clone it to fill out the parts that need to refer to this VClass or its superclass, which
	// generally do not exist yet during compilation when the template is produced.
	Archetype.Set(Context, VArchetype::NewUninitialized(Context, InArchetype.NumEntries));

	Archetype->Class.Set(Context, *this);

	VClass* SuperClass = nullptr;
	VValue NextArchetype = VValue();
	if (NumInherited > 0 && Inherited[0]->GetKind() == VClass::EKind::Class)
	{
		SuperClass = Inherited[0].Get();
		NextArchetype = *SuperClass->Archetype;
	}

	Archetype->NextArchetype.Set(Context, NextArchetype);

	// The class body, and methods defined within it, are bare `VProcedure`s with no `VScope` yet.
	// Give them access to the lexical scope of the class definition (currently just `(super:)`).
	// When they are eventually invoked, they will be further augmented with a `Self` value.
	VScope& ClassScope = VScope::New(Context, SuperClass);
	Constructor.Set(Context, VFunction::NewUnbound(Context, InConstructor, ClassScope));
	for (uint32 Index = 0; Index < InArchetype.NumEntries; ++Index)
	{
		VArchetype::VEntry& CurrentEntry = *new (&Archetype->Entries[Index]) VArchetype::VEntry(InArchetype.Entries[Index]);
		if (VProcedure* CurrentProcedure = CurrentEntry.Value.Get().DynamicCast<VProcedure>())
		{
			CurrentEntry.Value.Set(Context, VFunction::NewUnbound(Context, *CurrentProcedure, ClassScope));
		}
	}
}

VClass::VClass(FAllocationContext Context, int32 InNumInherited)
	: VNamedType(Context, &GlobalTrivialEmergentType.Get(Context), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, false)
	, NumInherited(InNumInherited)
{
	for (int32 Index = 0; Index < NumInherited; ++Index)
	{
		new (&Inherited[Index]) TWriteBarrier<VClass>{};
	}
}

VValueObject& VClass::NewVObject(FAllocationContext Context, VArchetype& InArchetype)
{
	V_DIE_IF(IsNativeRepresentation());

	VEmergentType& NewEmergentType = GetOrCreateEmergentTypeForVObject(Context, &VValueObject::StaticCppClassInfo, InArchetype);
	return NewVObjectOfEmergentType(Context, NewEmergentType);
}

VValueObject& VClass::NewVObjectOfEmergentType(FAllocationContext Context, VEmergentType& EmergentType)
{
	VValueObject& NewObject = VValueObject::NewUninitialized(Context, EmergentType);

	if (Kind == EKind::Struct)
	{
		NewObject.SetIsStruct();
	}

	return NewObject;
}

VNativeConstructorWrapper& VClass::NewNativeStruct(FAllocationContext Context)
{
	V_DIE_UNLESS(IsNativeStruct());

	VEmergentType& EmergentType = GetOrCreateEmergentTypeForNativeStruct(Context);
	VNativeStruct& NewObject = VNativeStruct::NewUninitialized(Context, EmergentType);

	return VNativeConstructorWrapper::New(Context, NewObject);
}

VNativeConstructorWrapper& VClass::NewUObject(FAllocationContext Context, VArchetype& InArchetype)
{
	V_DIE_IF(IsStruct());

	UClass* Class = GetUETypeChecked<UClass>();

	UObject* Outer = FInstantiationScope::Context.Outer;
	// TODO: Should this use FContentScope's GetInstantiationOuter before falling back to the transient package?
	if (!Outer)
	{
		Outer = GetTransientPackage();
	}

	UObject* Object = StaticAllocateObject(Class, Outer, NAME_None, FInstantiationScope::Context.Flags);

	// Do not initialize properties, instance subobjects (which shouldn't exist), or run blocks.
	// The caller (typically the Verse program itself) will do this work.
	// TODO: When/how should the properties of non-Verse base classes be initialized?
	EObjectInitializerOptions Options = EObjectInitializerOptions::None;
	FObjectInstancingGraph InstanceGraph(Object, EObjectInstancingGraphOptions::DisableInstancing);

	// However, do initialize CDO subobjects. This is for BPVM compatibility.
	if (EnumHasAnyFlags(FInstantiationScope::Context.Flags, RF_DefaultSubObject))
	{
		Options |= EObjectInitializerOptions::InitializeProperties;
		InstanceGraph.EnableSubobjectInstancing(true);

		// TODO: Do this for imported UClasses?
		if (UVerseClass* VerseClass = Cast<UVerseClass>(Class))
		{
			VShape* Shape = &VerseClass->Shape.Get(Context).StaticCast<VShape>();
			for (int32 Index = 0; Index < InArchetype.NumEntries; ++Index)
			{
				VShape::VEntry& Field = Shape->Fields[InArchetype.Entries[Index].Name];
				if (Field.IsProperty())
				{
					InstanceGraph.AddPropertyToSubobjectExclusionList(Field.UProperty);
				}
			}
		}
	}

	(*Class->ClassConstructor)(FObjectInitializer(Object, nullptr, Options, &InstanceGraph));

	return VNativeConstructorWrapper::New(Context, *Object);
}

void VClass::WalkArchetypeFields(
	FAllocationContext Context,
	VArchetype& InArchetype,
	VClass& InClass,
	VArchetype* InNextArchetype,
	int32& BaseIndex,
	TFunction<void(int32&)> WalkSuper,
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

	  The `InClass/InNextArchetype` param allows us to pass in a dynamically evaluated class which is what we are actually walking.
	   ie:
		 Type<public>:concrete_subtype(base_type) = sub_type1{}
		 MakeType():base_type = Type{}
		 ^-- this archetype will statically have a type of 'base_type' but dynamically will have any possible concrete subtype of `base_type`
			 that dynamic concrete subtype is what `InClass` will be in this situation when we go to walk archetypes
	 */
	for (int32 Index = 0; Index < InArchetype.NumEntries; ++Index)
	{
		FieldCallbackProc(InArchetype.Entries[Index], BaseIndex + Index);
	}
	BaseIndex += InArchetype.NumEntries;

	if (InNextArchetype)
	{
		auto WalkNextArchetype = [Context, InNextArchetype, FieldCallbackProc](int32& BaseIndex) {
			WalkArchetypeFields(
				Context,
				*InNextArchetype,
				InNextArchetype->Class.Get(Context).StaticCast<VClass>(),
				InNextArchetype->NextArchetype.Get(Context).DynamicCast<VArchetype>(),
				BaseIndex,
				{},
				FieldCallbackProc);
		};

		// If NextArchetype corresponds to a constructor function for a base class, finish constructing the current class first.
		VClass& NextArchetypeClass = InNextArchetype->Class.Get(Context).StaticCast<VClass>();
		bool bNextArchetypeForConstructor = InNextArchetype != &NextArchetypeClass.GetArchetype();
		bool bNextArchetypeForBase = &InClass != &NextArchetypeClass;
		if (bNextArchetypeForConstructor && bNextArchetypeForBase)
		{
			VArchetype& ClassArchetype = InClass.GetArchetype();
			WalkArchetypeFields(
				Context,
				ClassArchetype,
				InClass,
				ClassArchetype.NextArchetype.Get(Context).DynamicCast<VArchetype>(),
				BaseIndex,
				WalkNextArchetype,
				FieldCallbackProc);
		}
		else if (WalkSuper)
		{
			WalkSuper(BaseIndex);
		}
		else
		{
			WalkNextArchetype(BaseIndex);
		}
	}

	bool bIsClassArchetype = &InArchetype == &InClass.GetArchetype();
	if (bIsClassArchetype && InClass.NumInherited > 0)
	{
		int32 Index = InClass.Inherited[0]->GetKind() == VClass::EKind::Class;
		for (; Index < InClass.NumInherited; ++Index)
		{
			VArchetype& ClassArchetype = InClass.Inherited[Index]->GetArchetype();
			WalkArchetypeFields(
				Context,
				ClassArchetype,
				*InClass.Inherited[Index],
				ClassArchetype.NextArchetype.Get(Context).DynamicCast<VArchetype>(),
				BaseIndex,
				{},
				FieldCallbackProc);
		}
	}
}

VEmergentType& VClass::GetOrCreateEmergentTypeForVObject(FAllocationContext Context, VCppClassInfo* CppClassInfo, VArchetype& InArchetype)
{
	V_DIE_IF_MSG(IsNativeRepresentation(), "This code path for archetype instantiation should only be executed for non-native Verse objects!");

	VArchetype* NextArchetype = InArchetype.NextArchetype.IsUninitialized() ? Archetype.Get() : InArchetype.NextArchetype.Get(Context).DynamicCast<VArchetype>();

	// TODO: This in the future shouldn't even require a hash table lookup when we introduce inline caching for this.
	VShape::FieldsMap ShapeFields;
	ShapeFields.Reserve(InArchetype.NumEntries);
	int32 BaseIndex = 0;
	WalkArchetypeFields(Context, InArchetype, *this, NextArchetype, BaseIndex, {},
		[&ShapeFields, &Context](VArchetype::VEntry& Entry, int32) {
			// e.g. for `c := class { var X:int = 0 }`, `X`'s data is stored in the object, not the shape.
			if (!Entry.IsConstant())
			{
				ShapeFields.FindOrAdd({Context, *Entry.Name}, VShape::VEntry::Offset());
			}
			else if (Entry.Value.Get().IsCellOfType<VAccessor>())
			{
				// we want to generate the same code for archetype expressions regardless of whether a field is an accessor (for backwards compat, separate compilation, etc)
				// thus, we end up adding entries from accessors from archetype instantiation and need to overwrite them here when we find their original const entry
				ShapeFields.Add({Context, *Entry.Name}, VShape::VEntry::Constant(Context, Entry.Value.Get()));
			}
			else
			{
				ShapeFields.FindOrAdd({Context, *Entry.Name}, VShape::VEntry::Constant(Context, Entry.Value.Get()));
			}
		});

	TSet<VUniqueString*> ObjectFields;
	ObjectFields.Reserve(InArchetype.NumEntries);
	for (auto& Pair : ShapeFields)
	{
		if (Pair.Value.Type == EFieldType::Offset)
		{
			ObjectFields.FindOrAdd(Pair.Key.Get());
		}
	}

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

	UE::TExternalMutex<Private::VCellMutexParams> ExternalMutex(Mutex);
	UE::TUniqueLock Lock(ExternalMutex);

	// This new type will then be kept alive in the cache to re-vend if ever the exact same set of fields are used for
	// archetype instantiation of a different object.
	EmergentTypesCache.AddByHash(ArcheTypeHash, {Context, ObjectFieldNames}, {Context, *NewEmergentType});

	return *NewEmergentType;
}

VEmergentType& VClass::GetOrCreateEmergentTypeForNativeStruct(FAllocationContext Context)
{
	V_DIE_UNLESS(IsNativeStruct());

	// Note: We can look up the emergent type without locking our Mutex since this thread is the only one mutating the hash table
	const uint32 SingleHash = 0; // For native structs, we only ever store one emergent type, regardless of archetype
	if (TWriteBarrier<VEmergentType>* ExistingEmergentType = EmergentTypesCache.FindByHash(SingleHash, TWriteBarrier<VUniqueStringSet>{}))
	{
		return *ExistingEmergentType->Get();
	}

	// Lying about having an FRunningContext here is okay, because GetOrCreateNativeType only re-enters
	// the interpreter for non-native class types (to construct their CDO) but this is a struct type.
	UStruct* Struct = GetOrCreateNativeType(FRunningContextPromise{});
	V_DIE_UNLESS(Struct->GetMinAlignment() <= VObject::DataAlignment);

	VShape* Shape = nullptr;
	if (UVerseStruct* VerseStruct = Cast<UVerseStruct>(Struct))
	{
		Shape = &VerseStruct->Shape.Get(Context).StaticCast<VShape>();
	}

	VEmergentType* NewEmergentType = VEmergentType::New(Context, Shape, this, &VNativeStruct::StaticCppClassInfo);

	UE::TExternalMutex<Private::VCellMutexParams> ExternalMutex(Mutex);
	UE::TUniqueLock Lock(ExternalMutex);

	// Keep alive in cache for future requests
	EmergentTypesCache.AddByHash(SingleHash, {Context, nullptr}, {Context, NewEmergentType});

	return *NewEmergentType;
}

VShape* VClass::CreateShapeForUStruct(
	Verse::FAllocationContext Context,
	TFunction<FProperty*(VArchetype::VEntry&, int32, bool)>&& CreateProperty,
	TFunction<UFunction*(VArchetype::VEntry&)>&& CreateFunction)
{
	UStruct* Struct = GetUETypeChecked<UStruct>();

	VShape* SuperShape = nullptr;
	if (UVerseClass* SuperClass = Cast<UVerseClass>(Struct->GetSuperStruct()))
	{
		SuperShape = &SuperClass->Shape.Get(Context).StaticCast<VShape>();
	}

	VShape::FieldsMap ShapeFields;
	ShapeFields.Reserve(Archetype->NumEntries);
	int32 BaseIndex = 0;
	WalkArchetypeFields(Context, *Archetype.Get(), *this, Archetype->NextArchetype.Get(Context).DynamicCast<VArchetype>(), BaseIndex, {},
		[this, Context, &CreateProperty, &CreateFunction, SuperShape, &ShapeFields](VArchetype::VEntry& Entry, int32 Index) {
			if (ShapeFields.Contains({Context, *Entry.Name}))
			{
				return;
			}

			// UObjects store data fields as properties in the object, and methods in the function map.
			if (Entry.IsMethod())
			{
				CreateFunction(Entry);
				ShapeFields.Add({Context, *Entry.Name}, VShape::VEntry::Constant(Context, Entry.Value.Get()));
			}
			else if (Entry.Value.Get().IsCellOfType<VAccessor>())
			{
				ShapeFields.Add({Context, *Entry.Name}, VShape::VEntry::Constant(Context, Entry.Value.Get()));
			}
			else
			{
				if (const VShape::VEntry* SuperEntry = SuperShape ? SuperShape->GetField(*Entry.Name) : nullptr)
				{
					// If the super shape has it, recycle the same property
					V_DIE_UNLESS(SuperEntry->IsProperty());
					ShapeFields.Add({Context, *Entry.Name}, *SuperEntry);
				}
				else
				{
					bool bHasAttributes = AttributeIndices
									   && 1 + Index + 1 < AttributeIndices->Num()
									   && AttributeIndices->GetValue(1 + Index + 0).AsInt32() < AttributeIndices->GetValue(1 + Index + 1).AsInt32();
					FProperty* FieldProperty = CreateProperty(Entry, Index, bHasAttributes);
					V_DIE_UNLESS(FieldProperty != nullptr);
					if (Entry.IsNative() || bHasAttributes)
					{
						VValue FieldType = Entry.Type.Follow();
						V_DIE_IF(FieldType.IsUninitialized() || FieldType.IsPlaceholder());
						if (FieldType.IsCellOfType<VPointerType>())
						{
							ShapeFields.Add({Context, *Entry.Name}, VShape::VEntry::PropertyVar(FieldProperty));
						}
						else
						{
							ShapeFields.Add({Context, *Entry.Name}, VShape::VEntry::Property(FieldProperty));
						}
					}
					else
					{
						V_DIE_UNLESS(FieldProperty->IsA<FVRestValueProperty>());
						ShapeFields.Add({Context, *Entry.Name}, VShape::VEntry::VerseProperty(FieldProperty));
					}
				}
			}
		});

	return VShape::New(Context, MoveTemp(ShapeFields));
}

VShape* VClass::CreateShapeForExistingUStruct(FAllocationContext Context)
{
	UStruct* Struct = GetUETypeChecked<UStruct>();

	auto CreateProperty = [this, Struct](VArchetype::VEntry& Entry, int32, bool) {
		FString Name = Entry.Name.Get()->AsString();
		FStringView PropName = Verse::Names::RemoveQualifier(Name);
		FStringView CrcPropName = Entry.UseCRCName() ? Name : PropName;
		FName UePropName = Verse::Names::VersePropToUEFName(PropName, CrcPropName);
		FProperty* FieldProperty = Struct->FindPropertyByName(UePropName);
		check(FieldProperty); // should have been verified at script compile time
		return FieldProperty;
	};
	auto CreateFunction = [](VArchetype::VEntry&) {
		return nullptr;
	};
	return CreateShapeForUStruct(Context, CreateProperty, CreateFunction);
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

void VClass::CommonPrepare(FAllocationContext Context, FInitOrValidateUStruct& InitOrValidate, UStruct* Type)
{
	// -----------------------------------------------------------------------------------------------------
	// Keep the following code in sync with FSolClassGenerator::Prepare for structs, classes, and interfaces

#if WITH_EDITOR
	InitOrValidate.SetMetaData(true, TEXT("IsBlueprintBase"), TEXT("false"));
#endif
}

void VClass::Prepare(FAllocationContext Context, FInitOrValidateUVerseStruct& InitOrValidate, UVerseStruct* Type)
{
	// -----------------------------------------------------------------------------------------------------
	// Keep the following code in sync with FSolClassGenerator::Prepare for structs, classes, and interfaces

	CommonPrepare(Context, InitOrValidate, Type);

	if (IsNativeBound() && InitOrValidate.IsInitializing())
	{
		Type->SetNativeBound();
	}

	TUtf8StringBuilder<Names::DefaultNameLength> QualifiedName;
	AppendQualifiedName(QualifiedName);

	InitOrValidate.SetValue(Type->Guid, FGuid(FCrc::Strihash_DEPRECATED(*Type->GetName()), GetTypeHash(Type->GetPackage()->GetName()), 0, 0), TEXT("Guid"));
	//??? InitOrValidate.ForceValue(VerseStruct->ConstructorEffects, MakeEffectSet(SemanticType->_ConstructorEffects));
	InitOrValidate.SetValue(Type->QualifiedName, QualifiedName.ToString(), TEXT("QualifiedName")); // TODO - Enable move temp???
}

void VClass::Prepare(FRunningContext Context, FInitOrValidateUVerseClass& InitOrValidate, UVerseClass* Type)
{
	// -----------------------------------------------------------------------------------------------------
	// Keep the following code in sync with FSolClassGenerator::Prepare for structs, classes, and interfaces

	CommonPrepare(Context, InitOrValidate, Type);

	if (IsNativeBound() && InitOrValidate.IsInitializing())
	{
		Type->SetNativeBound();
	}

	checkf(Type->GetDefaultObject(false) == nullptr || InitOrValidate.IsValidating(), TEXT("Class `%s` instantiated twice!"), *Type->GetName());

	// Preserve Verse identity of this class or module
	// InitOrValidate.SetValue(VerseClass->PackageRelativeVersePath, GetPackageRelativeVersePathFromDefinition(AstNode), TEXT("PackageRelativeVersePath"));

	InitOrValidate.SetValue(Type->ClassWithin, UObject::StaticClass(), TEXT("ClassWithin"));
	InitOrValidate.SetClassFlags(CLASS_EditInlineNew, true, TEXT("EditInlineNew"));
	InitOrValidate.SetClassFlags(CLASS_HasInstancedReference, true, TEXT("HasInstancedReference"));
	InitOrValidate.SetClassFlagsNoValidate(CLASS_CompiledFromBlueprint, true);

	InitOrValidate.SetClassFlags(CLASS_Interface, GetKind() == VClass::EKind::Interface, TEXT("Interface"));
	InitOrValidate.ForceVerseClassFlags(VCLASS_Concrete, EnumHasAllFlags(Flags, EFlags::Concrete));
	InitOrValidate.ForceVerseClassFlags(VCLASS_Castable, EnumHasAllFlags(Flags, EFlags::ExplicitlyCastable));
	InitOrValidate.ForceVerseClassFlags(VCLASS_FinalSuper, EnumHasAllFlags(Flags, EFlags::FinalSuper));
	InitOrValidate.ForceVerseClassFlags(VCLASS_Parametric, EnumHasAllFlags(Flags, EFlags::Parametric));
	InitOrValidate.ForceVerseClassFlags(VCLASS_UniversallyAccessible, EnumHasAllFlags(Flags, EFlags::UniversallyAccessible));
	InitOrValidate.ForceVerseClassFlags(VCLASS_EpicInternal, EnumHasAllFlags(Flags, EFlags::EpicInternal));
	InitOrValidate.ForceVerseClassFlags(VCLASS_VNIEpicInternal, EnumHasAllFlags(Flags, EFlags::VNIEpicInternal));
	if (GetKind() == VClass::EKind::Class)
	{
		// const bool bIsConstructorEpicInternal = GetConstructorAccessibilityScope(*SemanticType->_Definition).IsEpicInternal();
		// InitOrValidate.ForceVerseClassFlags(VCLASS_EpicInternalConstructor, bIsConstructorEpicInternal || !bIsPublicScope);
		// InitOrValidate.ForceValue(VerseClass->ConstructorEffects, MakeEffectSet(SemanticType->_ConstructorEffects));

#if WITH_EDITOR
		// const FString UnmangledClassName = FULangConversionUtils::ULangStrToFString(SemanticType->GetParametricTypeScope().GetScopeName().AsString());
		// InitOrValidate.SetMetaData(true, TEXT("DisplayName"), *UnmangledClassName);

		//// Splitting the development status from the engine as it is not as clean as expected. We seem to be using Experimental classes in UEFN.
		// const UValkyrieMetaData* ValkrieMetaData = GetDefault<UValkyrieMetaData>();
		// InitOrValidate.SetMetaData(Definition->IsExperimental(), ValkrieMetaData->DevelopmentStatusKey, *ValkrieMetaData->DevelopmentStatusValue_Experimental);
		// InitOrValidate.SetMetaData(Definition->IsDeprecated(), ValkrieMetaData->DeprecationStatusKey, *ValkrieMetaData->DeprecationStatusValue_Deprecated);
#endif

		// if constexpr (FQuery::bIsClass || FQuery::bIsModule)
		//{
		//	FName PackageVersePath = NAME_None;
		//	if (const uLang::CAstPackage* Package = SemanticType->GetPackage())
		//	{
		//		// We mangle the FName so that it remains case sensitive
		//		FString FPath = FULangConversionUtils::ULangStrToFString(Package->_VersePath);
		//		PackageVersePath = FName(Verse::Names::Private::MangleCasedName(FPath, FPath));
		//	}
		//	InitOrValidate.SetValue(VerseClass->MangledPackageVersePath, PackageVersePath, TEXT("MangledPackageVersePath"));
		// }
	}

	// Also create UE classes for the superclass and for interfaces
	UClass* SuperUClass;
	int32 FirstInterfaceIndex;
	if (NumInherited > 0 && Inherited[0]->GetKind() == VClass::EKind::Class)
	{
		SuperUClass = CastChecked<UClass>(Inherited[0]->GetOrCreateNativeType(Context));
		FirstInterfaceIndex = 1;
	}
	else
	{
		SuperUClass = GetKind() == VClass::EKind::Interface ? UInterface::StaticClass() : UObject::StaticClass();
		FirstInterfaceIndex = 0;
	}
	InitOrValidate.SetSuperStruct(SuperUClass);
	InitOrValidate.SetValue(Type->ClassConfigName, SuperUClass->ClassConfigName, TEXT("ClassConfigName"));

	int32 NumDirectInterfaces = NumInherited - FirstInterfaceIndex;
	Type->Interfaces.Reserve(NumDirectInterfaces);
	for (int32 Index = FirstInterfaceIndex; Index < NumInherited; ++Index)
	{
		VClass* SuperInterface = Inherited[Index].Get();
		V_DIE_UNLESS(SuperInterface->GetKind() == VClass::EKind::Interface);
		UClass* InheritedUClass = CastChecked<UClass>(SuperInterface->GetOrCreateNativeType(Context));
		InitOrValidate.AddInterface(InheritedUClass, Verse::EAddInterfaceType::Direct);
	}

	// Compute transitive closure of interface hierarchy
	// Each of the added interfaces already has a respective transitive closure so all we need is to merge
	for (uint32 Index = 0; Index < NumDirectInterfaces; ++Index)
	{
		uint32 NumCurrentInterfaces = Type->Interfaces.Num();
		for (const FImplementedInterface& SuperInterface : Type->Interfaces[Index].Class->Interfaces)
		{
			InitOrValidate.AddInterface(SuperInterface.Class, Verse::EAddInterfaceType::Indirect);
		}
	}
	InitOrValidate.ValidateInterfaces();
}

UStruct* VClass::GetOrCreateNativeType(FRunningContext Context, bool bRequireConcreteEffectToken)
{
	if (NativeType)
	{
		return GetUETypeChecked<UStruct>();
	}

	UPackage* UEPackage = Package->GetOrCreateUPackage(Context);

	EVersePackageType PackageType;
	Names::GetUPackagePath(Package->GetName().AsStringView(), &PackageType);
	UTF8CHAR Separator = PackageType == EVersePackageType::VNI ? UTF8CHAR('_') : UTF8CHAR('-');

	TUtf8StringBuilder<Names::DefaultNameLength> UEName;
	AppendMangledName(UEName, Separator);

	UStruct* Struct = nullptr;
	UVerseStruct* VerseStruct = nullptr;
	UVerseClass* VerseClass = nullptr;
	if (IsStruct())
	{
		Struct = VerseStruct = NewObject<UVerseStruct>(UEPackage, FName(UEName), RF_Public);
	}
	else
	{
		Struct = VerseClass = NewObject<UVerseClass>(UEPackage, FName(UEName), RF_Public);
	}
	NativeType.Set(Context, Struct);

	// Construct non-native classes here, as they do not depend on other classes being linked.
	// (Their superclass must also be non-native and thus can also be linked on-demand here.)
	//
	// Native classes will be constructed by the module top-level, where they can use leniency
	// to wait for their super and field types to be linked first.
	if (!IsNativeRepresentation())
	{
		VShape* Shape = BindNativeClass(Context, false);
		if (IsStruct())
		{
			VerseStruct->SetShape(Context, Shape);
		}
		else
		{
			VerseClass->SetShape(Context, Shape);
			ConstructNativeDefaultObject(Context, bRequireConcreteEffectToken);
		}
	}

	return Struct;
}

void VClass::DeclareNativeClass(FAllocationContext Context)
{
	EVersePackageType PackageType;
	Names::GetUPackagePath(Package->GetName().AsStringView(), &PackageType);
	UTF8CHAR Separator = PackageType == EVersePackageType::VNI ? UTF8CHAR('_') : UTF8CHAR('-');

	TUtf8StringBuilder<Names::DefaultNameLength> UEName;
	AppendMangledName(UEName, Separator);

	Package->DeclareNativeClass(Context, FName(UEName), *this);

	if (IsStruct())
	{
		AddRedirect(ECoreRedirectFlags::Type_Struct);
	}
	else
	{
		AddRedirect(ECoreRedirectFlags::Type_Class);
	}
}

VShape* VClass::BindNativeClass(FRunningContext Context, bool bImported)
{
	IEngineEnvironment* Environment = VerseVM::GetEngineEnvironment();
	check(Environment);

	UStruct* NativeStruct = GetUETypeChecked<UStruct>();
	UVerseStruct* VerseStruct = Cast<UVerseStruct>(NativeStruct);
	UVerseClass* VerseClass = Cast<UVerseClass>(NativeStruct);
	if (IsStruct())
	{
		if (bImported)
		{
			if (VerseStruct == nullptr)
			{
				// We don't currently validate imported non-Verse types.
				CastChecked<UScriptStruct>(NativeStruct);
				return nullptr;
			}

			check(VerseStruct->IsUHTNative());
			Package->GetOrCreateUPackage(Context);
		}

		AddRedirect(ECoreRedirectFlags::Type_Struct);

		VerseStruct->Class.Set(Context, this);

		Private::FVerseVMInitOrValidate<UVerseStruct> InitOrValidate(VerseStruct);
		Prepare(Context, InitOrValidate, VerseStruct);
	}
	else
	{
		if (bImported)
		{
			if (VerseClass == nullptr)
			{
				// We don't currently validate imported non-Verse types.
				CastChecked<UClass>(NativeStruct);
				return nullptr;
			}

			check(VerseClass->IsUHTNative());
			Package->GetOrCreateUPackage(Context);
		}

		AddRedirect(ECoreRedirectFlags::Type_Class);

		VerseClass->Class.Set(Context, this);

		Private::FVerseVMInitOrValidate<UVerseClass> InitOrValidate(VerseClass);
		Prepare(Context, InitOrValidate, VerseClass);
	}

	TArray<TPair<int32, FAttributeElement>> AttributeElements;
	AttributeElements.Reserve(Archetype->NumEntries);

	AttributeElements.Emplace(0, FAttributeElement(NativeStruct));

	// Populate shape and class members
	VShape* Shape = nullptr;
	{
		FField::FLinkedListBuilder PropertyListBuilder(&NativeStruct->ChildProperties);
		auto CreateProperty = [this, Context, bImported, Environment, NativeStruct, &AttributeElements, &PropertyListBuilder](VArchetype::VEntry& Entry, int32 Index, bool bHasAttributes) {
			FUtf8StringView PropName = Verse::Names::RemoveQualifier(Entry.Name.Get()->AsStringView());
			FUtf8StringView CrcPropName = Entry.UseCRCName() ? Entry.Name.Get()->AsStringView() : PropName;

			FProperty* FieldProperty = nullptr;
			if (!bImported)
			{
				FieldProperty = Environment->CreateProperty(
					Context,
					Package->GetUPackage(),
					NativeStruct,
					PropName,
					CrcPropName,
					Entry.Type.Follow(),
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
			}
			else
			{
				FString PropNameString(PropName);
				FString CrcPropNameString(CrcPropName);
				FName UEVerseName = Verse::Names::VersePropToUEFName(PropNameString, CrcPropNameString);
				FieldProperty = NativeStruct->FindPropertyByName(UEVerseName);
				if (FieldProperty != nullptr)
				{
					VType* PropertyType = Entry.Type.Follow().DynamicCast<VType>();
					if (!VerseVM::GetEngineEnvironment()->ValidateProperty(Context, FName(*PropNameString), PropertyType, FieldProperty, Entry.IsInstanced()))
					{
						V_DIE("The imported type: `%s` does not have the required property type for the property `%s`", *GetBaseName().AsString(), *PropNameString);
					}
				}
				else
				{
					V_DIE("The imported type: `%s` does not contain the required property `%s`", *GetBaseName().AsString(), *PropNameString);
				}
			}
			return FieldProperty;
		};

		UField::FLinkedListBuilder ChildrenBuilder(ToRawPtr(MutableView(NativeStruct->Children)));
		auto CreateFunction = [this, Context, VerseClass, &ChildrenBuilder](VArchetype::VEntry& Entry) {
			UFunction* Function = MaybeCreateUFunctionForCallee(Context, Entry.Value.Get());
			if (Function != nullptr)
			{
				ChildrenBuilder.AppendNoTerminate(*Function);
				VerseClass->AddFunctionToFunctionMap(Function, Function->GetFName());

				FName DisplayName(Names::RemoveQualifier(Entry.Name->AsStringView()));
				VerseClass->DisplayNameToUENameFunctionMap.Add(DisplayName, Function->GetFName());
			}
			return Function;
		};

		Shape = CreateShapeForUStruct(Context, CreateProperty, CreateFunction);

		if (bImported && !IsStruct())
		{
			TUtf8StringBuilder<Names::DefaultNameLength> ScopeName;
			AppendScopeName(ScopeName);
			VerseClass->BindVerseCallableFunctions(Package.Get(), ScopeName);
		}
	}
	if (bImported)
	{
		return Shape;
	}

	// UVerseClass and UVerseStruct also do native binding in Link.
	NativeStruct->Bind();
	NativeStruct->StaticLink(/*bRelinkExistingProperties =*/true);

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

	if (IsStruct())
	{
		VerseStruct->AssembleReferenceTokenStream(/*bForce=*/true);
		if (!VerseStruct->ReferenceSchema.Get().IsEmpty())
		{
			EnumAddFlags(Flags, EFlags::NativeStructWithObjectReferences);
		}
	}
	else
	{
		// Collect all UObjects referenced by FProperties and assemble the GC token stream

		VerseClass->CollectBytecodeAndPropertyReferencedObjectsRecursively();
		VerseClass->AssembleReferenceTokenStream(/*bForce=*/true);
	}

	return Shape;
}

namespace
{
TGlobalHeapPtr<VNativeFunction> MarkSuperFieldsCreatedFunction;
}

void VClass::ConstructNativeDefaultObject(FRunningContext Context, bool bRequireConcreteEffectToken)
{
	V_DIE_IF(IsStruct());

	UVerseClass* VerseClass = GetUETypeChecked<UVerseClass>();

	// TODO: Suppress field initializers for overridden fields.
	// These would be relatively harmless, but they currently interfere with the CVar Verse.ForceCompileFramework,
	// because the extra objects get GCed and mark the containing package as incomplete.
	UObject* CDO = VerseClass->GetDefaultObject();
	V_DIE_UNLESS(CDO);

	if (!MarkSuperFieldsCreatedFunction)
	{
		VNativeFunction& Function = VNativeFunction::New(Context, 1, MarkSuperFieldsCreated, VUniqueString::New(Context, "InitSuper"), VValue());
		MarkSuperFieldsCreatedFunction.Set(Context, &Function);
	}

	VNativeConstructorWrapper& Self = VNativeConstructorWrapper::New(Context, *CDO);
	VFunction::Args Arguments{/*CreateFieldToken = */ VValue::EffectDoneMarker(), /*SkipBlocks = */ GlobalTrue(), /*InitSuper = */ *MarkSuperFieldsCreatedFunction};
	FOpResult Result = Constructor->InvokeWithSelf(Context, Self, MoveTemp(Arguments), nullptr, nullptr, bRequireConcreteEffectToken);
	V_DIE_UNLESS(Result.IsReturn());
}

FOpResult VClass::MarkSuperFieldsCreated(FRunningContext Context, VValue Self, TArrayView<VValue> Arguments)
{
	checkSlow(Arguments.Num() == 1);
	V_REQUIRE_CONCRETE(Arguments[0]);
	VNativeConstructorWrapper& Wrapper = Self.StaticCast<VNativeConstructorWrapper>();
	UObject* Object = Wrapper.WrappedObject().AsUObject();
	if (UVerseClass* SuperVerseClass = Cast<UVerseClass>(Object->GetClass()->GetSuperClass()))
	{
		VEmergentType* EmergentType = Wrapper.GetEmergentType();
		for (auto It = SuperVerseClass->Shape.Get(Context).StaticCast<VShape>().CreateFieldsIterator(); It; ++It)
		{
			if (It.Value().IsProperty() || It.Value().IsAccessor())
			{
				int32 FieldIndex = It.GetId().AsInteger();
				if (!EmergentType->IsFieldCreated(FieldIndex))
				{
					EmergentType = EmergentType->MarkFieldAsCreated(Context, FieldIndex);
				}
			}
		}
		Wrapper.SetEmergentType(Context, EmergentType);
	}
	V_RETURN(Arguments[0]);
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
