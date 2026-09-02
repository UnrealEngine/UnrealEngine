// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/ObserverManager.h"
#include "Mass/EntityManager.h"
#include "Mass/ModuleElementLedger.h"
#include "Mass/Executor.h"
#include "Mass/ProcessingTypes.h"
#include "Mass/ObserverRegistry.h"
#include "Mass/Debugger.h"
#include "Mass/EntityCollection.h"
#include "Mass/ProcessingContext.h"
#include "Mass/ObserverNotificationTypes.h"
#include "Mass/ObserverProcessor.h"
#include "MassProcessingThreadMark.h"
#include "Misc/ScopeExit.h"
#include "MassLogging.h"


#include UE_INLINE_GENERATED_CPP_BY_NAME(ObserverManager)

namespace UE::Mass::ObserverManager
{
	namespace Tweakables
	{
		// Used as a template parameter for TInlineAllocator that we use when gathering UScriptStruct* of the observed types to process.
		constexpr int InlineAllocatorElementsForOverlapTypes = 8;
	} // namespace Tweakables

	bool bCoalesceBufferedNotifications = false;

	namespace Private
	{
		FAutoConsoleVariableRef ConsoleVariables[] =
		{
			FAutoConsoleVariableRef(TEXT("mass.observers.CoalesceBufferedNotifications"), bCoalesceBufferedNotifications
				, TEXT("If enabled, when buffering new notification we'll check if it's the same type as the previously stored one, and if so then merge the two."), ECVF_Default)
		};

		// a helper function to reduce code duplication in FMassObserverManager::Initialize
		template<typename TBitSet>
		void AddRegisteredObserverProcessorInstances(FMassEntityManager& EntityManager, const EProcessorExecutionFlags WorldExecutionFlags, UObject& Owner
			, const UMassObserverRegistry::FObserverClassesMap& RegisteredObserverTypes, TBitSet& InOutObservedBitSet, FMassObserversMap& Observers
			, TMap<const TSubclassOf<UMassProcessor>, UMassProcessor*>& InOutExistingProcessorsMap)
		{
			for (auto It : RegisteredObserverTypes)
			{
				const UObject* Type = It.Key.ResolveObjectPtr();

				if (Type == nullptr || It.Value.Num() == 0)
				{
					continue;
				}

				const UScriptStruct* StructType = CastChecked<const UScriptStruct>(Type);
				TArray<TObjectPtr<UMassProcessor>> ObserverProcessors;

				for (const FSoftClassPath& SoftProcessorClass : It.Value)
				{
					if (TSubclassOf<UMassProcessor> ProcessorClass = SoftProcessorClass.ResolveClass())
					{
						if (UMassProcessor** ExistingProcessor = InOutExistingProcessorsMap.Find(ProcessorClass))
						{
							ObserverProcessors.AddUnique(*ExistingProcessor);
						}
						else if (ProcessorClass->GetDefaultObject<UMassProcessor>()->ShouldExecute(&Owner, WorldExecutionFlags))
						{
							UMassProcessor* ObserverInstance = NewObject<UMassProcessor>(&Owner, ProcessorClass);
							ObserverProcessors.Add(ObserverInstance);
							InOutExistingProcessorsMap.Add(ProcessorClass, ObserverInstance);
						}
					}
				}

				if (ObserverProcessors.Num() > 0)
				{
					FMassRuntimePipeline& Pipeline = (*Observers).FindOrAdd(StructType);
					Pipeline.AppendProcessors(MoveTemp(ObserverProcessors));
					Pipeline.SortByExecutionPriority();
					Pipeline.Initialize(Owner, EntityManager.AsShared());

					InOutObservedBitSet.Add(StructType);
				}
			}
		};
	} // namespace Private

	struct FDeprecationHelper
	{
		/** determines which observed operation type the given HandlersContainerPtr implements */
		static EMassObservedOperation DetermineOperationType(const FMassObserversMap* HandlersContainerPtr, const FMassObserversMap* MapArray)
		{
			if (HandlersContainerPtr == &MapArray[static_cast<uint8>(EMassObservedOperation::AddElement)])
			{
				return EMassObservedOperation::AddElement;
			}
			if (HandlersContainerPtr == &MapArray[static_cast<uint8>(EMassObservedOperation::RemoveElement)])
			{
				return EMassObservedOperation::RemoveElement;
			}
			return EMassObservedOperation::MAX;
		};

		static void HandleSingleElement(TNotNull<FMassObserverManager*> ObserverManager, const UScriptStruct& ElementType, const FMassArchetypeEntityCollection& EntityCollection, const FMassObserversMap& HandlersContainer)
		{
			const EMassObservedOperation Operation = DetermineOperationType(&HandlersContainer, ObserverManager->EntityManager.GetObserverManager().ElementObservers);
			HandleSingleElement(ObserverManager, ElementType, EntityCollection, Operation);
		}

		static void HandleSingleElement(TNotNull<FMassObserverManager*> ObserverManager, const UScriptStruct& ElementType, const FMassArchetypeEntityCollection& EntityCollection, const EMassObservedOperation Operation)
		{
			checkSlow(Operation != EMassObservedOperation::MAX);

			const int32 OperationIndex = static_cast<int32>(Operation);
			const UScriptStruct* ElementTypePtr = &ElementType;

			UE::Mass::FProcessingContext ProcessingContext(ObserverManager->EntityManager);
			FMassObserverManager::HandleElementsImpl(ProcessingContext, MakeArrayView(&EntityCollection, 1)
				, {Operation, MakeArrayView(&ElementTypePtr, 1)}
				, ObserverManager->ElementObservers[OperationIndex]);
		}
	};

	struct FNotificationContext
	{
		FMassObserverManager& ObserverManager;
		FProcessingContext& ProcessingContext;
	};

	struct FBufferedCreationNotificationExecutioner
	{
		explicit FBufferedCreationNotificationExecutioner(FNotificationContext& InNotificationContext)
			: NotificationContext(InNotificationContext)
		{}

