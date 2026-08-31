// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/TypeManager.h"
#include "Mass/EntityManager.h"
#include "Mass/ModuleElementLedger.h"
#include "ModuleElementLedgerImpl.h"
#include "MassSystem.h"
#include "Mass/TestableEnsures.h"
#include "Mass/EntityElementTypes.h"
#include "Mass/EntityRelations.h"
#include "HAL/CriticalSection.h"
#include "Misc/MTAccessDetector.h"
#include "Misc/ScopeLock.h"
#include "UObject/Package.h"


namespace UE::Mass
{
	namespace Private
	{
		struct FStaticTypeEntry
		{
			FTypeInfo TypeInfo;
			int32 RefCount = 0;
		};

		struct FStaticTypeRegistry
		{
			TMap<TObjectKey<const UStruct>, FStaticTypeEntry> Map;
			UE_MT_DECLARE_RW_ACCESS_DETECTOR(MTAccessDetector);
		};

		/** Static registry of types that should be registered into every FTypeManager instance during RegisterBuiltInTypes(). */
		FStaticTypeRegistry& GetStaticTypeRegistry()
		{
			static FStaticTypeRegistry Registry;
			return Registry;
		}

		TObjectKey<const UStruct> AddToStaticRegistry(TNotNull<const UStruct*> InType, FTypeInfo&& TypeInfo)
		{
			TObjectKey<const UStruct> TypeKey(InType);

			FStaticTypeRegistry& Registry = GetStaticTypeRegistry();
			UE_MT_SCOPED_WRITE_ACCESS(Registry.MTAccessDetector);

			FStaticTypeEntry* Existing = Registry.Map.Find(TypeKey);
			if (Existing)
			{
				++Existing->RefCount;
			}
			else
			{
				Registry.Map.Add(TypeKey, FStaticTypeEntry{ MoveTemp(TypeInfo), 1 });
			}
			return TypeKey;
		}

		void UnregisterStaticTypeInternal(TObjectKey<const UStruct> TypeKey)
		{
			FStaticTypeRegistry& Registry = GetStaticTypeRegistry();
			UE_MT_SCOPED_WRITE_ACCESS(Registry.MTAccessDetector);

			FStaticTypeEntry* Entry = Registry.Map.Find(TypeKey);
			if (Entry && --Entry->RefCount <= 0)
			{
				Registry.Map.Remove(TypeKey);
			}
		}

		/**
		 * Registers the module-unload participant that, at the TypeInvalidation stage, drops static type
		 * registrations of unloading packages - covering registrants whose RAII handle lives in a static and so
		 * never runs its destructor in a merged-modules unload. An entry already dead at sweep time is dropped
		 * too. Same re-attempt semantics as EnsureSystemTypeUnloadParticipant, registered alongside it from
		 * RegisterBuiltInTypes.
		 */
		void EnsureStaticTypeRegistryUnloadParticipant()
		{
			// locked check-then-register: keeps the retry-after-rejection semantics without giving up the
			// exactly-once guarantee a plain magic static had
			static FCriticalSection LatchCS;
			static FModuleUnloadParticipantHandle Handle;
			UE::TScopeLock ScopeLock(LatchCS);
			// generation-checked, not just IsValid: a handle stranded by a ledger retire/revive cycle stops passing
			// the currency check, and the re-registration below is what brings the participant back after a revival
			if (ModuleElementLedger::IsParticipantRegistrationCurrent(Handle))
			{
				return;
			}
			// once the OnPreExit retirement has landed there is nothing to re-register with: the attempt would only
			// revive-and-ensure a husk, on every call
			if (FModuleElementLedger::IsRetiredAtExit())
			{
				return;
			}
			Handle.Reset();
			Handle = ModuleElementLedger::RegisterUnloadParticipant(
				[](const EModuleUnloadStage Stage, const FModuleUnloadContext& Context)
				{
					if (Stage != EModuleUnloadStage::TypeInvalidation)
					{
						return;
					}

					FStaticTypeRegistry& Registry = GetStaticTypeRegistry();
					UE_MT_SCOPED_WRITE_ACCESS(Registry.MTAccessDetector);
					int32 NumRemoved = 0;
					for (TMap<TObjectKey<const UStruct>, FStaticTypeEntry>::TIterator It = Registry.Map.CreateIterator(); It; ++It)
					{
						const UStruct* Type = It->Key.ResolveObjectPtr();
						if (Type == nullptr || Context.IsUnloading(Type->GetPackage()->GetFName()))
						{
							It.RemoveCurrent();
							++NumRemoved;
						}
					}
					if (NumRemoved > 0)
					{
						UE_LOGF(LogMass, Log, "%s: removed %d static type registration(s) of unloading packages"
							, __FUNCTION__, NumRemoved);
					}
				}
				, TEXT("MassStaticTypeRegistry"));
		}

