// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessUObjectBindingsInternal.h"
#include "NessPropertyBindingFactories.h"
#include "NessRoundtripTest.h"
#include "NessUObjectRuntime.h"
#include "Logging/StructuredLog.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////////////////////

using FReverseDependencies = TMap<FBindId, TSet<FBindId>>;

struct FStructSupport
{
	void					ClassifyBoundStruct(FBindId Id, const UStruct* Struct, const TSet<FBindId>& Dependencies, FReverseDependencies* ReverseDependencies);
	void					ComputeUnsupportedStructs(const FReverseDependencies& ReverseDependencies);

	bool					IsUnsupported(FBindId Id) const		{ return UnsupportedStructs.Contains(Id); }
	const TSet<FBindId>*	FindUnsupported(FBindId Id) const	{ return UnsupportedStructs.Find(Id); }

private:
	bool					IsSupportedStruct(const UStruct* Struct) const;
	void					ComputeUnsupportedStruct(FBindId Id, const TSet<FBindId>& DirectDependencies);

	// Struct bind id -> set of unsupported struct bind ids it transitively contains.
	TMap<FBindId, TSet<FBindId>>	UnsupportedStructs;
};

////////////////////////////////////////////////////////////////////////////////////////////////

FGlobals::FGlobals()
: Enums(FDebugIds(Names))
, Schemas(FDebugIds(Names))
, Metadatas(FDebugIds(Names))
, Customs(FDebugIds(Names))
, Scopes(Names)
, EnumIds(Scopes, Names)
, Structs(Scopes, Names)
, Properties(Scopes, Names)
, Typenames(Names)
, Members(Names)
, VersePrimitiveIds(Scopes, Names)
, Debug(Names)
, Factories(MakeUnique<FPropertyBindingFactories>())
, StructSupport(MakeUnique<FStructSupport>())
{}

FGlobals::~FGlobals() = default;

FGlobals GUE;

////////////////////////////////////////////////////////////////////////////////////////////////

static FScopeId IndexScope(const UObject* Object)
{
	// This wouldn't be needed in an intrusive or cached solution
	TArray<FFlatScopeId, TInlineAllocator<64>> ReversedOuters;
	for (const UObject* Outer = Object; Outer; Outer = Outer->GetOuter())
	{
		ReversedOuters.Add(GUE.Names.NameScope(Outer->GetFName()));
	}
	return GUE.Names.NestReversedScopes(ReversedOuters);
}

FType IndexType(const UField* Field)
{
	return { IndexScope(Field->GetOuter()), GUE.Names.MakeTypename(Field->GetFName()) };
}

FType IndexMetaType(const UField* Field)
{
	return { IndexScope(Field), GUE.Names.MakeTypename("Meta") };
}

FType IndexStructDefaultInstance(const UStruct* Struct)
{
	return { IndexScope(Struct), GUE.Names.MakeTypename("Default") };
}

static EMemberPresence GetOccupancy(const UStruct* Struct)
{
	if (Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct))
	{
		EStructFlags Flags = static_cast<const UScriptStruct*>(Struct)->StructFlags;
		return (Flags & (STRUCT_Immutable | STRUCT_Atomic)) ? EMemberPresence::RequireAll : EMemberPresence::AllowSparse;
	}
	return EMemberPresence::AllowSparse;
}

//todo: improved solution to determine native
bool IsTypeNative(FType Type)
{
	FScopeId Scope = Type.Scope;
	if (Scope != NoId)
	{
		while (!Scope.IsFlat())
		{
			Scope = GUE.Names.Resolve(Scope.AsNested()).Outer;
		}
		FSensitiveName Name = GUE.Names.ResolveName(Scope.AsFlat().Name);
		if (!Name.ToName().GetPlainNameString().StartsWith("/Script"))
		{
			return false;
		}
	}
	if (Type.Name.IsParametric())
	{
		FParametricTypeView View = GUE.Names.Resolve(Type.Name.AsParametric());
		for (FType ParamType : View.GetParameters())
		{
			if (!IsTypeNative(ParamType))
			{
				return false;
			}
		}
	}
	return true;
}