		void operator()(const FEntityCollection& Entities) const
		{
			NotificationContext.ObserverManager.OnCollectionsCreatedImpl(NotificationContext.ProcessingContext
				, Entities.GetUpToDatePerArchetypeCollections(NotificationContext.ObserverManager.EntityManager));
		}

		void operator()(const FMassEntityHandle EntityHandle) const
		{
			const FMassArchetypeHandle ArchetypeHandle = NotificationContext.ObserverManager.GetEntityManager().GetArchetypeForEntity(EntityHandle);
			const FMassArchetypeCompositionDescriptor& ArchetypeComposition = NotificationContext.ProcessingContext.GetEntityManager()->GetArchetypeComposition(ArchetypeHandle);
			NotificationContext.ObserverManager.OnCompositionChanged(EntityHandle, ArchetypeComposition, EMassObservedOperation::CreateEntity, &NotificationContext.ProcessingContext);
		}
		FNotificationContext& NotificationContext;
	};

	/** Trivial type with a sole responsibility of initializing and incrementing FMassObserverExecutionContext.CurrentTypeIndex */
	struct FObserverContextIterator
	{
		FObserverContextIterator(FMassObserverExecutionContext& InRuntimeContext)
			: RuntimeContext(InRuntimeContext)
		{
			RuntimeContext.CurrentTypeIndex = 0;
		}

		int32 operator++()
		{
			return ++RuntimeContext.CurrentTypeIndex;
		}

		operator bool() const
		{
			return RuntimeContext.IsValid();
		}

	private:
		FMassObserverExecutionContext& RuntimeContext;
	};
} // namespace UE::Mass::ObserverManager

//----------------------------------------------------------------------//
// FMassObserversMap
//----------------------------------------------------------------------//
void FMassObserversMap::DebugAddUniqueProcessors(TArray<const UMassProcessor*>& OutProcessors) const
{
#if WITH_MASSENTITY_DEBUG
	for (const auto& MapElement : Container)
	{
		for (const UMassProcessor* Processor : MapElement.Value.GetProcessorsView())
		{
			ensure(Processor);
			OutProcessors.AddUnique(Processor);
		}
	}
#endif // WITH_MASSENTITY_DEBUG
}

//----------------------------------------------------------------------//
// FMassObserverManager
//----------------------------------------------------------------------//
FMassArchetypeEntityCollection FMassObserverManager::FCollectionRefOrHandle::DummyCollection;

namespace UE::Mass::ObserverManager::Private
{
	/**
	 * Owning-manager stand-in for reflection-created FMassObserverManager instances, letting EntityManager
	 * remain a reference without binding such instances to any live manager's state. Never initialized.
	 */
	FMassEntityManager& GetReflectionDummyEntityManager()
	{
		static const TSharedRef<FMassEntityManager> DummyManager = MakeShared<FMassEntityManager>();
		return DummyManager.Get();
	}
} // namespace UE::Mass::ObserverManager::Private

FMassObserverManager::FMassObserverManager()
	: FMassObserverManager(UE::Mass::ObserverManager::Private::GetReflectionDummyEntityManager())
{
}

FMassObserverManager::FMassObserverManager(FMassEntityManager& Owner)
	: EntityManager(Owner)
{

}

void FMassObserverManager::DebugGatherUniqueProcessors(TArray<const UMassProcessor*>& OutProcessors) const
{
#if WITH_MASSENTITY_DEBUG
	for (int32 OperationIndex = 0; OperationIndex < static_cast<int32>(EMassObservedOperation::MAX); ++OperationIndex)
	{
		ElementObservers[OperationIndex].DebugAddUniqueProcessors(OutProcessors);
	}
#endif // WITH_MASSENTITY_DEBUG
}

void FMassObserverManager::Initialize()
{
	// instantiate initializers
	UMassObserverRegistry& Registry = UMassObserverRegistry::GetMutable();
	// the registry has no re-run entry point of its own once its CDO exists, so its readers re-ensure for it
	Registry.EnsureUnloadParticipant();

	UObject* Owner = EntityManager.GetOwner();
	check(Owner);
	const EProcessorExecutionFlags WorldExecutionFlags = UE::Mass::Utils::DetermineProcessorExecutionFlagsForOwner(Owner);

	TMap<const TSubclassOf<UMassProcessor>, UMassProcessor*> TransientProcessorsMap;
	using UE::Mass::ObserverManager::Private::AddRegisteredObserverProcessorInstances;
	for (int32 i = 0; i < static_cast<int32>(EMassObservedOperation::MAX); ++i)
	{
		AddRegisteredObserverProcessorInstances(EntityManager, WorldExecutionFlags, *Owner, Registry.ElementObserverMaps[i], ObservedElements[i], ElementObservers[i], TransientProcessorsMap);
	}

#if WITH_MASSENTITY_DEBUG
	FMassDebugger::RegisterProcessorDataProvider(TEXT("Observers"), EntityManager.AsShared()
		, [WeakManager = EntityManager.AsWeak()](TArray<const UMassProcessor*>& OutProcessors)
	{
		if (TSharedPtr<FMassEntityManager> SharedEntityManager = WeakManager.Pin())
		{
			FMassObserverManager& ObserverManager = SharedEntityManager->GetObserverManager();
			ObserverManager.DebugGatherUniqueProcessors(OutProcessors);
		}
	});
#endif // WITH_MASSENTITY_DEBUG

	if (UE::Mass::ModuleElementLedger::IsParticipantRegistrationCurrent(UnloadParticipantHandle) == false)
	{
		UnloadParticipantHandle = UE::Mass::ModuleElementLedger::RegisterManifestUnloadParticipant(
			[this](const UE::Mass::FModuleUnloadContext&, const TSharedRef<const UE::Mass::FModuleUnloadManifest>& Manifest)
			{
				return OnModuleUnloadManifest(*Manifest);
			}
			, [this](const UE::Mass::EModuleUnloadDeadline Reason)
			{
				OnModuleUnloadDeadline(Reason);
			}
			, TEXT("MassObserverManager"));
	}
}