		/**
		 * Process-global registry of dynamically created FMassSystem wrapper structs, keyed by subsystem class.
		 * FMassSystemBitSet's index space is process-wide and requirement bitsets routinely outlive a single
		 * FTypeManager, so a collected wrapper would leave a permanently dead bitset index behind; wrappers are
		 * therefore shared by all FTypeManager instances and stay rooted for the process lifetime. The registry
		 * grows by one entry per distinct UClass seen without a static wrapper, reinstanced classes included -
		 * accepted growth for a transitional mechanism. Game-thread-only access, like the type registration code
		 * that reaches it.
		 */
		TMap<TObjectKey<const UClass>, UScriptStruct*>& GetDynamicSystemWrappers()
		{
			static TMap<TObjectKey<const UClass>, UScriptStruct*> Registry;
			return Registry;
		}
	} // namespace Private

	//-----------------------------------------------------------------------------
	// FTypeHandle
	//-----------------------------------------------------------------------------
	FTypeHandle::FTypeHandle(TObjectKey<const UStruct> InTypeKey)
		: TypeKey(InTypeKey)
	{

	}

	//-----------------------------------------------------------------------------
	// FSystemTypeTraits
	//-----------------------------------------------------------------------------
	FSystemTypeTraits FSystemTypeTraits::Make(TNotNull<UClass*> SubsystemClass)
	{
		FSystemTypeTraits Traits;
		// we don't know anything about the system, so we're making the safe choice
		Traits.bGameThreadOnly = true;
		Traits.bThreadSafeWrite = false;

		Traits.SubsystemClass = SubsystemClass;
		// leaving Traits.SystemStruct empty - will be filled during registration

		return Traits;
	}

	//-----------------------------------------------------------------------------
	// FTypeManager
	//-----------------------------------------------------------------------------
	FTypeManager::FOnRegisterBuiltInTypes FTypeManager::OnRegisterBuiltInTypes;

	FTypeManager::FTypeManager(FMassEntityManager& InEntityManager)
		: OuterEntityManager(InEntityManager)
	{
	}

	FTypeManager::~FTypeManager()
	{
		ModuleElementLedger::UnregisterUnloadParticipant(InstanceUnloadParticipantHandle);
	}

