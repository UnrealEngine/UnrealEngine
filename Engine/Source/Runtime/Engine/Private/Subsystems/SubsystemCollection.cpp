// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Subsystems/SubsystemCollection.h"

#include "Algo/RemoveIf.h"
#include "Engine/Engine.h"
#include "Subsystems/EngineSubsystem.h"
#include "Subsystems/Subsystem.h"
#include "UObject/Interface.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectBase.h"
#include "UObject/UObjectHash.h"
#include "UObject/Package.h"
#include "Interfaces/IPluginManager.h"
#include "Logging/StructuredLog.h"
#include "Modules/ModuleManager.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Clang/ClangPlatformCompilerPreSetup.h"

DEFINE_LOG_CATEGORY(LogSubsystemCollection);

/** FSubsystemModuleWatcher class to hide the implementation of keeping the SubsystemModuleMap up to date*/
class FSubsystemModuleWatcher
{
public:
	static void OnModulesChanged(FName ModuleThatChanged, EModuleChangeReason ReasonForChange);

	/** Init / Deinit the Module watcher, this tracks module startup and shutdown so subsystems are instantiated when their module loads and removed when it unloads */
	static void InitializeModuleWatcher();
	static void DeinitializeModuleWatcher();

	/** Check whether we can go ahead with a subsystem class */
	static bool IsSubsystemClassAvailable(UClass* SubsystemClass, bool bRequireLoadedModule);

private:
	static void AddClassesForModule(const FName& InModuleName);
	static void RemoveClassesForModule(const FName& InModuleName);
	static void OnCompiledInUObjectsRemoved(TConstArrayView<UPackage*> InPackages);

	static FDelegateHandle ModulesChangedHandle;
	static FDelegateHandle CompiledInUObjectsRemovedHandle;
};

// globals without thread protection must be accessed only from GameThread
FDelegateHandle FSubsystemModuleWatcher::ModulesChangedHandle;
FDelegateHandle FSubsystemModuleWatcher::CompiledInUObjectsRemovedHandle;
static TArray<FSubsystemCollectionBase*> GlobalSubsystemCollections;
static TMap<FName, TArray<UClass*>> GlobalSubsystemModuleMap;
static bool GRequireLoadedModuleForAllSubsystems = false;

static FSubsystemCollectionBase* FindEngineSubsystemCollection()
{
	for (FSubsystemCollectionBase* Collection : GlobalSubsystemCollections)
	{
		if (Collection->GetBaseType() == UEngineSubsystem::StaticClass())
		{
			return Collection;
		}
	}
	return nullptr;
}

struct FSubsystemCollectionInitialization
{
	// Classes of subsystem we intend to initialize, for handling calls to GetSubsystem during initialization
	// Key is a base/interface/concrete class which may be used in a call to GetSubsystem
	// Value is the concrete class that will be returned
	// So when key == value, this is a concrete class we intend to initialize
	TMap<UClass*, UClass*> ClassMap;

	// List of classes to be initialized. Classes may be initialized before we reach them in the queue via
	// re-entrancy.
	// We also may add more classes to the queue from re-entrancy, e.g. loading modules.
	TArray<UClass*> Queue;
};

FSubsystemCollectionBase::FSubsystemCollectionBase()
	: Outer(nullptr)
{
}

FSubsystemCollectionBase::FSubsystemCollectionBase(UClass* InBaseType)
	: BaseType(InBaseType)
	, Outer(nullptr)
{
	check(BaseType);
}

USubsystem* FSubsystemCollectionBase::GetSubsystemInternal(UClass* SubsystemClass) const
{
	// It does not make sense to get a subsystem by null class.
	if (!ensure(SubsystemClass))
	{
		return nullptr;
	}
	
#if WITH_EDITOR && UE_BUILD_SHIPPING
	TStringBuilder<200> DebugSubsystemClassName;
	if (SubsystemClass && IsEngineExitRequested())
	{
		SubsystemClass->GetFName().AppendString(DebugSubsystemClassName);
	}
#endif

	USubsystem* SystemPtr = SubsystemMap.FindRef(SubsystemClass);

	if (SystemPtr)
	{
		return SystemPtr;
	}
	else if (const FSubsystemCollectionBase::FSubsystemArray* SystemPtrs = FindAndPopulateSubsystemArray(SubsystemClass))
	{
		// There should be an invariant that this array is not empty, but re-entrancy currently causes that in some scenarios
		if (SystemPtrs->Subsystems.Num() > 0)
		{
			return SystemPtrs->Subsystems[0];
		}
	}

	if (Initialization != nullptr)
	{
		// When attempting to access one subsystem from the initialization of another, check the set of subsystems we intend to create
		// for a subsystem of the exact class or of a derived type
		if (UClass* Class = Initialization->ClassMap.FindRef(SubsystemClass))
		{
			// Cast away const explicitly to initialize a subsystem re-entrantly...
			FSubsystemCollectionBase* MutableThis = const_cast<FSubsystemCollectionBase*>(this);
			return MutableThis->AddAndInitializeValidatedSubsystem(Class);
		}
		// A ShouldCreateSubsystem implementation querying the collection is expected rather than a programming error,
		// so skip the diagnostic in that case. Evaluating it would call back into ShouldCreateSubsystem, and any
		// implementation that asks for its own class would recurse here until the stack overflows.
		else if (!bInShouldCreateSubsystem)
		{
			// Don't report subsystems that would never have been created for this collection
			const bool bCouldHaveCreated =
				!SubsystemClass->IsChildOf<UInterface>()
				&& !SubsystemClass->HasAllClassFlags(CLASS_Abstract)
				&& SubsystemClass->GetAuthoritativeClass() == SubsystemClass
				&& SubsystemClass->IsChildOf(BaseType)
				&& ShouldCreateSubsystem(SubsystemClass);

			ensureMsgf(!bCouldHaveCreated, TEXT("Failed a call to GetSubsystem from within Initialize of another subsystem as the requested type %s was not present in the set of classes we expected to initialize"),
				*SubsystemClass->GetPathName());
		}
	}

	return nullptr;
}