FMassObserverManager::~FMassObserverManager()
{
	UE::Mass::ModuleElementLedger::UnregisterUnloadParticipant(UnloadParticipantHandle);
}

void FMassObserverManager::DeInitialize()
{
	if (ParkedUnloadManifest)
	{
		// settled as applied before unregistering (the maps it would prune are emptied wholesale below); a
		// re-initialized manager must not apply a manifest parked in its previous life
		UE_LOGF(LogMass, Log, "FMassObserverManager::DeInitialize: settling a parked unload manifest"
			" (event serial %llu, %d unloaded packages); the pipelines are being emptied wholesale."
			, ParkedUnloadManifest->EventSerial, ParkedUnloadManifest->UnloadedPackageNames.Num());
		ParkedUnloadManifest.Reset();
		UE::Mass::ModuleElementLedger::NotifyParkedWorkApplied(UnloadParticipantHandle);
	}
	UE::Mass::ModuleElementLedger::UnregisterUnloadParticipant(UnloadParticipantHandle);

	for (int32 OperationIndex = 0; OperationIndex < static_cast<int32>(EMassObservedOperation::MAX); ++OperationIndex)
	{
		(*ElementObservers[OperationIndex]).Empty();
		ObservedElements[OperationIndex].Reset();
	}
}

bool FMassObserverManager::OnPostEntitiesCreated(const FMassArchetypeEntityCollection& EntityCollection)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MassObserver_OnPostEntitiesCreated_Collection);

	if (LocksCount > 0)
	{
		TSharedRef<FObserverLock> ObserverLock = ActiveObserverLock.Pin().ToSharedRef();
		ObserverLock->AddCreatedEntitiesCollection(EntityCollection);
		return false;
	}

	const FMassArchetypeCompositionDescriptor& ArchetypeComposition = EntityManager.GetArchetypeComposition(EntityCollection.GetArchetype());
	return OnCompositionChanged(EntityCollection, ArchetypeComposition, EMassObservedOperation::CreateEntity);
}

bool FMassObserverManager::OnPostEntityCreated(FMassEntityHandle EntityHandle, const FMassElementBitSet& InQueriedBitSet)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MassObserver_OnPostEntitiesCreated_Collection);

	if (LocksCount > 0)
	{
		TSharedRef<FObserverLock> ObserverLock = ActiveObserverLock.Pin().ToSharedRef();
		ObserverLock->AddCreatedEntity(EntityHandle);
		return false;
	}

	if (InQueriedBitSet.IsEmpty())
	{
		const FMassArchetypeHandle ArchetypeHandle = EntityManager.GetArchetypeForEntity(EntityHandle);
		const FMassArchetypeCompositionDescriptor& ArchetypeComposition = EntityManager.GetArchetypeComposition(ArchetypeHandle);
		return OnCompositionChanged(EntityHandle, ArchetypeComposition, EMassObservedOperation::CreateEntity);
	}

	return OnCompositionChanged(EntityHandle, InQueriedBitSet, EMassObservedOperation::CreateEntity);
}

bool FMassObserverManager::OnPreEntitiesDestroyed(const FMassArchetypeEntityCollection& EntityCollection)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("OnPreEntitiesDestroyed")
	const FMassArchetypeCompositionDescriptor& ArchetypeComposition = EntityManager.GetArchetypeComposition(EntityCollection.GetArchetype());
	return OnCompositionChanged(EntityCollection, ArchetypeComposition, EMassObservedOperation::DestroyEntity);
}

bool FMassObserverManager::OnPreEntitiesDestroyed(UE::Mass::FProcessingContext& ProcessingContext, const FMassArchetypeEntityCollection& EntityCollection)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("OnPreEntitiesDestroyed")
	const FMassArchetypeCompositionDescriptor& ArchetypeComposition = EntityManager.GetArchetypeComposition(EntityCollection.GetArchetype());
	return OnCompositionChanged(EntityCollection, ArchetypeComposition, EMassObservedOperation::DestroyEntity, &ProcessingContext);
}

bool FMassObserverManager::OnPreEntityDestroyed(const FMassEntityHandle Entity, const FMassElementBitSet& Composition)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("OnPreEntityDestroyed")
	return OnCompositionChanged(Entity, Composition, EMassObservedOperation::DestroyEntity);
}