	const UScriptStruct* FTypeManager::GetOrCreateGenericSystemWrapper(TNotNull<const UClass*> SubsystemClass, FSystemTypeTraits& OutSystemTraits)
	{
		// Can create a UObject (NewObject/AddToRoot) and mutate the process-global wrapper registry, so it must run
		// on the game thread. Type registration (and the deferred requirement-resolution path that reaches here) is
		// game-thread only.
		check(IsInGameThread());

		// Check if this manager has already resolved a wrapper for this subsystem class
		if (const UScriptStruct* ExistingWrapper = FindSystemStructForSubsystem(static_cast<const UClass*>(SubsystemClass)))
		{
			OutSystemTraits.SystemStruct = ExistingWrapper;
			OutSystemTraits.SubsystemClass = SubsystemClass;
			return ExistingWrapper;
		}

		// Wrappers are shared by all FTypeManager instances and never released - see GetDynamicSystemWrappers.
		// No reference into the map is cached across the object-creation calls below: they go through engine code
		// that could re-enter the registry and rehash it.
		UScriptStruct* Wrapper = UE::Mass::Private::GetDynamicSystemWrappers().FindRef(SubsystemClass);
		if (Wrapper == nullptr)
		{
			// Strip the 'U' prefix from the class name for the wrapper name
			FString ClassName = SubsystemClass->GetName();
			if (ClassName.StartsWith(TEXT("U")))
			{
				ClassName.RightChopInline(1);
			}

			// MakeUniqueObjectName guards against distinct subsystem classes sharing a short name - reusing an
			// existing object's name would make NewObject reconstruct that object in place rather than create
			// a new one.
			const FName WrapperName = MakeUniqueObjectName(GetTransientPackageAsObject(), UScriptStruct::StaticClass()
				, FName(*FString::Printf(TEXT("FGenericSystemWrapper_%s"), *ClassName)));

			Wrapper = NewObject<UScriptStruct>(GetTransientPackageAsObject()
				, WrapperName, RF_Public | RF_Transient
			);
			Wrapper->SetSuperStruct(FGenericSystemWrapper::StaticStruct());
			// Nothing links a fabricated struct for us. Linking computes size and alignment, builds the property
			// chains and marks the C++ struct ops as resolved, which UScriptStruct's accessors assert on. Wrappers
			// are only ever used as type keys, but they stay rooted for the lifetime of the process where generic
			// UScriptStruct code can encounter them.
			Wrapper->StaticLink(/*bRelinkExistingProperties=*/true);
			Wrapper->AddToRoot();
			UE::Mass::Private::GetDynamicSystemWrappers().Add(SubsystemClass, Wrapper);

			UE_LOGF(LogMass, Verbose, "Created dynamic FMassSystem wrapper '%ls' for subsystem %ls"
				, *WrapperName.ToString(), *SubsystemClass->GetName());
		}

		OutSystemTraits.SystemStruct = Wrapper;
		OutSystemTraits.SubsystemClass = SubsystemClass;

		return Wrapper;
	}

	void FTypeManager::RegisterBuiltInTypes()
	{
		if (!ensureMsgf(!bBuiltInTypesRegistered, TEXT("%hs: built-in types already registered!"), __FUNCTION__))
		{
			return;
		}

		// Drain statically registered types first, so delegate handlers can see/override them.
		// We copy rather than move because the static registry is shared across all instances.
		UE::Mass::Private::FStaticTypeRegistry& Registry = UE::Mass::Private::GetStaticTypeRegistry();
		UE_MT_SCOPED_READ_ACCESS(Registry.MTAccessDetector);

		for (TPair<TObjectKey<const UStruct>, UE::Mass::Private::FStaticTypeEntry>& Pair : Registry.Map)
		{
			const UStruct* ResolvedType = Pair.Key.ResolveObjectPtr();
			if (ensureMsgf(ResolvedType, TEXT("Static type registration references a stale UStruct pointer")))
			{
				FTypeInfo TypeInfoCopy = Pair.Value.TypeInfo;
				RegisterTypeInternal(ResolvedType, MoveTemp(TypeInfoCopy));
			}
		}

		// The wrapper drain below is what puts this manager's subsystem types into FMassSystemBitSet, so the
		// participant that invalidates those indices on module unload has to be in place first. Both registrations
		// are process-wide no-ops after the first manager through here succeeds.
		UE::Mass::EnsureSystemTypeUnloadParticipant();
		UE::Mass::Private::EnsureStaticTypeRegistryUnloadParticipant();

		// this manager's own sweep: prunes the per-manager type state at TypeInvalidation
		if (ModuleElementLedger::IsParticipantRegistrationCurrent(InstanceUnloadParticipantHandle) == false)
		{
			InstanceUnloadParticipantHandle.Reset();
			InstanceUnloadParticipantHandle = ModuleElementLedger::RegisterUnloadParticipant(
				[this](const EModuleUnloadStage Stage, const FModuleUnloadContext& Context)
				{
					if (Stage == EModuleUnloadStage::TypeInvalidation)
					{
						OnModulePackagesUnloaded(Context);
					}
				}
				, TEXT("MassTypeManagerInstance"));
		}

		// Register static subsystem wrappers (declared via UE_DECLARE_MASS_SUBSYSTEM_WRAPPER) with their
		// explicit FMassSystem wrapper struct, so the subsystem resolves to the static wrapper rather than
		// a generic one created on the fly - no per-subsystem OverrideSubsystemTraits<T>() call required.
		for (const UE::Mass::FStaticSubsystemWrapperEntry& Entry : UE::Mass::GetStaticSubsystemWrappers())
		{
			const UClass* const SubsystemClass = Entry.SubsystemClassKey.ResolveObjectPtr();
			const UScriptStruct* const WrapperStruct = Entry.WrapperStructKey.ResolveObjectPtr();
			if (ensureMsgf(SubsystemClass && WrapperStruct
				, TEXT("Static subsystem wrapper registration references a stale type - its module was unloaded without a ledger sweep")))
			{
				FSystemTypeTraits Traits;
				Traits.SubsystemClass = SubsystemClass;
				Traits.SystemStruct = WrapperStruct;
				Traits.bGameThreadOnly = Entry.bGameThreadOnly;
				Traits.bThreadSafeWrite = Entry.bThreadSafeWrite;
				RegisterType(SubsystemClass, MoveTemp(Traits));
			}
		}

		OnRegisterBuiltInTypes.Broadcast(*this);
		bBuiltInTypesRegistered = true;
	}