bool FSubsystemCollectionBase::ShouldCreateSubsystem(UClass* SubsystemClass) const
{
	TGuardValue ReentrancyGuard(bInShouldCreateSubsystem, true);
	if (SubsystemClass->ClassWithin && !Outer->IsA(SubsystemClass->ClassWithin))
	{
		return false;
	}

	return SubsystemClass->GetDefaultObject<USubsystem>()->ShouldCreateSubsystem(Outer);
}

void FSubsystemCollectionBase::ForEachSubsystem(TFunctionRef<void(USubsystem*)> Operation) const
{
	TGuardValue<bool> Guard{bIterating, true};
	for (auto It = SubsystemMap.CreateConstIterator(); It; ++It)
	{
		Operation(It->Value);
	}	
}

FSubsystemCollectionBase::FSubsystemArray& FSubsystemCollectionBase::FindAndPopulateSubsystemArrayInternal(UClass* SubsystemClass) const
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (const FSubsystemCollectionBase::FSubsystemArray* Array = FindAndPopulateSubsystemArray(SubsystemClass))
	{
		return *const_cast<FSubsystemArray*>(Array);
	}
	static FSubsystemArray Empty;
	return Empty;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

const FSubsystemCollectionBase::FSubsystemArray* FSubsystemCollectionBase::FindAndPopulateSubsystemArray(UClass* SubsystemClass) const
{
	// NOTE: There is no thread safety here for multiple threads trying to access a subsystem by a base class/interface.
	// Ideally there should be.
	const bool bIsInterface = SubsystemClass->IsChildOf<UInterface>();
	if (!SubsystemArrayMap.Contains(SubsystemClass))
	{
		FSubsystemArray NewList;
		for (auto Iter = SubsystemMap.CreateConstIterator(); Iter; ++Iter)
		{
			UClass* KeyClass = Iter.Key();
			if ((!bIsInterface && KeyClass->IsChildOf(SubsystemClass)) || 
				(bIsInterface && KeyClass->ImplementsInterface(SubsystemClass)))
			{
				NewList.Subsystems.Add(Iter.Value());
			}
		}
		if (NewList.Subsystems.Num())
		{
			return SubsystemArrayMap.Add(SubsystemClass, MakeUnique<FSubsystemArray>(MoveTemp(NewList))).Get();
		}
		// If nothing was found, we don't want to store this key in the map as we remove lists when they become empty.
		// We also don't pass the keys in SubsystemArrayMap to GC.
		return nullptr;
	}

	const TUniquePtr<FSubsystemArray>& List = SubsystemArrayMap.FindChecked(SubsystemClass);
	return List.Get();
}

void FSubsystemCollectionBase::ForEachSubsystemOfClass(UClass* SubsystemClass, TFunctionRef<void(USubsystem*)> Operation) const
{
	if (SubsystemClass == nullptr)
	{
		SubsystemClass = USubsystem::StaticClass();
	}

	if (const FSubsystemArray* List = FindAndPopulateSubsystemArray(SubsystemClass))
	{
		TGuardValue<bool> IterationGuard{List->bIsIterating, true};
		for (int32 i=0; i < List->Subsystems.Num(); ++i)
		{
			Operation(List->Subsystems[i]);
		}
	}
}