bool FMassObserverManager::OnCompositionChanged(FCollectionRefOrHandle&& EntityCollection, const FMassElementBitSet& CompositionDelta
	, const EMassObservedOperation Operation, UE::Mass::FProcessingContext* ProcessingContext)
{
	using UE::Mass::ObserverManager::Tweakables::InlineAllocatorElementsForOverlapTypes;
	ensureMsgf(EntityCollection.EntityHandle.IsValid() || EntityCollection.EntityCollection.IsUpToDate()
		, TEXT("Out-of-date FMassArchetypeEntityCollection used. Stored information is unreliable."));

	if (CompositionDelta.IsEmpty())
	{
		// nothing to do here.
		// @todo calling this function just to bail out would be a lot cheaper if we didn't have to create
		// FMassArchetypeCompositionDescriptor instances first - we usually just pass in tag or fragment bitsets.
		// like in FMassEntityManager::BatchChangeTagsForEntities
		return false;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(MassObserver_OnCompositionChanged);

	// covers the ObservedElements read below through the HandleElementsImpl walk
	const FNotificationScope NotificationScope(*this);

	if (LocksCount > 0)
	{
		if (TSharedPtr<FCreationContext> CreationContext = GetCreationContext())
		{
			// a composition mutating operation is taking place, while creation lock is active - this operation invalidates the stored collections
			CreationContext->MarkDirty();
			return false;
		}
		UE_MASS_DEBUG_CLOGF(Operation == EMassObservedOperation::RemoveElement || Operation == EMassObservedOperation::DestroyEntity
			, EntityManager.GetOwner(), LogMass, Log
			, "%hs: Remove operation while observers are locked - the remove-observer will be executed after the data has already been removed.", __FUNCTION__);
	}

	const int32 OperationIndex = static_cast<int32>(Operation);

	FMassElementBitSet OverlapBitSet = ObservedElements[OperationIndex].GetOverlap(CompositionDelta);

	if (OverlapBitSet.IsEmpty() == false)
	{
		if (LocksCount > 0)
		{
			TSharedRef<FObserverLock> ObserverLockRef = ActiveObserverLock.Pin().ToSharedRef();

			// UE::Mass::FEntityCollection(EntityCollection) OR EntityHandle
			if (UE::Mass::ObserverManager::bCoalesceBufferedNotifications)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(MassObserver_Notify_Coalesced);

				if (EntityCollection.EntityHandle.IsSet())
				{
					ObserverLockRef->AddNotification(Operation, EntityCollection.EntityHandle, MoveTemp(OverlapBitSet));
				}
				else
				{
					ObserverLockRef->AddNotification(Operation, EntityCollection.EntityCollection, MoveTemp(OverlapBitSet));
				}
			}
			else
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(MassObserver_Notify_Emplace);

				FBufferedNotification::FEntitiesContainer Entities;
				if (EntityCollection.EntityHandle.IsSet())
				{
					Entities.Emplace<FMassEntityHandle>(EntityCollection.EntityHandle);
				}
				else
				{
					Entities.Emplace<UE::Mass::FEntityCollection>(EntityCollection.EntityCollection);
				}

				ObserverLockRef->BufferedNotifications.Emplace(Operation, MoveTemp(OverlapBitSet), MoveTemp(Entities));
			}
		}
		else
		{
			auto HandleElements = [&](const FMassArchetypeEntityCollection& Collection)
			{
				TArray<const UScriptStruct*, TInlineAllocator<InlineAllocatorElementsForOverlapTypes>> ObservedTypesOverlap;

				alignas(UE::Mass::FProcessingContext) uint8 LocalContextBuffer[sizeof(UE::Mass::FProcessingContext)];
				UE::Mass::FProcessingContext* LocalProcessingContext = (ProcessingContext == nullptr)
					? new(&LocalContextBuffer) UE::Mass::FProcessingContext(EntityManager, /*DeltaSeconds=*/0.f, /*bFlushCommandBuffer=*/false)
					: ProcessingContext;

				OverlapBitSet.ExportTypes(ObservedTypesOverlap);
				HandleElementsImpl(*LocalProcessingContext, {Collection}, {Operation, ObservedTypesOverlap}, ElementObservers[OperationIndex]);

				if (ProcessingContext == nullptr)
				{
					LocalProcessingContext->~FProcessingContext();
				}
			};

			if (EntityCollection.EntityHandle.IsSet())
			{
				const FMassArchetypeHandle ArchetypeHandle = EntityManager.GetArchetypeForEntity(EntityCollection.EntityHandle);
				HandleElements(FMassArchetypeEntityCollection(ArchetypeHandle, EntityCollection.EntityHandle));
			}
			else
			{
				HandleElements(EntityCollection.EntityCollection);
			}

			return true;
		}
	}

	return false;
}

bool FMassObserverManager::OnCollectionsCreatedImpl(UE::Mass::FProcessingContext& ProcessingContext, const TConstArrayView<FMassArchetypeEntityCollection> EntityCollections)
{
	using UE::Mass::ObserverManager::Tweakables::InlineAllocatorElementsForOverlapTypes;

	TRACE_CPUPROFILER_EVENT_SCOPE(MassObserver_OnCollectionsCreatedImpl_Collection);

	check(LocksCount == 0);

	const FNotificationScope NotificationScope(*this);

	constexpr EMassObservedOperation Operation = EMassObservedOperation::CreateEntity;
	constexpr int32 OperationIndex = static_cast<int32>(Operation);

	FMassElementBitSet OverlapBitSet;

	for (FMassArchetypeEntityCollection Collection : EntityCollections)
	{
		checkfSlow(Collection.IsUpToDate(), TEXT("Out-of-date FMassArchetypeEntityCollection used. Stored information is unreliable."));

		const FMassArchetypeCompositionDescriptor& ArchetypeComposition = EntityManager.GetArchetypeComposition(Collection.GetArchetype());
		OverlapBitSet += ArchetypeComposition.GetElementsBitSet();
	}

	OverlapBitSet = ObservedElements[OperationIndex].GetOverlap(OverlapBitSet);
	const bool bHasOverlap = !OverlapBitSet.IsEmpty();

	if (bHasOverlap)
	{
		TArray<const UScriptStruct*, TInlineAllocator<InlineAllocatorElementsForOverlapTypes>> ObservedTypesOverlap;

		OverlapBitSet.ExportTypes(ObservedTypesOverlap);
		HandleElementsImpl(ProcessingContext, EntityCollections, {Operation, ObservedTypesOverlap}, ElementObservers[OperationIndex]);

		return true;
	}
	return false;
}