	void FTypeManager::OnModulePackagesUnloaded(const UE::Mass::FModuleUnloadContext& Context)
	{
		check(IsInGameThread());

		// Shared by both paths below. A key resolving null marks a type that died outside any sweep. A subsystem
		// entry also dies with its trait payload: the wrapper struct need not live in the key class's package (a
		// game module can declare the wrapper for an engine subsystem), and this map is the sole class-to-wrapper
		// source, so a surviving entry with a dying SystemStruct would hand the dangling struct out through
		// FindSystemStructForSubsystem.
		const auto ShouldDropEntry = [&Context](const FTypeHandle& TypeHandle, const FTypeInfo& TypeInfo)
		{
			const UStruct* Type = TypeHandle.TypeKey.ResolveObjectPtr();
			if (Type == nullptr || Context.IsUnloading(Type->GetPackage()->GetFName()))
			{
				return true;
			}
			if (const FSystemTypeTraits* SystemTraits = TypeInfo.GetAsSystemTraits())
			{
				return (SystemTraits->SystemStruct && Context.IsUnloading(SystemTraits->SystemStruct->GetPackage()->GetFName()))
					|| (SystemTraits->SubsystemClass && Context.IsUnloading(SystemTraits->SubsystemClass->GetPackage()->GetFName()));
			}
			// Same cross-package hazard as the system traits, scoped to the relation's identity types - the tag
			// (the key), the fragment, the role elements. The observer-class members are deliberately not tested:
			// they are optional, weak, and null-guarded at spawn, so a dead observer class degrades that relation's
			// lifecycle handling rather than dangling - not worth dropping the whole registration over.
			if (const FRelationTypeTraits* RelationTraits = TypeInfo.GetAsRelationTraits())
			{
				if (Context.IsUnloading(RelationTraits->RelationFragmentType->GetPackage()->GetFName()))
				{
					return true;
				}
				for (const FRoleTraits& Role : RelationTraits->RoleTraits)
				{
					if (Role.Element && Context.IsUnloading(Role.Element->GetPackage()->GetFName()))
					{
						return true;
					}
				}
			}
			return false;
		};

		int32 NumRemoved = 0;
		if (Context.bAffectedSetsComplete)
		{
			// Element entries are keyed on the struct itself, so the context's affected set removes them
			// directly. Subsystem and relation entries can hold payload types from packages other than their
			// key's, so those come from this manager's own partitions. The targeted path forgoes the conservative
			// scan's collection of element keys that died outside any sweep; those persist until a conservative
			// pass happens to run.
			for (const UScriptStruct* ElementStruct : Context.AffectedElementStructs)
			{
				const FTypeHandle ElementHandle{ TObjectKey<const UStruct>(ElementStruct) };
				if (TypeDataMap.Remove(ElementHandle) > 0)
				{
					RelationTypes.Remove(ElementHandle);
					++NumRemoved;
				}
			}
			for (TSet<FTypeHandle>::TIterator It = SubsystemTypes.CreateIterator(); It; ++It)
			{
				const FTypeInfo* TypeInfo = TypeDataMap.Find(*It);
				if (TypeInfo == nullptr || ShouldDropEntry(*It, *TypeInfo))
				{
					TypeDataMap.Remove(*It);
					It.RemoveCurrent();
					++NumRemoved;
				}
			}
			for (TSet<FTypeHandle>::TIterator It = RelationTypes.CreateIterator(); It; ++It)
			{
				const FTypeInfo* TypeInfo = TypeDataMap.Find(*It);
				if (TypeInfo == nullptr || ShouldDropEntry(*It, *TypeInfo))
				{
					TypeDataMap.Remove(*It);
					It.RemoveCurrent();
					++NumRemoved;
				}
			}
		}
		else
		{
			// conservative pass: an unseen package or a lost record entry means the sets are missing exactly the
			// types this sweep is for, so every entry gets the package-name test
			for (TMap<FTypeHandle, FTypeInfo>::TIterator It = TypeDataMap.CreateIterator(); It; ++It)
			{
				if (ShouldDropEntry(It->Key, It->Value))
				{
					SubsystemTypes.Remove(It->Key);
					RelationTypes.Remove(It->Key);
					It.RemoveCurrent();
					++NumRemoved;
				}
			}
		}

		// Wrapper -> class translations with either side dying - one entry per wrapped subsystem, so this scan is
		// small on both paths. The raw pointers in play (the map's class values, the trait payloads above) are
		// dereferenceable only because of this function's caller contract: it runs during the unload broadcast,
		// before the engine-side object removal, and it has run for every unload since this manager's first entry
		// was added - a broadcast this manager missed leaves stale pointers no later sweep can safely inspect.
		for (TMap<TObjectKey<const UScriptStruct>, const UClass*>::TIterator It = SystemToSubsystemMap.CreateIterator(); It; ++It)
		{
			const UScriptStruct* SystemStruct = It->Key.ResolveObjectPtr();
			// null values cannot enter through FixUpAndRegisterTraits (check'd) but are removable rather than
			// dereferenced, since the check compiles out in Shipping and Test
			if (SystemStruct == nullptr || It->Value == nullptr
				|| Context.IsUnloading(SystemStruct->GetPackage()->GetFName())
				|| Context.IsUnloading(It->Value->GetPackage()->GetFName()))
			{
				It.RemoveCurrent();
				++NumRemoved;
			}
		}

		if (NumRemoved > 0)
		{
			UE_LOGF(LogMass, Log, "%s: dropped %d type registration(s) of unloading packages", __FUNCTION__, NumRemoved);
		}
	}