void FSubsystemCollectionBase::RemoveSubsystemsInPackages(TConstArrayView<UPackage*> Packages)
{
	// This method used to be the primary point of cleanup before a merged library unmounts.
	// It is now kept as a safety layer to avoid crashes if the bookkeeping in the collection goes wrong.

	// Safety check, cannot remove while iterating any subsystem array.
	for (TPair<UClass*, TUniquePtr<FSubsystemArray>>& Pair : SubsystemArrayMap)
	{
		UE_CLOGF(Pair.Value->bIsIterating, LogSubsystemCollection, Fatal,
			"FSubsystemCollectionBase::RemoveSubsystemsInPackages called while iterating subsystems of type %ls",
			*Pair.Key->GetPathName());
	}

	// Collect from SubsystemMap which stores all live subsystems.
	TArray<USubsystem*> SubsystemsToRemove;
	SubsystemsToRemove.Reserve(SubsystemMap.Num());
	for (const TPair<TObjectPtr<UClass>, TObjectPtr<USubsystem>>& Pair : SubsystemMap)
	{
		if (Pair.Key && Pair.Value && Packages.Contains(Pair.Key->GetPackage()))
		{
			SubsystemsToRemove.Add(Pair.Value);
		}
	}

	// Do the cleaning up.
	for (USubsystem* Subsystem : SubsystemsToRemove)
	{
		UE_LOGF(LogSubsystemCollection, Verbose,
			"FSubsystemCollectionBase::RemoveSubsystemsInPackages: removing %ls", *Subsystem->GetFullName());
		RemoveAndDeinitializeSubsystem(Subsystem);
	}
}

void FSubsystemCollectionBase::Initialize(UObject* NewOuter)
{
	if (Outer != nullptr)
	{
		// already initialized
		return;
	}

	bDeinitComplete = false; // Reset Deinit flag to allow this collection to be re-used
	Outer = NewOuter;
	check(Outer);
	if (ensure(BaseType) && ensureMsgf(SubsystemMap.Num() == 0, TEXT("Currently don't support repopulation of Subsystem Collections.")))
	{
		check(!IsPopulating()); //Populating collections on multiple threads?
		
		//non-thread-safe use of Global lists, must be from GameThread:
		check(IsInGameThread());

		if (GlobalSubsystemCollections.Num() == 0)
		{
			FSubsystemModuleWatcher::InitializeModuleWatcher();
		}

		UE_LOGF(LogSubsystemCollection, Verbose, "Initializing subsystem collection for %ls with type %ls", *GetNameSafe(NewOuter), *GetNameSafe(BaseType));
		
		TArray<UClass*> SubsystemClasses;
		GetDerivedClasses(BaseType, SubsystemClasses, true);

		// Class registration alone is not enough, we need to check the owning module has started up.
		const bool bRequireLoadedModule = GRequireLoadedModuleForAllSubsystems || BaseType->GetDefaultObject<USubsystem>()->ShouldRequireModuleLoadedForCreation();
		SubsystemClasses.RemoveAll([bRequireLoadedModule](UClass* SubsystemClass)
		{
			if (!FSubsystemModuleWatcher::IsSubsystemClassAvailable(SubsystemClass, bRequireLoadedModule))
			{
				UE_LOGF(LogSubsystemCollection, Verbose, "Not creating subsystem (%ls) as its owning module has not been loaded yet", *SubsystemClass->GetName());
				return true;
			}
			return false;
		});

		AddAndInitializeSubsystems(SubsystemClasses);

		ModulesUnloadedHandle = FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.AddRaw(this, &FSubsystemCollectionBase::RemoveSubsystemsInPackages);

		// Statically track collections
		GlobalSubsystemCollections.Add(this);
	}
}

FSubsystemCollectionBase::~FSubsystemCollectionBase()
{
	// Deinitialize should have been called before reaching GC object destruction phase
	//  fix users that failed to call it!
	// 
	// TEMP disabled check so we can run without errors for now
	// @todo fix the underlying issue and turn this check back on
	//checkf( Outer == nullptr , TEXT("FSubsystemCollectionBase destructor called before Deinitialize!\n") );

	// The purge resets every unreachable object's index before running any destructor, so Deinitialize's
	// IsValid test would resolve a freed index. ObjectToIndex is safe here because it only reads the
	// field. Skipping the subsystems costs only their Deinitialize; they are purged in the same pass.
	if (Outer != nullptr && GUObjectArray.ObjectToIndex(Outer) == INDEX_NONE)
	{
		// BaseType is always native; the owner's class may be a BP class this purge already destroyed.
		UE_LOGF(LogSubsystemCollection, Log,
			"A %ls collection was garbage collected without being deinitialized, so its subsystems will not receive Deinitialize. Its owner needs to deinitialize the collection during its own shutdown.",
			*GetNameSafe(BaseType));

		if (ModulesUnloadedHandle.IsValid())
		{
			FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Remove(ModulesUnloadedHandle);
			ModulesUnloadedHandle.Reset();
		}

		GlobalSubsystemCollections.Remove(this);
		if (GlobalSubsystemCollections.IsEmpty())
		{
			FSubsystemModuleWatcher::DeinitializeModuleWatcher();
		}

		SubsystemArrayMap.Empty();
		SubsystemMap.Empty();
		Outer = nullptr;
		bDeinitComplete = true;
		return;
	}

	// ensure that it is called even if client didn't
	//	otherwise a deleted pointer is left in GlobalSubsystemCollections
	Deinitialize();
}

bool FSubsystemCollectionBase::IsPopulating() const
{
	return Initialization != nullptr;
}