void FMassObserverManager::HandleElementsImpl(UE::Mass::FProcessingContext& ProcessingContext, TConstArrayView<FMassArchetypeEntityCollection> EntityCollections
		, FMassObserverExecutionContext&& ObserverContext, FMassObserversMap& HandlersContainer)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MassObserver_HandleElementsImpl);

	check(ObserverContext.GetTypesInOperation().Num());
	ensureMsgf(EntityCollections.Num(), TEXT("Empty collections array is unexpected at this point. Nothing bad will happen, but it's a waste of perf."));

	FMassEntityManager::FScopedProcessing ProcessingScope = ProcessingContext.GetEntityManager()->NewProcessingScope();
	const UE::Mass::FProcessingThreadScope ProcessingThreadMark(*ProcessingContext.GetEntityManager());

	// @todo maybe we could make this type configurable, so that project-specific code can extend it?
	FMassObserverExecutionContext& RuntimeObserverContext = ProcessingContext.AuxData.InitializeAs<FMassObserverExecutionContext>(MoveTemp(ObserverContext));

	using UE::Mass::ObserverManager::Tweakables::InlineAllocatorElementsForOverlapTypes;

	// Prevent the same instance from executing more than once per batch.
	// Multi-type observer processors appear in multiple type pipelines;
	// without this guard Execute() would fire once per matched type.
	// Linear scan is intentional: typical element count is 3-15,
	// well below the crossover point where hashing would win.
	TArray<UMassProcessor*, TInlineAllocator<InlineAllocatorElementsForOverlapTypes>> SeenProcessors;
	TArray<UMassProcessor*, TInlineAllocator<InlineAllocatorElementsForOverlapTypes>> NewProcessors;

	for (UE::Mass::ObserverManager::FObserverContextIterator ContextIterator(RuntimeObserverContext); ContextIterator; ++ContextIterator)
	{
		// Find, not FindChecked: the module-unload deadline can apply the parked sweep mid-walk (a garbage
		// collection triggered from inside an observer - recorded misuse), removing entries this walk selected.
		// A type not yet copied degrades to a skip; the in-flight batch's raw pointers are past saving once that
		// collection runs (the deadline's ensure message).
		FMassRuntimePipeline* Pipeline = (*HandlersContainer).Find(RuntimeObserverContext.GetCurrentType());
		if (Pipeline == nullptr)
		{
			continue;
		}

		NewProcessors.Reset();
		for (UMassProcessor* Proc : Pipeline->GetMutableProcessors())
		{
			if (!SeenProcessors.Contains(Proc))
			{
				NewProcessors.Add(Proc);
				SeenProcessors.Add(Proc);
			}
		}
		if (NewProcessors.Num() > 0)
		{
			UE::Mass::Executor::RunProcessorsView(NewProcessors, ProcessingContext, EntityCollections);
		}
	}
}

void FMassObserverManager::AddObserverInstance(TNotNull<const UScriptStruct*> ElementType, const EMassObservedOperationFlags OperationFlags, TNotNull<UMassProcessor*> ObserverProcessor)
{
	// CallInitialize marks IsInitialized() only in its non-CDO, non-abstract branch; the local latch keeps the
	// attempt single for a rejected processor too
	bool bInitializeAttempted = false;

	for (uint8 OperationIndex = 0; OperationIndex < static_cast<uint8>(EMassObservedOperation::MAX); ++OperationIndex)
	{
		if (!!(OperationFlags & static_cast<EMassObservedOperationFlags>(1 << OperationIndex)))
		{
			ObservedElements[OperationIndex].Add(ElementType);

			FMassRuntimePipeline& Pipeline = (*ElementObservers[OperationIndex]).FindOrAdd(ElementType);
			if (Pipeline.AppendUniqueProcessor(*ObserverProcessor))
			{
				// the same instance can arrive here once per observed type; only the first registration
				// initializes - a repeat CallInitialize re-runs ConfigureQueries and fails on duplicated requirements
				if (bInitializeAttempted == false && ObserverProcessor->IsInitialized() == false)
				{
					bInitializeAttempted = true;
					if (UObject* Owner = EntityManager.GetOwner())
					{
						ObserverProcessor->CallInitialize(Owner, EntityManager.AsShared());
					}
				}

				Pipeline.SortByExecutionPriority();
			}
		}
	}
}

void FMassObserverManager::AddObserverInstance(const UScriptStruct& ElementType, const EMassObservedOperation Operation, UMassProcessor& ObserverProcessor)
{
	ensureAlways(Operation < EMassObservedOperation::MAX);
	check(Operation != EMassObservedOperation::MAX);

	EMassObservedOperationFlags OperationFlag = (Operation < EMassObservedOperation::MAX)
		? static_cast<EMassObservedOperationFlags>(1 << static_cast<uint8>(Operation))
		: (Operation == EMassObservedOperation::Add
			? EMassObservedOperationFlags::Add
			: EMassObservedOperationFlags::Remove);

	AddObserverInstance(&ElementType, OperationFlag, &ObserverProcessor);
}

void FMassObserverManager::AddObserverInstance(TNotNull<UMassObserverProcessor*> ObserverProcessor)
{
	for (const UScriptStruct* Type : ObserverProcessor->GetObservedTypes())
	{
		AddObserverInstance(Type, ObserverProcessor->GetObservedOperations(), ObserverProcessor);
	}
}

void FMassObserverManager::RemoveObserverInstance(TNotNull<UMassObserverProcessor*> ObserverProcessor)
{
	for (const UScriptStruct* Type : ObserverProcessor->GetObservedTypes())
	{
		RemoveObserverInstance(Type, ObserverProcessor->GetObservedOperations(), ObserverProcessor);
	}
}

void FMassObserverManager::RemoveObserverInstance(TNotNull<const UScriptStruct*> ElementType, const EMassObservedOperationFlags OperationFlags, TNotNull<UMassProcessor*> ObserverProcessor)
{
	for (uint8 OperationIndex = 0; OperationIndex < static_cast<uint8>(EMassObservedOperation::MAX); ++OperationIndex)
	{
		if (!!(OperationFlags & static_cast<EMassObservedOperationFlags>(1 << OperationIndex)))
		{
			FMassRuntimePipeline* Pipeline = (*ElementObservers[OperationIndex]).Find(ElementType);
			if (ensureMsgf(Pipeline, TEXT("Trying to remove an observer for a fragment/tag that does not seem to be observed.")))
			{
				Pipeline->RemoveProcessor(*ObserverProcessor);
				if (Pipeline->Num() == 0)
				{
					(*ElementObservers[OperationIndex]).Remove(ElementType);
					ObservedElements[OperationIndex].Remove(ElementType);
				}
			}
		}
	}
}