bool IsStaticArrayType(FType Type)
{
	if (Type.Name.IsParametric())
	{
		FParametricTypeView View = GUE.Names.Resolve(Type.Name.AsParametric());
		return View.Name && View.Name.Get() == GUE.Typenames.StaticArray;
	}
	return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////

static EPropertyFlags GDontBind;

static const UStruct* FindNearestStructToBind(const UStruct* Struct);

bool ShouldBind(const FProperty* Property)
{
	if (Property->PropertyFlags & GDontBind)
	{
		return false;
	}

	// Direct members of structs with no serializable state can safely be excluded from the schema
	// as an optimization. For TPS compliance such an exclusion is not applicable for container properties.
	if (HasAny<CASTCLASS_FStructProperty>(Property->GetCastFlags()))
	{
		return !!FindNearestStructToBind(static_cast<const FStructProperty*>(Property)->Struct);
	}

	return true;
}

// Helper to enable serializing empty UObject and UScriptStructs as their super class.
//
// E.g. FVector_NetQuantize10 is a pure runtime abstraction serialized as FVector.
//		FAttenuationSubmixSendSettings is just a FSoundSubmixSendInfoBase but has a different
//		default constructor that matters in sparse delta serialization.
//		UObjects are never instantiated during serialization so can be safely simplified.
//
// This heuristic might need more tuning
static bool ShouldBindAsSelf(const UStruct* Struct)
{
	for (const FField* Field = Struct->ChildProperties; Field; Field = Field->Next)
	{
		checkSlow(Field->IsA<FProperty>());
		if (ShouldBind(static_cast<const FProperty*>(Field)))
		{
			return true;
		}
	}

	if (const UScriptStruct* ScriptStruct = Cast<const UScriptStruct>(Struct))
	{
		if (ScriptStruct->StructFlags & STRUCT_SerializeNative)
		{
			return true;
		}
		if (!(ScriptStruct->StructFlags & STRUCT_ZeroConstructor))
		{
			return true;
		}
	}

	// Todo: Optimize this and replace with a UHT-generated CLASS_HasSerializer (similar to STRUCT_SerializeNative)
	// or with some ness specific mechanism. Needs to catch classes where the custom binding may not exist yet.
	return GUE.Customs.FindStruct(GUE.Names.IndexBindId(IndexType(Struct))) != nullptr;
}

static const UStruct* FindNearestStructToBind(const UStruct* Struct)
{
	for (const UStruct* It = Struct; It; It = It->GetInheritanceSuper())
	{
		if (ShouldBindAsSelf(It))
		{
			return It;
		}
	}
	return nullptr;
}

const UScriptStruct* GetEffectiveStruct(const UScriptStruct* InStruct)
{
	const UStruct* Found = FindNearestStructToBind(InStruct);
	return static_cast<const UScriptStruct*>(Found ? Found : InStruct);
}

const UClass* FindEffectiveClass(const UClass* InClass)
{
	// Duplicate the ShouldBindStructSchema class filter that is currently not part of the inner ShouldBindAsSelf heuristic
	if (InClass && !InClass->HasAnyClassFlags(CLASS_NewerVersionExists))
	{
		return static_cast<const UClass*>(FindNearestStructToBind(InClass));
	}
	return nullptr;
}

static const UStruct* GetSuperToBind(const UStruct* Struct)
{
	return FindNearestStructToBind(Struct->GetInheritanceSuper());
}

// Should this UStruct have a struct schema?
// This heuristic might need more tuning
static bool ShouldBindStructSchema(const UStruct* Struct)
{
	if (Struct->HasAnyCastFlags(CASTCLASS_UFunction))
	{
		// Never bind native functions
		if (static_cast<const UFunction*>(Struct)->FunctionFlags & FUNC_Native)
		{
			return false;
		}
		if (Struct->GetPackage()->HasAnyPackageFlags(PKG_CompiledIn))
		{
			return false;
		}

		const UClass* OuterClass = Struct->GetTypedOuter<UClass>();
		check(OuterClass);

		// Always bind all data defined functions based on their outer class
		return ShouldBindStructSchema(OuterClass);
	}
	if (Struct->HasAnyCastFlags(CASTCLASS_UClass))
	{
		const UClass* Class = static_cast<const UClass*>(Struct);
		// Never bind REINST_/TRASHCLASS_ classes retired by blueprint recompilation
		if (Class->HasAnyClassFlags(CLASS_NewerVersionExists))
		{
			return false;
		}
		// Never bind empty native classes
		if (Class->HasAnyClassFlags(CLASS_Native))
		{
			return ShouldBindAsSelf(Struct);
		}
		// Always bind all data defined classes
		return true;
	}
	// Always bind all UScriptStructs, including empty ones.
	// Unlike classes, they may be referenced, saved and used in numerous ways like in
	// typed containers or in custom bound dynamic struct members, see e.g. FInstancedStructBinding
	check(Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct));

	// todo: find out if we need to support > 16 alignment (currently struct defaults are aligned to 16)
	// see /Script/TedsQueryStack.ScratchArrayTestOverAligned
	const UScriptStruct::ICppStructOps* Ops = static_cast<const UScriptStruct*>(Struct)->GetCppStructOps();
	if (Ops && Ops->GetAlignment() > 16)
	{
		UE_LOGFMT(LogNessUObject, Warning, " {Struct} not bound (alignment {Align} > {MaxAlign})", Struct->GetPathName(), Ops->GetAlignment(), 16);
		return false;
	}

	return true;
}