void FSubsystemCollectionBase::Deinitialize()
{
	//non-thread-safe use of Global lists, must be from GameThread:
	check(IsInGameThread());
	check(!bIterating);

	// already Deinitialize'd :
	if (Outer == nullptr)
	{
		return;
	}

	if (ModulesUnloadedHandle.IsValid())
	{
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Remove(ModulesUnloadedHandle);
		ModulesUnloadedHandle.Reset();
	}
	
	// Remove static tracking 
	GlobalSubsystemCollections.Remove(this);
	if (GlobalSubsystemCollections.IsEmpty())
	{
		FSubsystemModuleWatcher::DeinitializeModuleWatcher();
	}
	
	// Check not iterating any lists
	for (TPair<UClass*, TUniquePtr<FSubsystemArray>>& Pair : SubsystemArrayMap)
	{
		UE_CLOGF(Pair.Value->bIsIterating, LogSubsystemCollection, Fatal, "FSubsystemCollectionBase::Deinitialize called while iterating subsystems of type %ls", *Pair.Key->GetPathName());
	}

	// Iterate on a copy in case subsystems end up trying to remove other subsystems during deinitialize
	const TMap<TObjectPtr<UClass>, TObjectPtr<USubsystem>> OldSubsystemMap = SubsystemMap;

	// Deinit and clean up existing systems
	for (const TPair<TObjectPtr<UClass>, TObjectPtr<USubsystem>>& Iter : OldSubsystemMap)
	{
		UClass* KeyClass = Iter.Key;
		USubsystem* Subsystem = Iter.Value;
		if (Subsystem == nullptr || Subsystem->InternalOwningSubsystem == nullptr)
		{
			continue;
		}

		if (IsValid(Subsystem) && Subsystem->GetClass() == KeyClass)
		{
			Subsystem->Deinitialize();
		}

		Subsystem->InternalOwningSubsystem = nullptr;
	}

	SubsystemArrayMap.Empty();
	SubsystemMap.Empty();
	Outer = nullptr;
	bDeinitComplete = true;
}

USubsystem* FSubsystemCollectionBase::InitializeDependency(TSubclassOf<USubsystem> SubsystemClass)
{
	USubsystem* Subsystem = nullptr;
	if (!ensureMsgf(SubsystemClass, TEXT("Attempting to add invalid subsystem as dependency.")))
	{
		return nullptr;
	}

	// Non-engine subsystems that depend on engine subsystems get ordering for free
	if (BaseType != UEngineSubsystem::StaticClass() && SubsystemClass->IsChildOf(UEngineSubsystem::StaticClass()))
	{
		const bool bEngineCollectionAlive = FindEngineSubsystemCollection() != nullptr;

		if (!ensureMsgf(bEngineCollectionAlive,
			TEXT("Cross-collection dependency on engine subsystem %s requested, but the engine subsystem collection is not currently initialized. ")
			TEXT("Either the calling collection initialized before the engine collection, or the engine collection has already been torn down."),
			*SubsystemClass->GetName()))
		{
			return nullptr;
		}

		return GEngine->GetEngineSubsystemBase(SubsystemClass.Get());
	}

	if (ensureMsgf(SubsystemClass->IsChildOf(BaseType), TEXT("ClassType (%s) must be a subclass of BaseType(%s)."), *SubsystemClass->GetPathName(), *BaseType->GetPathName()))
	{
		UE_LOGF(LogSubsystemCollection, VeryVerbose, "Attempting to initialize subsystem dependency (%ls)", *SubsystemClass->GetName());

		if (ensureMsgf(Initialization != nullptr, TEXT("InitializeDependency() should only be called from System USubsystem::Initialization() implementations.")))
		{
			UClass* ConcreteClass = Initialization->ClassMap.FindRef(SubsystemClass);
			if (!ConcreteClass)
			{
				UE_LOGFMT(LogSubsystemCollection, Verbose, "InitializeDependency for subsystem class {RequestedClass} did not find an existing class which the subsytem intended to initialize, trying to initialize with the class given anyway.",
					FTopLevelAssetPath(SubsystemClass));
				ConcreteClass = SubsystemClass;
			}
			else if (ConcreteClass != SubsystemClass)
			{
				UE_LOGFMT(LogSubsystemCollection, Verbose, "InitializeDependency for subsystem class {RequestedClass} redirected this call to create class {ConcreteClass} based on inheritance hierarchy.", 
					FTopLevelAssetPath(SubsystemClass), FTopLevelAssetPath(ConcreteClass));
			}

			Subsystem = AddAndInitializeSubsystem(ConcreteClass); 
		}

		UE_CLOGF(!Subsystem, LogSubsystemCollection, Log, "Failed to initialize subsystem dependency (%ls)", *SubsystemClass->GetName());
	}

	return Subsystem;
}

void FSubsystemCollectionBase::AddReferencedObjects(UObject* Referencer, FReferenceCollector& Collector)
{
	Collector.AddStableReferenceMap(SubsystemMap);
}