void FMassObserverManager::RemoveObserverInstance(const UScriptStruct& ElementType, const EMassObservedOperation Operation, UMassProcessor& ObserverProcessor)
{
	ensureAlways(Operation < EMassObservedOperation::MAX);
	check(Operation != EMassObservedOperation::MAX);

	EMassObservedOperationFlags OperationFlag = (Operation < EMassObservedOperation::MAX)
		? static_cast<EMassObservedOperationFlags>(1 << static_cast<uint8>(Operation))
		: (Operation == EMassObservedOperation::Add
			? EMassObservedOperationFlags::Add
			: EMassObservedOperationFlags::Remove);

	RemoveObserverInstance(&ElementType, OperationFlag, &ObserverProcessor);
}

TSharedRef<FMassObserverManager::FObserverLock> FMassObserverManager::GetOrMakeObserverLock()
{
	if (TSharedPtr<FMassObserverManager::FObserverLock> SharedActiveLock = ActiveObserverLock.Pin())
	{
		return SharedActiveLock.ToSharedRef();
	}
	else
	{
		FObserverLock* ObserverLock = new FObserverLock(*this);
		TSharedRef<FObserverLock> SharedContext = MakeShareable(ObserverLock);
		ActiveObserverLock = SharedContext;
		return SharedContext;
	}
}

TSharedRef<FMassObserverManager::FCreationContext> FMassObserverManager::GetOrMakeCreationContext()
{
	if (ActiveCreationContext.IsValid())
	{
		return ActiveCreationContext.Pin().ToSharedRef();
	}
	else
	{
		FCreationContext* ObserverLock = new FCreationContext(GetOrMakeObserverLock());
#if WITH_MASSENTITY_DEBUG
		ObserverLock->CreationHandle.SerialNumber = LockedNotificationSerialNumber;
#endif // WITH_MASSENTITY_DEBUG
		ObserverLock->CreationHandle.OpIndex = ObserverLock->Lock->AddCreatedEntities({});
		TSharedRef<FCreationContext> SharedContext = MakeShareable(ObserverLock);
		ActiveCreationContext = SharedContext;
		return SharedContext;
	}
}

TSharedRef<FMassObserverManager::FCreationContext> FMassObserverManager::GetOrMakeCreationContext(TConstArrayView<FMassEntityHandle> ReservedEntities
	, FMassArchetypeEntityCollection&& EntityCollection)
{
	if (TSharedPtr<FCreationContext> CreationContext = ActiveCreationContext.Pin())
	{
		CreationContext->GetObserverLock()->AddCreatedEntities(ReservedEntities, Forward<FMassArchetypeEntityCollection>(EntityCollection));
		return CreationContext.ToSharedRef();
	}
	else
	{
		FCreationContext* ObserverLock = new FCreationContext(GetOrMakeObserverLock());
#if WITH_MASSENTITY_DEBUG
		ObserverLock->CreationHandle.SerialNumber = LockedNotificationSerialNumber;
#endif // WITH_MASSENTITY_DEBUG
		ObserverLock->CreationHandle.OpIndex = ObserverLock->Lock->AddCreatedEntities(ReservedEntities, Forward<FMassArchetypeEntityCollection>(EntityCollection));
		TSharedRef<FCreationContext> SharedContext = MakeShareable(ObserverLock);
		ActiveCreationContext = SharedContext;
		return SharedContext;
	}
}

void FMassObserverManager::OnPostFork(EForkProcessRole)
{
	if (TSharedPtr<FObserverLock> ActiveContext = ActiveObserverLock.Pin())
	{
		ActiveContext->ForceUpdateCurrentThreadID();
	}
}

FMassObserverManager::FNotificationScope::FNotificationScope(FMassObserverManager& InOwner)
	: Owner(InOwner)
{
	ensureMsgf(IsInGameThread(), TEXT("Observer notifications are game-thread-only; this counter gates the unload participant's park decision."));
	++Owner.NotificationsInFlightCount;
}

FMassObserverManager::FNotificationScope::~FNotificationScope()
{
	--Owner.NotificationsInFlightCount;
	Owner.TryApplyParkedUnloadSweep();
}

UE::Mass::EModuleUnloadDisposition FMassObserverManager::OnModuleUnloadManifest(const UE::Mass::FModuleUnloadManifest& Manifest)
{
	// the eager half: with the observed-type bits cleared, no later notification can select a dying observed
	// type, and a lock-held replay re-intersects its buffered snapshots against the same bits (ResumeExecution)
	ScrubUnloadedObservedState(Manifest);

	// both reads are unsynchronized, relying on sweeps being game-thread-only like the lock and notification
	// transitions they observe; a running phase holds its own processor references and loses nothing
	if (LocksCount == 0 && NotificationsInFlightCount == 0)
	{
		// the callback contract allows re-serves, so this apply folds any parked manifest in
		if (ParkedUnloadManifest)
		{
			ParkedUnloadManifest->Merge(Manifest);
			ApplyParkedUnloadSweep();
		}
		else
		{
			SweepUnloadedObservers(Manifest);
		}
		return UE::Mass::EModuleUnloadDisposition::Applied;
	}

	// a second event can land before the first quiet point, so merge rather than replace
	if (ParkedUnloadManifest)
	{
		ParkedUnloadManifest->Merge(Manifest);
	}
	else
	{
		ParkedUnloadManifest = MakeUnique<UE::Mass::FModuleUnloadManifest>(Manifest);
	}
	UE_LOGF(LogMass, Log, "FMassObserverManager: module unload arrived under an observer lock or"
		" during an observer notification; the pipeline prune is parked for the next quiet point.");
	return UE::Mass::EModuleUnloadDisposition::Parked;
}