	void FTypeManager::FixUpAndRegisterTraits(FTypeHandle TypeHandle, FTypeInfo& TypeInfo)
	{
		// @todo this should be handled by a static function in FSystemTypeTraits, and other types
		if (TypeInfo.Traits.IsType<FSystemTypeTraits>())
		{
			FSystemTypeTraits& SysTraits = TypeInfo.Traits.Get<FSystemTypeTraits>();
			check(SysTraits.SubsystemClass);
			if (SysTraits.SystemStruct == nullptr)
			{
				// No static FMassSystem_Xxx wrapper defined - create a dynamic one on the fly
				GetOrCreateGenericSystemWrapper(SysTraits.SubsystemClass, SysTraits);
			}
			check(SysTraits.SystemStruct);
			SystemToSubsystemMap.Add(SysTraits.SystemStruct, SysTraits.SubsystemClass);

			SubsystemTypes.Add(TypeHandle);
		}
		else if (TypeInfo.Traits.IsType<FRelationTypeTraits>())
		{
			RelationTypes.Add(TypeHandle);
		}
	}

	FTypeHandle FTypeManager::RegisterTypeInternal(TNotNull<const UStruct*> InType, FTypeInfo&& TypeInfo)
	{
		FTypeHandle TypeHandle(InType);

		FixUpAndRegisterTraits(TypeHandle, TypeInfo);

		FTypeInfo* ExistingData = TypeDataMap.Find(TypeHandle);
		if (LIKELY(ExistingData == nullptr))
		{
			TypeDataMap.Add(TypeHandle, MoveTemp(TypeInfo));
		}
		else
		{
			// Re-registration is expected - a subclass overriding data its super registered, or a
			// GameFeaturePlugin activating a second time - and the new data wins in both cases. Matching new
			// against old type info is not an option: FRelationTypeTraits holds a TFunction and does not support
			// operator==.

			bool bWasSubsystem = ExistingData->Traits.IsType<FSystemTypeTraits>();
			bool bIsSubsystem = TypeInfo.Traits.IsType<FSystemTypeTraits>();
			ensureAlways(bWasSubsystem == bIsSubsystem);

			UE_LOGF(LogMass, Verbose, "Re-registering type: %ls", *InType->GetName());

			// The new traits may resolve to a different FMassSystem wrapper (a dynamic wrapper replaced by the
			// static one). The old wrapper's SystemToSubsystemMap entry is kept: requirement bitsets resolved
			// before this re-registration still hold its FMassSystemBitSet index and rely on that entry to
			// translate it back to the subsystem class. The wrapper struct itself stays alive too - see
			// UE::Mass::Private::GetDynamicSystemWrappers.

			*ExistingData = MoveTemp(TypeInfo);
		}

		return TypeHandle;
	}