void FSubsystemCollectionBase::AddAndInitializeSubsystems(TConstArrayView<UClass*> SubsystemClasses)
{
	FSubsystemCollectionInitialization LocalInitialization;

	for (UClass* Class : SubsystemClasses)
	{
		if (Class->HasAllClassFlags(CLASS_Abstract) || Class->GetAuthoritativeClass() != Class)
		{
			continue;
		}
		if (!ShouldCreateSubsystem(Class))
		{
			UE_LOGFMT(LogSubsystemCollection, Verbose, "Not creating subsystem of class {Class} as it returned false from ShouldCreateSubsystem",
				FTopLevelAssetPath(Class));
			continue;
		}
		LocalInitialization.ClassMap.Add(Class, Class);
		LocalInitialization.Queue.Add(Class);
	}

	// Store a map of classes we intend to initialize for re-entrant calls to GetSubsystem 
	for (UClass* ConcreteClass : SubsystemClasses)
	{
		// Only process classes which were added mapping to themselves above, not more classes which
		// were added during this loop
		if (LocalInitialization.ClassMap.FindRef(ConcreteClass) != ConcreteClass)
		{
			continue;
		}
		for (UClass* Parent = ConcreteClass->GetSuperClass();
			Parent != nullptr && Parent != BaseType && !LocalInitialization.ClassMap.Contains(Parent);
			Parent = Parent->GetSuperClass())
		{
			LocalInitialization.ClassMap.Add(Parent, ConcreteClass);
		}

		for (const FImplementedInterface& Interface : ConcreteClass->Interfaces)
		{
			if (!LocalInitialization.ClassMap.Contains(Interface.Class))
			{
				LocalInitialization.ClassMap.Add(Interface.Class, ConcreteClass);
			}
		}
	}

	// If we're re-entering initialization (e.g. loading a module during subsystem initialization) then add
	// our classes to the existing set/queue and allow the outer loop to do the creation
	if (Initialization)
	{
		for (const TPair<UClass*, UClass*>& Pair : LocalInitialization.ClassMap)
		{
			if (!Initialization->ClassMap.Contains(Pair.Key))
			{
				Initialization->ClassMap.Add(Pair.Key, Pair.Value);	
			}
		}
		Initialization->Queue.Append(LocalInitialization.Queue);
	}
	else 
	{
		// Only mark ourselves as populating now - some subsystems call GetSubsystem in their ShouldCreateSubsystem 
		TGuardValue PopulatingGuard(Initialization, &LocalInitialization);

		// Use TIterator to allow re-entrant addition to classmap while iterating it
		for (TMap<UClass*, UClass*>::TIterator Iter = LocalInitialization.ClassMap.CreateIterator(); Iter; ++Iter)
		{
			// Only initialize the requested classes, other keys are for finding via the inheritence hierarchy 
			// with re-entrant calls to GetSubsystem
			// Skip creation if we created the subsystem re-entrantly
			if (Iter->Key == Iter->Value && !SubsystemMap.Contains(Iter->Key))
			{
				AddAndInitializeValidatedSubsystem(Iter->Key);
			}
		}
	}

	NotifySubsystemsAdded();
}

USubsystem* FSubsystemCollectionBase::AddAndInitializeSubsystem(UClass* SubsystemClass)
{
	// Declared ahead of the guard, so it runs once the guard has restored the populating scope.
	ON_SCOPE_EXIT
	{
		NotifySubsystemsAdded();
	};

	FSubsystemCollectionInitialization TempInitialization;
	TGuardValue PopulatingGuard(Initialization, Initialization ? Initialization : &TempInitialization);

	if (!SubsystemMap.Contains(SubsystemClass))
	{
		// Only add instances for non abstract Subsystems
		if (SubsystemClass && !SubsystemClass->HasAllClassFlags(CLASS_Abstract))
		{
			// Catch any attempt to add a subsystem of the wrong type
			checkf(SubsystemClass->IsChildOf(BaseType), TEXT("ClassType (%s) must be a subclass of BaseType(%s)."), *SubsystemClass->GetName(), *BaseType->GetName());

			// Do not create instances of classes that aren't authoritative.
			if (SubsystemClass->GetAuthoritativeClass() != SubsystemClass)
			{	
				return nullptr;
			}

			UE_SCOPED_ENGINE_ACTIVITY(TEXT("Initializing Subsystem %s"), *SubsystemClass->GetName());

			if (ShouldCreateSubsystem(SubsystemClass))
			{
				return AddAndInitializeValidatedSubsystem(SubsystemClass);
			}

			UE_LOGF(LogSubsystemCollection, VeryVerbose, "Subsystem does not exist, but CDO choose to not create (%ls)", *SubsystemClass->GetName());
		}
		return nullptr;
	}

	UE_LOGF(LogSubsystemCollection, VeryVerbose, "Subsystem already exists (%ls)", *SubsystemClass->GetName());
	return SubsystemMap.FindRef(SubsystemClass);
}