void FMassObserverManager::OnModuleUnloadDeadline(const UE::Mass::EModuleUnloadDeadline)
{
	// The hard bound: the pipelines are UPROPERTY state, so a parked prune must not cross a garbage collection,
	// and retirement forgets who parked. Applying under a still-held observer lock is safe - the buffered
	// replay re-intersects against the live bits (ResumeExecution).
	testableEnsureMsgf(NotificationsInFlightCount == 0
		, "Module-unload deadline reached inside an observer notification; applying the parked observer sweep"
		" regardless. The in-flight batch holds raw pointers to processors this prune unroots, and the garbage"
		" collection behind this deadline can collect them mid-batch.");
	ApplyParkedUnloadSweep();
}

void FMassObserverManager::ScrubUnloadedObservedState(const UE::Mass::FModuleUnloadManifest& Manifest)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMassObserverManager::ScrubUnloadedObservedState);

	// Runs while the dying types are still valid, so live keys are matchable; a null key's bit is unclearable,
	// and the walk's keyed Find skips what a stale snapshot exports.
	// The clears are unsynchronized against the parallel tasks reading the bits mid-phase; the fence is
	// game-thread exclusivity, and a module unload from inside phase execution is unsupported.
	for (int32 OperationIndex = 0; OperationIndex < static_cast<int32>(EMassObservedOperation::MAX); ++OperationIndex)
	{
		for (auto MapIt = (*ElementObservers[OperationIndex]).CreateIterator(); MapIt; ++MapIt)
		{
			const UScriptStruct* ObservedType = MapIt->Key.Get();
			if (ObservedType && Manifest.IsAffected(ObservedType))
			{
				ObservedElements[OperationIndex].Remove(ObservedType);
			}
		}
	}
}

void FMassObserverManager::TryApplyParkedUnloadSweep()
{
	// the counters are game-thread-only, so off-thread they read stale - the gate keeps the quiet-point test itself honest
	if (IsInGameThread() && NotificationsInFlightCount == 0 && LocksCount == 0)
	{
		ApplyParkedUnloadSweep();
	}
}

void FMassObserverManager::ApplyParkedUnloadSweep()
{
	if (!ParkedUnloadManifest)
	{
		return;
	}
	const TUniquePtr<UE::Mass::FModuleUnloadManifest> Manifest = MoveTemp(ParkedUnloadManifest);
	SweepUnloadedObservers(*Manifest);
	UE::Mass::ModuleElementLedger::NotifyParkedWorkApplied(UnloadParticipantHandle);
}

void FMassObserverManager::SweepUnloadedObservers(const UE::Mass::FModuleUnloadManifest& Manifest)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMassObserverManager::SweepUnloadedObservers);

	// Entries are keyed by observed struct but hold processor instances; an entry dies with its observed
	// struct's package, an individual observer with its class's package, and an entry emptied by the second is
	// pruned too. The manifest's keys stay answerable after the objects die; the pre-GC deadline keeps the
	// UPROPERTY pipelines from crossing a collection.
	TArray<const UMassProcessor*, TInlineAllocator<8>> ProcessorsToRemove;
	for (int32 OperationIndex = 0; OperationIndex < static_cast<int32>(EMassObservedOperation::MAX); ++OperationIndex)
	{
		for (auto MapIt = (*ElementObservers[OperationIndex]).CreateIterator(); MapIt; ++MapIt)
		{
			const UScriptStruct* ObservedType = MapIt->Key.Get();
			// a null key is an observed struct already destroyed: unreachable by lookup, removable only here
			const bool bDyingType = (ObservedType == nullptr) || Manifest.IsAffected(ObservedType);
			bool bRemoveEntry = bDyingType;
			if (bRemoveEntry)
			{
				UE_LOGF(LogMass, Verbose, "%s: removed observers of unloaded type %ls", __FUNCTION__
					, ObservedType ? *ObservedType->GetName() : TEXT("null"));
			}
			else
			{
				FMassRuntimePipeline& Pipeline = MapIt->Value;
				ProcessorsToRemove.Reset();
				for (const UMassProcessor* Processor : Pipeline.GetProcessorsView())
				{
					if (Processor && Manifest.IsAffected(Processor->GetClass()))
					{
						UE_LOGF(LogMass, Verbose, "%s: removed observer %ls (%ls) for type %ls", __FUNCTION__
							, *Processor->GetName(), *Processor->GetClass()->GetPackage()->GetName()
							, *ObservedType->GetName());
						ProcessorsToRemove.Add(Processor);
					}
				}
				for (const UMassProcessor* Processor : ProcessorsToRemove)
				{
					Pipeline.RemoveProcessor(*Processor);
				}
				bRemoveEntry = Pipeline.IsEmpty();
			}

			if (bRemoveEntry)
			{
				// Only a surviving type whose pipeline emptied clears its bit here: the broadcast already cleared
				// the dying types' bits, and FMassElementBitSet::Remove resolves through FindOrAddStructTypeIndex,
				// which would re-register a dying type's index. A null key has no index to clear.
				if (ObservedType && bDyingType == false)
				{
					ObservedElements[OperationIndex].Remove(ObservedType);
				}
				MapIt.RemoveCurrent();
			}
		}
	}
}