bool FStructSupport::IsSupportedStruct(const UStruct* Struct) const
{
	if (!Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct))
	{
		// todo: eventually we need something for UClass with custom serializer
		return true;
	}

	const UScriptStruct* ScriptStruct = static_cast<const UScriptStruct*>(Struct);
	const UScriptStruct::ICppStructOps* CppStructOps = ScriptStruct->GetCppStructOps();

	return !CppStructOps || CppStructOps->IsNessCompatible();
}

void FStructSupport::ComputeUnsupportedStruct(FBindId Id, const TSet<FBindId>& DirectDependencies)
{
	TSet<FBindId> ComputedUnsupportedDependencies;
	for (FBindId Dependency : DirectDependencies)
	{
		if (const TSet<FBindId>* UnsupportedDependencies = UnsupportedStructs.Find(Dependency))
		{
			ComputedUnsupportedDependencies.Append(*UnsupportedDependencies);
		}
	}

	if (!ComputedUnsupportedDependencies.IsEmpty())
	{
		UnsupportedStructs.Add(Id, MoveTemp(ComputedUnsupportedDependencies));
	}
}

void FStructSupport::ClassifyBoundStruct(FBindId Id, const UStruct* Struct, const TSet<FBindId>& Dependencies, FReverseDependencies* ReverseDependencies)
{
	if (!IsSupportedStruct(Struct))
	{
		UnsupportedStructs.Add(Id, TSet<FBindId>{ Id });
		return;
	}

	if (ReverseDependencies)
	{
		for (FBindId Dependency : Dependencies)
		{
			ReverseDependencies->FindOrAdd(Dependency).Add(Id);
		}
	}
	else
	{
		ComputeUnsupportedStruct(Id, Dependencies);
	}
}

void FStructSupport::ComputeUnsupportedStructs(const FReverseDependencies& ReverseDependencies)
{
	TArray<FBindId> UnsupportedStructsToProcess;
	UnsupportedStructs.GetKeys(UnsupportedStructsToProcess);

	while (!UnsupportedStructsToProcess.IsEmpty())
	{
		const FBindId UnsupportedStruct = UnsupportedStructsToProcess.Pop(EAllowShrinking::No);
		// Copy before touching the map below - FindOrAdd may rehash and invalidate a held reference.
		const TSet<FBindId> UnsupportedDependencies = *UnsupportedStructs.Find(UnsupportedStruct);
		const TSet<FBindId>* DependentIds = ReverseDependencies.Find(UnsupportedStruct);

		if (!DependentIds)
		{
			continue;
		}

		for (FBindId Dependent : *DependentIds)
		{
			TSet<FBindId>& ComputedUnsupportedDependencies = UnsupportedStructs.FindOrAdd(Dependent);
			const int32 PreviousNum = ComputedUnsupportedDependencies.Num();
			ComputedUnsupportedDependencies.Append(UnsupportedDependencies);

			if (ComputedUnsupportedDependencies.Num() != PreviousNum)
			{
				UnsupportedStructsToProcess.Add(Dependent);
			}
		}
	}
}

// FStructSupport accessors for other translation units (the type is only complete in this file).
bool IsUnsupportedStruct(FBindId Id)
{
	return GUE.StructSupport->IsUnsupported(Id);
}

const TSet<FBindId>* FindUnsupportedStructs(FBindId Id)
{
	return GUE.StructSupport->FindUnsupported(Id);
}

bool ShouldSavePartialExports()
{
	check(FCommandLine::IsInitialized());
	static const bool bSavePartialExports = FParse::Param(FCommandLine::Get(), TEXT("savepartialexports"));
	return bSavePartialExports;
}

////////////////////////////////////////////////////////////////////////////////////////////////

static bool BindStructSchema(FBindId Id, const UStruct* Struct, FReverseDependencies* ReverseDependencies)
{
#if DO_CHECK
	checkf(Struct->DebugIsPropertyChainReady() || Struct->GetPackage() == GetTransientPackage(),
		TEXT("Non-transient struct '%s' has not been linked"), *Struct->GetFullName());
#endif

	if (GUE.Schemas.FindStruct(Id))
	{
		return false;
	}

	if (!ShouldBindStructSchema(Struct))
	{
		return false;
	}

	EMemberPresence Occupancy = GetOccupancy(Struct);
	const bool bDense = (Occupancy == EMemberPresence::RequireAll);

	TArray<const UStruct*, TInlineAllocator<8>> StructsToWalk;
	FOptionalDeclId SuperId;
	if (const UStruct* Super = GetSuperToBind(Struct))
	{
		if (bDense)
		{
			// Flatten inheritance chain for dense structs
			for (; Super; Super = GetSuperToBind(Super))
			{
				StructsToWalk.Add(Super);
			}
		}
		else
		{
			SuperId = GUE.Names.IndexDeclId(IndexType(Super));
		}
	}
	StructsToWalk.Add(Struct);

	TSet<FBindId> DirectStructDependencies = BindStructMembers(Id, Occupancy, SuperId, StructsToWalk);

	GUE.DynamicIds.AddStruct(Struct, Id);

	BindMetaStruct(GUE.Names.IndexBindId(IndexMetaType(Struct)), Struct);

	GUE.StructSupport->ClassifyBoundStruct(Id, Struct, DirectStructDependencies, ReverseDependencies);

	return true;
}