	FTypeHandle FTypeManager::RegisterType(TNotNull<const UStruct*> InType, FSystemTypeTraits&& TypeTraits)
	{
		FTypeInfo TypeInfo;
		TypeInfo.TypeName = InType->GetFName();
		TypeInfo.Traits.Set<FSystemTypeTraits>(MoveTemp(TypeTraits));
		return RegisterTypeInternal(InType, MoveTemp(TypeInfo));
	}

	FTypeHandle FTypeManager::RegisterType(TNotNull<const UStruct*> InType, FSharedFragmentTypeTraits&& TypeTraits)
	{
		testableCheckfReturn(UE::Mass::IsA<FMassSharedFragment>(InType), return {}
			, "%ls is not a valid shared fragment type", *InType->GetName());

		FTypeInfo TypeInfo;
		TypeInfo.TypeName = InType->GetFName();
		TypeInfo.Traits.Set<FSharedFragmentTypeTraits>(MoveTemp(TypeTraits));
		return RegisterTypeInternal(InType, MoveTemp(TypeInfo));
	}

	FTypeHandle FTypeManager::RegisterType(FRelationTypeTraits&& TypeTraits)
	{
		TNotNull<const UScriptStruct*> InType = TypeTraits.GetRelationTagType();
		testableCheckfReturn(UE::Mass::IsA<FMassRelation>(InType), return {}
			, "%ls is not a valid relation type", *InType->GetName());

		testableCheckfReturn(TypeTraits.RelationFragmentType->IsChildOf(FMassRelationFragment::StaticStruct()), return {}
			, "%ls is not a valid TypeTraits.RelationFragmentType, needs to derive from FMassRelationFragment"
			, *TypeTraits.RelationFragmentType->GetName());

		if (TypeTraits.RelationName.IsNone())
		{
			TypeTraits.RelationName = InType->GetFName();
			TypeTraits.SetDebugInFix(TypeTraits.RelationName.ToString());
		}

		FTypeInfo* ExistingData = TypeDataMap.Find(FTypeHandle(InType));

		if (!testableEnsureMsgf(bBuiltInTypesRegistered == false || ExistingData == nullptr
			, "Modifying relationship after registration done is not supported"))
		{
			return {};
		}

		FTypeInfo TypeInfo;
		TypeInfo.TypeName = InType->GetFName();
		if (TypeTraits.RegisteredGroupType.IsValid() == false)
		{
			TypeTraits.RegisteredGroupType = OuterEntityManager.FindOrAddArchetypeGroupType(TypeTraits.RelationName);
		}
		TypeInfo.Traits.Set<FRelationTypeTraits>(MoveTemp(TypeTraits));

		const FTypeHandle RegisteredTypeHandle = RegisterTypeInternal(InType, MoveTemp(TypeInfo));
		if (RegisteredTypeHandle.IsValid())
		{
			if (bBuiltInTypesRegistered)
			{
				// if the built-in types are already registered we need to notify the entity manager that there's a new
				// relation type, that might require additional handling (like creation of appropriate entity destruction observers)
				// Note that we don't call this during built-in types registration to give project-specific code a chance
				// to override type traits before the entity manager handles the registered types.
				OuterEntityManager.OnNewTypeRegistered(RegisteredTypeHandle);
			}
		}

		return RegisteredTypeHandle;
	}

