// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassTypeManager.h"
#include "MassEntityManager.h"
#include "MassSystem.h"
#include "Mass/TestableEnsures.h"
#include "Mass/EntityElementTypes.h"
#include "MassEntityRelations.h"
#include "Misc/CoreDelegates.h"
#include "Misc/MTAccessDetector.h"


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
		for (TWeakObjectPtr<UScriptStruct>& DynamicStruct : DynamicSystemWrappers)
		{
			if (DynamicStruct.IsValid())
			{
				DynamicStruct->RemoveFromRoot();
			}
		}
		DynamicSystemWrappers.Empty();
	}

	const UScriptStruct* FTypeManager::GetOrCreateGenericSystemWrapper(TNotNull<const UClass*> SubsystemClass, FSystemTypeTraits& OutSystemTraits)
	{
		// Creates a UObject (NewObject/AddToRoot) and mutates the dynamic-wrapper list, so it must run on the game
		// thread. Type registration (and the deferred requirement-resolution path that reaches here) is game-thread only.
		check(IsInGameThread());

		// Note: dynamic wrappers are per-FTypeManager instance. Two FMassEntityManagers creating wrappers
		// for the same subsystem will get different UScriptStruct pointers, leading to different
		// FMassSystemBitSet indices. This is acceptable because:
		//   1. The static wrapper path (UE_DECLARE_MASS_SUBSYSTEM_WRAPPER) is the canonical solution
		//      and avoids this entirely by using a single shared USTRUCT.
		//   2. Dynamic wrappers are a transitional mechanism for subsystems that haven't migrated yet.
		//   3. Multi-manager scenarios are rare (mostly the static dummy context and dependency solver
		//      temporaries), and those don't share bitset indices across managers.

		// Check if we already created a wrapper for this subsystem class
		if (const UScriptStruct* ExistingWrapper = FindSystemStructForSubsystem(static_cast<const UClass*>(SubsystemClass)))
		{
			OutSystemTraits.SystemStruct = ExistingWrapper;
			OutSystemTraits.SubsystemClass = SubsystemClass;
			return ExistingWrapper;
		}

		// Strip the 'U' prefix from the class name for the wrapper name
		FString ClassName = SubsystemClass->GetName();
		if (ClassName.StartsWith(TEXT("U")))
		{
			ClassName.RightChopInline(1);
		}

		const FName WrapperName(*FString::Printf(TEXT("FGenericSystemWrapper_%s"), *ClassName));

		UScriptStruct* NewStruct = NewObject<UScriptStruct>(
			UScriptStruct::StaticClass(),
			WrapperName,
			RF_Public | RF_Transient
		);
		NewStruct->SetSuperStruct(FGenericSystemWrapper::StaticStruct());
		NewStruct->AddToRoot();

		DynamicSystemWrappers.Add(NewStruct);

		OutSystemTraits.SystemStruct = NewStruct;
		OutSystemTraits.SubsystemClass = SubsystemClass;

		UE_LOG(LogMass, Verbose, TEXT("Created dynamic FMassSystem wrapper '%s' for subsystem %s"),
			*WrapperName.ToString(), *SubsystemClass->GetName());

		return NewStruct;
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

		// Register static subsystem wrappers (declared via UE_DECLARE_MASS_SUBSYSTEM_WRAPPER) with their
		// explicit FMassSystem wrapper struct, so the subsystem resolves to the static wrapper rather than
		// a generic one created on the fly - no per-subsystem OverrideSubsystemTraits<T>() call required.
		for (const UE::Mass::FStaticSubsystemWrapperEntry& Entry : UE::Mass::GetStaticSubsystemWrappers())
		{
			UClass* const SubsystemClass = Entry.GetSubsystemClass ? Entry.GetSubsystemClass() : nullptr;
			UScriptStruct* const WrapperStruct = Entry.GetWrapperStruct ? Entry.GetWrapperStruct() : nullptr;
			if (ensureMsgf(SubsystemClass && WrapperStruct, TEXT("Static subsystem wrapper registration has null class or wrapper")))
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
			SubsystemToSystemMap.Add(SysTraits.SubsystemClass, SysTraits.SystemStruct);

			SubsystemTypes.Add(TypeHandle);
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
			// We're registering the same type multiple times. There are multiple cases where this can happen:
			//
			// * The most common occurrence of this will be with already registered subsystems' subclasses. The
			//   subclasses can change the data registered on their behalf by the super class, but most of the time that
			//   won't be necessary. We assume the new data is more up-to-date and overwrite the existing data.
			//
			// * A GameFeaturePlugin is activating for a second time (e.g. activate > deactivate > activate). In this
			//   case we always allow the duplicate registration and overwrite the existing data.
			//
			// In theory we should ensure that the new type info matches the old type info (for the second case only),
			// but FRelationTypeTraits contains a TFunction and does not support operator==.

			bool bWasSubsystem = ExistingData->Traits.IsType<FSystemTypeTraits>();
			bool bIsSubsystem = TypeInfo.Traits.IsType<FSystemTypeTraits>();
			ensureAlways(bWasSubsystem == bIsSubsystem);

			UE_LOG(LogMass, Verbose, TEXT("Re-registering type: %s"), *InType->GetName());

			if (TypeInfo.Traits.IsType<FSystemTypeTraits>())
			{
				// The new traits may resolve to a different FMassSystem wrapper than the previous registration
				// (e.g. a dynamic wrapper getting replaced by the static one). FixUpAndRegisterTraits above already
				// overwrote SubsystemToSystemMap[SubsystemClass] with the new wrapper, so only the now-stale
				// reverse entry (keyed on the OLD wrapper struct) needs removing here. Removing by SubsystemClass
				// would delete the entry FixUpAndRegisterTraits just wrote, leaving the subsystem unresolvable.
				if (ExistingData->Traits.Get<FSystemTypeTraits>().SystemStruct != TypeInfo.Traits.Get<FSystemTypeTraits>().SystemStruct)
				{
					const UScriptStruct* OldSystemStruct = ExistingData->Traits.Get<FSystemTypeTraits>().SystemStruct;
					SystemToSubsystemMap.Remove(OldSystemStruct);

					// If the superseded wrapper was a dynamically created one, it's now unreferenced - drop it from
					// the root set and our tracking array so it can be GC'd rather than leaking until ~FTypeManager.
					const int32 DynamicIndex = DynamicSystemWrappers.IndexOfByPredicate(
						[OldSystemStruct](const TWeakObjectPtr<UScriptStruct>& Wrapper) { return Wrapper.Get() == OldSystemStruct; });
					if (DynamicIndex != INDEX_NONE)
					{
						if (UScriptStruct* OldDynamicStruct = DynamicSystemWrappers[DynamicIndex].Get())
						{
							OldDynamicStruct->RemoveFromRoot();
						}
						DynamicSystemWrappers.RemoveAtSwap(DynamicIndex);
					}
				}
			}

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
		testableCheckfReturn(UE::Mass::IsA<FMassSharedFragment>(InType), {}
			, TEXT("%s is not a valid shared fragment type"), *InType->GetName());

		FTypeInfo TypeInfo;
		TypeInfo.TypeName = InType->GetFName();
		TypeInfo.Traits.Set<FSharedFragmentTypeTraits>(MoveTemp(TypeTraits));
		return RegisterTypeInternal(InType, MoveTemp(TypeInfo));
	}

	FTypeHandle FTypeManager::RegisterType(FRelationTypeTraits&& TypeTraits)
	{
		TNotNull<const UScriptStruct*> InType = TypeTraits.GetRelationTagType();
		testableCheckfReturn(UE::Mass::IsA<FMassRelation>(InType), return {}
			, TEXT("%s is not a valid relation type"), *InType->GetName());

		testableCheckfReturn(TypeTraits.RelationFragmentType->IsChildOf(FMassRelationFragment::StaticStruct()), return {}
			, TEXT("%s is not a valid TypeTraits.RelationFragmentType, needs to derive from FMassRelationFragment")
			, *TypeTraits.RelationFragmentType->GetName());

		if (TypeTraits.RelationName.IsNone())
		{
			TypeTraits.RelationName = InType->GetFName();
			TypeTraits.SetDebugInFix(TypeTraits.RelationName.ToString());
		}

		FTypeInfo* ExistingData = TypeDataMap.Find(FTypeHandle(InType));

		if (!testableEnsureMsgf(bBuiltInTypesRegistered == false || ExistingData == nullptr
			, TEXT("Modifying relationship after registration done is not supported")))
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