bool BindStructSchema(FBindId Id, const UStruct* Struct)
{
	return BindStructSchema(Id, Struct, nullptr);
}

void BindNewStructs(TConstArrayView<const UStruct*> NewStructs, TArray<const UStruct*>& OutBoundStructs)
{
	FReverseDependencies ReverseDependencies;

	for (const UStruct* Struct : NewStructs)
	{
		FType Type = IndexType(Struct);
		FBindId BindId = GUE.Names.IndexBindId(Type);

		// Blueprint compilation can cause non native type to get re-linked.
		// todo: The native condition could be replaced with a check but the current OnNewCompiledInTypes implementation implies the same package can be processed more than once)
		if (GUE.Schemas.FindStruct(BindId) && !Struct->IsNative())
		{
			DropStruct(BindId, Struct);
		}

		if (BindStructSchema(BindId, Struct, &ReverseDependencies))
		{
			OutBoundStructs.Add(Struct);
		}

		GUE.Factories->BindScratch.Reset();
	}

	if (ReverseDependencies.Num())
	{
		GUE.StructSupport->ComputeUnsupportedStructs(ReverseDependencies);
	}

	GUE.Factories->BindScratch.Empty();
}

void BindStructDefaults(FBindId Id, const UStruct* Struct)
{
	// Don't bind CDO defaults, object defaults are passed in from top and objects aren't owned by containers
	if (Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct))
	{
		GUE.Defaults.Bind(Id, static_cast<const UScriptStruct*>(Struct));
	}
}

void BindStruct(FBindId Id, const UStruct* Struct)
{
	if (BindStructSchema(Id, Struct))
	{
		BindStructDefaults(Id, Struct);
	}
}

void DropStruct(FBindId Id, const UStruct* Struct)
{
	// Todo: Drop Defaults, Drop non native inner ids
	if (FOptionalBindId OpId = GUE.DynamicIds.DropStruct(Struct))
	{
		FBindId DynamicId = OpId.Get();
		if (DynamicId != Id)
		{
			UE_LOGFMT(LogNessUObject, Warning, " Dynamic class {BindId} was originally bound as {DynamicId}", GUE.Debug.Print(Id), GUE.Debug.Print(DynamicId));
		}
		// Todo: unbind DynamicId instead of id;
	}
	if (const FSchemaBinding* Schema = GUE.Schemas.FindStruct(Id))
	{
		UE_LOGFMT(LogNessUObject, Verbose, " Dropping loaded dynamic class {BindId}", GUE.Debug.Print(Id));
		UnbindMembers(*Schema, GUE.Schemas.GetDeclaration(Id), Struct);

		GUE.Schemas.DropStruct(Id);
		GUE.Metadatas.DropMetadata(Id);

		if (Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct))
		{
			if (!!GUE.Defaults.Find(Id))
			{
				GUE.Defaults.Drop(Id);
			}
		}
	}
	FBindId MetaId = GUE.Names.IndexBindId(IndexMetaType(Struct));
	if (GUE.Customs.FindStruct(MetaId))
	{
		UE_LOGFMT(LogNessUObject, Verbose, " Dropping meta schema {MetaId}", GUE.Debug.Print(MetaId));
		GUE.Customs.DropStruct(MetaId);
	}

	FBindId DefaultInstanceId = GUE.Names.IndexBindId(IndexStructDefaultInstance(Struct));
	if (GUE.Customs.FindStruct(DefaultInstanceId))
	{
		UE_LOGFMT(LogNessUObject, Verbose, " Dropping default instance schema {DefaultInstanceId}", GUE.Debug.Print(DefaultInstanceId));
		GUE.Customs.DropStruct(DefaultInstanceId);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

static EPropertyFlags GetPropertiesToSkip(EBindMode Mode)
{
	EPropertyFlags Common = CPF_SkipSerialization | CPF_Deprecated;
	switch (Mode)
	{
	case EBindMode::Source:		return Common | CPF_Transient;
	case EBindMode::Runtime:	return Common | CPF_Transient | CPF_EditorOnly;
	default:					return Common;
	}
}

void SetPropertyBindMode(EBindMode Mode)
{
	GDontBind = GetPropertiesToSkip(Mode);
}

} // namespace UE::Ness