USubsystem* FSubsystemCollectionBase::AddAndInitializeValidatedSubsystem(UClass* SubsystemClass)
{
	ensureMsgf(!bDeinitComplete, TEXT("FSubsystemCollectionBase::AddAndInitializeValidatedSubsystem was called on an already Deinitialized SubsystemCollection. Class: (%s)"), *GetPathNameSafe(SubsystemClass));
	checkf(Initialization, TEXT("AddAndInitializeValidatedSubsystem should only be called from an initialization context"));
	checkf(!SubsystemMap.Contains(SubsystemClass), TEXT("AddAndInitializeValidatedSubsystem called for a class which has already been added"));

	UE_SCOPED_ENGINE_ACTIVITY(TEXT("Initializing Subsystem %s"), *SubsystemClass->GetName());
	UE_LOG_CONTEXT("SubsystemBeingInitialized", FTopLevelAssetPath(SubsystemClass));

	USubsystem* Subsystem = NewObject<USubsystem>(Outer, SubsystemClass);
	SubsystemMap.Add(SubsystemClass,Subsystem);
	Subsystem->InternalOwningSubsystem = this;
	InitializingSubsystems.Add(Subsystem);
	Subsystem->Initialize(*this);
	InitializingSubsystems.RemoveSingleSwap(Subsystem);

	// A subsystem removed from inside its own Initialize is no longer part of the collection.
	if (SubsystemMap.FindRef(SubsystemClass) != Subsystem)
	{
		return nullptr;
	}

	// Add this new subsystem to any existing maps of base classes to lists of subsystems
	// Not calling FatalErrorIfIteratingSubsystems because adding to the end of the array is safe for index-based iteration
	for (TPair<UClass*, TUniquePtr<FSubsystemArray>>& Pair : SubsystemArrayMap)
	{
		const bool bIsInterface = Pair.Key->IsChildOf<UInterface>();
		if ((!bIsInterface && SubsystemClass->IsChildOf(Pair.Key)) || 
			(bIsInterface && SubsystemClass->ImplementsInterface(Pair.Key)))
		{
			Pair.Value->Subsystems.Add(Subsystem);
		}
	}

	// OnSubsystemAdded waits for the populating scope to close, so that it finds every subsystem of the add initialized.
	AddedSubsystems.Add(Subsystem);

	return Subsystem;
}

void FSubsystemCollectionBase::NotifySubsystemsAdded()
{
	// Subsystems added inside an open populating scope stay queued until the outermost add closes it.
	if (Initialization != nullptr)
	{
		return;
	}

	// OnSubsystemAdded can add subsystems, and that add notifies them before it returns.
	// The entries below FirstIndex belong to the calls further up the stack, which go on with them afterwards.
	const int32 FirstIndex = NumSubsystemsBeingNotified;
	const int32 EndIndex = AddedSubsystems.Num();
	TGuardValue NotifyingGuard(NumSubsystemsBeingNotified, EndIndex);
	for (int32 Index = FirstIndex; Index < EndIndex; ++Index)
	{
		USubsystem* Subsystem = AddedSubsystems[Index].Get(/*bEvenIfPendingKill*/ true);
		AddedSubsystems[Index] = nullptr;
		if (Subsystem != nullptr && SubsystemMap.FindRef(Subsystem->GetClass()) == Subsystem)
		{
			UE_SCOPED_ENGINE_ACTIVITY(TEXT("Initializing Subsystem %s"), *Subsystem->GetClass()->GetName());
			UE_LOG_CONTEXT("SubsystemBeingInitialized", FTopLevelAssetPath(Subsystem->GetClass()));
			OnSubsystemAdded(Subsystem);
		}
	}
	AddedSubsystems.SetNum(FirstIndex);
}

void FSubsystemCollectionBase::RemoveAndDeinitializeSubsystem(USubsystem* Subsystem)
{
	ensureMsgf(!bDeinitComplete, TEXT("FSubsystemCollectionBase::RemoveAndDeinitializeSubsystem was called on an already Deinitialized SubsystemCollection. Subsystem: (%s)"), *GetPathNameSafe(Subsystem));
	check(Subsystem);
	check(!bIterating);

	// OnPreRemoveSubsystem is only for a subsystem that got OnSubsystemAdded.
	// One removed while that call is still pending, or from inside its own Initialize, gets neither.
	const int32 PendingIndex = AddedSubsystems.IndexOfByPredicate([Subsystem](const TWeakObjectPtr<USubsystem>& Pending)
	{
		return Pending.Get(/*bEvenIfPendingKill*/ true) == Subsystem;
	});
	const bool bIsPendingAdded = PendingIndex != INDEX_NONE;
	if (bIsPendingAdded)
	{
		AddedSubsystems[PendingIndex] = nullptr;
	}
	const bool bWasNotified = !bIsPendingAdded && !InitializingSubsystems.Contains(Subsystem);

	USubsystem* SubsystemFound = SubsystemMap.FindAndRemoveChecked(Subsystem->GetClass());
	check(Subsystem == SubsystemFound);

	const UClass* SubsystemClass = Subsystem->GetClass();

	if (bWasNotified)
	{
		OnPreRemoveSubsystem(Subsystem);
	}

	TArray<UClass*> ClassesToRemove;

	for (TPair<UClass*, TUniquePtr<FSubsystemArray>>& Pair : SubsystemArrayMap)
	{
		const bool bIsInterface = Pair.Key->IsChildOf<UInterface>();
		if ((!bIsInterface && SubsystemClass->IsChildOf(Pair.Key)) || 
			(bIsInterface && SubsystemClass->ImplementsInterface(Pair.Key)))
		{
			UE_CLOGF(Pair.Value->bIsIterating, LogSubsystemCollection, Fatal, "Attempted to deinitialize subsystem %ls while iterating subsystems of type %ls",
				*Subsystem->GetPathName(),
				*Pair.Key->GetPathName());
			Pair.Value->Subsystems.Remove(Subsystem);

			if (Pair.Value->Subsystems.Num() == 0)
			{
				ClassesToRemove.Add(Pair.Key);
			}
		}
	}

	Subsystem->Deinitialize();
	Subsystem->InternalOwningSubsystem = nullptr;

	for (UClass* ClassToRemove : ClassesToRemove)
	{
		SubsystemArrayMap.Remove(ClassToRemove);
	}
}