void FMassObserverManager::ResumeExecution(FObserverLock& LockBeingReleased)
{
	using namespace UE::Mass::ObserverManager;
	using UE::Mass::ObserverManager::Tweakables::InlineAllocatorElementsForOverlapTypes;

	ensureMsgf(LocksCount == 0, TEXT("We only expect this function to be called if all locks are released."));
#if WITH_MASSENTITY_DEBUG
	ensureMsgf(LockBeingReleased.LockSerialNumber == LockedNotificationSerialNumber
		, TEXT("Lock's and ObserverManager's lock serial numbers are expected to match."));
	++LockedNotificationSerialNumber;
#endif // WITH_MASSENTITY_DEBUG

	if (LockBeingReleased.BufferedNotifications.IsEmpty() == false)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MassObserver_ResumeExecution);

		// creation replays re-enter the gated entry points themselves; this covers the direct HandleElementsImpl calls
		const FNotificationScope NotificationScope(*this);

		UE::Mass::FProcessingContext ProcessingContext(EntityManager);

		FNotificationContext NotificationContext{*this, ProcessingContext};
		FBufferedCreationNotificationExecutioner CreationOpExecutioner(NotificationContext);
		TArray<const UScriptStruct*, TInlineAllocator<InlineAllocatorElementsForOverlapTypes>> ObservedTypesOverlap;

		for (FBufferedNotification& Op : LockBeingReleased.BufferedNotifications)
		{
			if (Op.Type == EMassObservedOperation::CreateEntity)
			{
				Visit(CreationOpExecutioner, Op.AffectedEntities);
			}
			else
			{
				// Re-intersect the stored snapshot against the live bits: a broadcast under this lock cleared
				// the dying types' bits, and the deadline apply can prune a surviving type's emptied entry with
				// its bit. HandleElementsImpl requires a non-empty type set; creation replays recompute theirs.
				const FMassElementBitSet LiveOverlap = ObservedElements[static_cast<uint8>(Op.Type)].GetOverlap(Op.CompositionChange);
				if (LiveOverlap.IsEmpty())
				{
					continue;
				}
				ObservedTypesOverlap.Reset();
				LiveOverlap.ExportTypes(ObservedTypesOverlap);

				if (const UE::Mass::FEntityCollection* Entities = Op.AffectedEntities.TryGet<UE::Mass::FEntityCollection>())
				{
					FMassObserverManager::HandleElementsImpl(NotificationContext.ProcessingContext
						, Entities->GetUpToDatePerArchetypeCollections(NotificationContext.ObserverManager.EntityManager)
						, {Op.Type, ObservedTypesOverlap}
						, NotificationContext.ObserverManager.ElementObservers[static_cast<uint8>(Op.Type)]);
				}
				else
				{
					const FMassEntityHandle EntityHandle = Op.AffectedEntities.Get<FMassEntityHandle>();
					FMassArchetypeHandle ArchetypeHandle = NotificationContext.ObserverManager.GetEntityManager().GetArchetypeForEntity(EntityHandle);
					FMassArchetypeEntityCollection AsEntityCollection(MoveTemp(ArchetypeHandle), EntityHandle);

					NotificationContext.ObserverManager.HandleElementsImpl(NotificationContext.ProcessingContext
						, MakeArrayView(&AsEntityCollection, 1)
						, {Op.Type, ObservedTypesOverlap}
						, NotificationContext.ObserverManager.ElementObservers[static_cast<uint8>(Op.Type)]);
				}
			}
		}
#if WITH_MASSENTITY_DEBUG
		++DebugNonTrivialResumeExecutionCount;
#endif // WITH_MASSENTITY_DEBUG
	}

	// a lock released with nothing buffered skips the replay block and its scope-exit apply; this is that
	// release's quiet point
	TryApplyParkedUnloadSweep();
}

void FMassObserverManager::ReleaseCreationHandle(FCreationNotificationHandle InCreationNotificationHandle)
{
	ensureMsgf(InCreationNotificationHandle.IsSet(), TEXT("Invalid creation handle passed to %hs"), __FUNCTION__);
#if WITH_MASSENTITY_DEBUG
	ensureMsgf(InCreationNotificationHandle.SerialNumber == LockedNotificationSerialNumber
		, TEXT("Creation handle's serial number doesn't match the ObserverManager's data"));
#endif // WITH_MASSENTITY_DEBUG

	TSharedPtr<FObserverLock> LockInstance = ActiveObserverLock.Pin();
	if (ensure(LockInstance))
	{
		ensure(LockInstance->ReleaseCreationNotification(InCreationNotificationHandle));
		ensure(ActiveCreationContext.IsValid() == false);
	}
}

//----------------------------------------------------------------------//
// DEPRECATED
//----------------------------------------------------------------------//
void FMassObserverManager::HandleElementsImpl(UE::Mass::FProcessingContext& ProcessingContext, TConstArrayView<FMassArchetypeEntityCollection> EntityCollections
		, TArrayView<const UScriptStruct*> ObservedTypes, FMassObserversMap& HandlersContainer)
{
	if (ObservedTypes.Num() == 0 || ObservedTypes[0] == nullptr)
	{
		return;
	}

	// Legacy support: we need to figure out which operation this is
	// and to do that we need to know whether we're handling fragments or tags
	const bool bIsFragment = UE::Mass::IsA<FMassFragment>(ObservedTypes[0]);
	check(bIsFragment || UE::Mass::IsA<FMassTag>(ObservedTypes[0]));

	using UE::Mass::ObserverManager::FDeprecationHelper;
	const EMassObservedOperation Operation = FDeprecationHelper::DetermineOperationType(&HandlersContainer, ProcessingContext.GetEntityManager()->GetObserverManager().ElementObservers);

	checkf(Operation < EMassObservedOperation::MAX, TEXT("Unable to determine the legacy operation type"));

	HandleElementsImpl(ProcessingContext, EntityCollections, {Operation, ObservedTypes}, HandlersContainer);
}

void FMassObserverManager::HandleFragmentsImpl(UE::Mass::FProcessingContext& ProcessingContext, const FMassArchetypeEntityCollection& EntityCollection
		, TArrayView<const UScriptStruct*> ObservedTypes, FMassObserversMap& HandlersContainer)
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	HandleElementsImpl(ProcessingContext, {EntityCollection}, ObservedTypes, HandlersContainer);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

bool FMassObserverManager::OnCollectionsCreatedImpl(UE::Mass::FProcessingContext& ProcessingContext, TArray<FMassArchetypeEntityCollection>&& EntityCollections)
{
	return OnCollectionsCreatedImpl(ProcessingContext, MakeArrayView(EntityCollections));
}