	FTypeHandle FTypeManager::GetRelationTypeHandle(const TNotNull<const UScriptStruct*> RelationOrElementType) const
	{
		const bool bValidRelationshipType = UE::Mass::IsA<FMassRelation>(RelationOrElementType);
		ensureMsgf(bValidRelationshipType, TEXT("%s is not a valid relationship type"), *RelationOrElementType->GetName());

		return UE::Mass::IsA<FMassRelation>(RelationOrElementType)
			? FTypeHandle(RelationOrElementType)
			: FTypeHandle();
	}

	bool FTypeManager::IsValidRelationType(const TNotNull<const UScriptStruct*> RelationOrElementType) const
	{
		return UE::Mass::IsA<FMassRelation>(RelationOrElementType) && TypeDataMap.Contains(FTypeHandle(RelationOrElementType));
	}

	//-----------------------------------------------------------------------------
	// FStaticTypeRegistrationHandle
	//-----------------------------------------------------------------------------
	FTypeManager::FStaticTypeRegistrationHandle::~FStaticTypeRegistrationHandle()
	{
		if (IsValid())
		{
			UE::Mass::Private::UnregisterStaticTypeInternal(this->RegisteredType);
			this->RegisteredType = TObjectKey<const UStruct>();
		}
	}

	FTypeManager::FStaticTypeRegistrationHandle::FStaticTypeRegistrationHandle(FStaticTypeRegistrationHandle&& InOther)
		: RegisteredType(InOther.RegisteredType)
	{
		InOther.RegisteredType = TObjectKey<const UStruct>();
	}

	FTypeManager::FStaticTypeRegistrationHandle& FTypeManager::FStaticTypeRegistrationHandle::operator=(FStaticTypeRegistrationHandle&& InOther)
	{
		if (this != &InOther)
		{
			if (IsValid())
			{
				UE::Mass::Private::UnregisterStaticTypeInternal(this->RegisteredType);
			}
			this->RegisteredType = InOther.RegisteredType;
			InOther.RegisteredType = TObjectKey<const UStruct>();
		}
		return *this;
	}

	//-----------------------------------------------------------------------------
	// Static type registration (handle-based)
	//-----------------------------------------------------------------------------
	FTypeManager::FStaticTypeRegistrationHandle FTypeManager::RegisterStaticType(TNotNull<const UStruct*> InType, FSystemTypeTraits&& TypeTraits)
	{
		FTypeInfo TypeInfo;
		TypeInfo.TypeName = InType->GetFName();
		TypeInfo.Traits.Set<FSystemTypeTraits>(MoveTemp(TypeTraits));

		FStaticTypeRegistrationHandle Handle;
		Handle.RegisteredType = UE::Mass::Private::AddToStaticRegistry(InType, MoveTemp(TypeInfo));
		return Handle;
	}

	FTypeManager::FStaticTypeRegistrationHandle FTypeManager::RegisterStaticType(TNotNull<const UStruct*> InType, FSharedFragmentTypeTraits&& TypeTraits)
	{
		if (!ensureMsgf(UE::Mass::IsA<FMassSharedFragment>(InType), TEXT("%s is not a valid shared fragment type"), *InType->GetName()))
		{
			return FStaticTypeRegistrationHandle();
		}

		FTypeInfo TypeInfo;
		TypeInfo.TypeName = InType->GetFName();
		TypeInfo.Traits.Set<FSharedFragmentTypeTraits>(MoveTemp(TypeTraits));

		FStaticTypeRegistrationHandle Handle;
		Handle.RegisteredType = UE::Mass::Private::AddToStaticRegistry(InType, MoveTemp(TypeInfo));
		return Handle;
	}

} // namespace UE::Mass