void FSubsystemCollectionBase::OnPreRemoveSubsystem(TNonNullPtr<USubsystem> Subsystem) { }

void FSubsystemCollectionBase::OnSubsystemAdded(TNonNullPtr<USubsystem> Subsystem) { }

void FSubsystemCollectionBase::SetRequireLoadedModuleForAllSubsystems(bool bRequire)
{
	check(IsInGameThread());
	GRequireLoadedModuleForAllSubsystems = bRequire;
}

void FSubsystemCollectionBase::ActivateExternalSubsystem(UClass* SubsystemClass)
{
	AddAllInstances(MakeConstArrayView(&SubsystemClass, 1));
}

void FSubsystemCollectionBase::DeactivateExternalSubsystem(UClass* SubsystemClass)
{
	RemoveAllInstances(MakeConstArrayView(&SubsystemClass, 1));
}

void FSubsystemCollectionBase::AddAllInstances(TConstArrayView<UClass*> SubsystemClasses)
{
	//non-thread-safe use of Global lists, must be from GameThread:
	check(IsInGameThread());

	TArray<UClass*> RelevantClasses;
	for (FSubsystemCollectionBase* SubsystemCollection : GlobalSubsystemCollections)
	{
		RelevantClasses.Reset();
		for (UClass* Class : SubsystemClasses)
		{
			if (Class->IsChildOf(SubsystemCollection->BaseType))
			{
				RelevantClasses.Add(Class);
			}
		}

		SubsystemCollection->AddAndInitializeSubsystems(RelevantClasses);
	}
}

void FSubsystemCollectionBase::RemoveAllInstances(TConstArrayView<UClass*> SubsystemClasses)
{
	for (UClass* SubsystemClass : SubsystemClasses)
	{
		TArray<UObject*> SubsystemObjects;
		GetObjectsOfClass(SubsystemClass, SubsystemObjects);

		for (UObject* SubsystemObj : SubsystemObjects)
		{
			USubsystem* Subsystem = CastChecked<USubsystem>(SubsystemObj);

			if (Subsystem->InternalOwningSubsystem && GlobalSubsystemCollections.Contains(Subsystem->InternalOwningSubsystem))
			{
				Subsystem->InternalOwningSubsystem->RemoveAndDeinitializeSubsystem(Subsystem);
			}
		}
	}
}




/** FSubsystemModuleWatcher Implementations */
void FSubsystemModuleWatcher::OnModulesChanged(FName ModuleThatChanged, EModuleChangeReason ReasonForChange)
{

	switch (ReasonForChange)
	{
	case EModuleChangeReason::ModuleLoaded:
		AddClassesForModule(ModuleThatChanged);
		break;

	case EModuleChangeReason::ModuleUnloaded:
		RemoveClassesForModule(ModuleThatChanged);
		break;
	}
}


void FSubsystemModuleWatcher::InitializeModuleWatcher()
{
	//non-thread-safe use of Global lists, must be from GameThread:
	check(IsInGameThread());

	check(!ModulesChangedHandle.IsValid());

	GlobalSubsystemModuleMap.Reset();

	TArray<FModuleStatus> ModuleStatuses;
	FModuleManager::Get().QueryModules(ModuleStatuses);
	for (const FModuleStatus& ModuleStatus : ModuleStatuses)
	{
		if (ModuleStatus.bIsLoaded)
		{
			AddClassesForModule(FName(*ModuleStatus.Name));
		}
	}

	ModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddStatic(&FSubsystemModuleWatcher::OnModulesChanged);
	CompiledInUObjectsRemovedHandle = FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.AddStatic(&FSubsystemModuleWatcher::OnCompiledInUObjectsRemoved);
}

void FSubsystemModuleWatcher::DeinitializeModuleWatcher()
{
	if (ModulesChangedHandle.IsValid())
	{
		FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
		ModulesChangedHandle.Reset();
	}
	if (CompiledInUObjectsRemovedHandle.IsValid())
	{
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Remove(CompiledInUObjectsRemovedHandle);
		CompiledInUObjectsRemovedHandle.Reset();
	}
}

bool FSubsystemModuleWatcher::IsSubsystemClassAvailable(UClass* SubsystemClass, bool bRequireLoadedModule)
{
	if (!SubsystemClass->HasAnyClassFlags(CLASS_Native))
	{
		return true;
	}

	UPackage* const ClassPackage = SubsystemClass->GetOuterUPackage();
	if (!ClassPackage)
	{
		return false;
	}

	FModuleManager& ModuleManager = FModuleManager::Get();
	const FName ShortName = FPackageName::GetShortFName(ClassPackage->GetFName());
	if (ModuleManager.IsModuleLoaded(ShortName))
	{
		return true;
	}

	IPluginManager& PluginManager = IPluginManager::Get();
	FNameBuilder ShortNameString(ShortName);
	TSharedPtr<IPlugin> Plugin = PluginManager.FindPlugin(ShortNameString.ToView());
	if (!Plugin)
	{
		const FName PluginName = PluginManager.PackageNameFromModuleName(ShortName);
		if (PluginName != ShortName)
		{
			Plugin = PluginManager.FindPlugin(WriteToString<128>(PluginName).ToView());
		}
	}

	if (!bRequireLoadedModule)
	{
		if (!Plugin.IsValid() || !Plugin->GetDescriptor().bExplicitlyLoaded)
		{
			return true;
		}
	}

	if (ModuleManager.ModuleExists(*ShortNameString))
	{
		return false;
	}

	if (Plugin.IsValid())
	{
		for (const FModuleDescriptor& ModuleDescriptor : Plugin->GetDescriptor().Modules)
		{
			if (ModuleManager.IsModuleLoaded(ModuleDescriptor.Name))
			{
				return true;
			}
		}
		return false;
	}

	UE_LOGF(LogSubsystemCollection, Verbose, "Subsystem class %ls is in package %ls with no loadable module or plugin; treating it as available", *SubsystemClass->GetName(), *WriteToString<256>(ClassPackage->GetFName()));
	return true;
}

void FSubsystemModuleWatcher::OnCompiledInUObjectsRemoved(TConstArrayView<UPackage*> InPackages)
{
	check(IsInGameThread());

	for (auto It = GlobalSubsystemModuleMap.CreateIterator(); It; ++It)
	{
		It->Value.RemoveAll([InPackages](UClass* SubsystemClass)
		{
			return InPackages.Contains(SubsystemClass->GetOuterUPackage());
		});

		if (It->Value.IsEmpty())
		{
			It.RemoveCurrent();
		}
	}
}

void FSubsystemModuleWatcher::AddClassesForModule(const FName& InModuleName)
{
	//non-thread-safe use of Global lists, must be from GameThread:
	check(IsInGameThread());

	ensure(!GlobalSubsystemModuleMap.Contains(InModuleName));

	// Find all class packages for this module
	const TArray<UPackage*> ClassPackages = GetScriptPackagesFromModuleNames(MakeConstArrayView(&InModuleName, 1));
	if (ClassPackages.IsEmpty())
	{
		return;
	}

	TArray<UClass*> SubsystemClasses;
	for (const UPackage* ClassPackage : ClassPackages)
	{
		TArray<UObject*> PackageObjects;
		GetObjectsWithPackage(ClassPackage, PackageObjects, EGetObjectsFlags::None);
		for (UObject* Object : PackageObjects)
		{
			UClass* const CurrentClass = Cast<UClass>(Object);
			if (CurrentClass && !CurrentClass->HasAllClassFlags(CLASS_Abstract) && CurrentClass->IsChildOf(USubsystem::StaticClass()))
			{
				// The packages include the one named after the module's plugin, whose classes can belong to a sibling
				// module that has not started. Where a collection would not create such a subsystem when it initializes,
				// it is not created here either: that module's own event adds it.
				const bool bRequireLoadedModule = GRequireLoadedModuleForAllSubsystems || CurrentClass->GetDefaultObject<USubsystem>()->ShouldRequireModuleLoadedForCreation();
				if (IsSubsystemClassAvailable(CurrentClass, bRequireLoadedModule))
				{
					SubsystemClasses.AddUnique(CurrentClass);
				}
			}
		}
	}
	FSubsystemCollectionBase::AddAllInstances(SubsystemClasses);

	if (SubsystemClasses.Num() > 0)
	{
		GlobalSubsystemModuleMap.Add(InModuleName, MoveTemp(SubsystemClasses));
	}
}

void FSubsystemModuleWatcher::RemoveClassesForModule(const FName& InModuleName)
{
	//non-thread-safe use of Global lists, must be from GameThread:
	check(IsInGameThread());

	TArray<UClass*>* SubsystemClasses = GlobalSubsystemModuleMap.Find(InModuleName);
	if (SubsystemClasses)
	{
		for (UClass* SubsystemClass : *SubsystemClasses)
		{
			FSubsystemCollectionBase::RemoveAllInstances(MakeArrayView(&SubsystemClass, 1));
		}
		GlobalSubsystemModuleMap.Remove(InModuleName);
	}
}
