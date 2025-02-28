// Copyright Epic Games, Inc. All Rights Reserved.

#include "Module/AnimNextModuleInstance.h"

#if UE_ENABLE_DEBUG_DRAWING
#include "AnimNextDebugDraw.h"
#endif
#include "AnimNextPool.h"
#include "Engine/World.h"
#include "AnimNextStats.h"
#include "Async/TaskGraphInterfaces.h"
#include "SceneInterface.h"
#include "Algo/TopologicalSort.h"
#include "Logging/StructuredLog.h"
#include "Misc/EnumerateRange.h"
#include "Module/ModuleGuard.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "Module/ProxyVariablesContext.h"
#include "UObject/UObjectIterator.h"
#include "Variables/IAnimNextVariableProxyHost.h"
#include "RewindDebugger/AnimNextTrace.h"

DEFINE_STAT(STAT_AnimNext_InitializeInstance);

FAnimNextModuleInstance::FAnimNextModuleInstance() = default;

FAnimNextModuleInstance::FAnimNextModuleInstance(
		UAnimNextModule* InModule,
		UObject* InObject,
		UE::AnimNext::TPool<FAnimNextModuleInstance>* InPool,
		IAnimNextVariableProxyHost* InProxyHost,
		EAnimNextModuleInitMethod InInitMethod)
	: Object(InObject)
	, Pool(InPool)
	, ProxyHost(InProxyHost)
	, RunState(ERunState::None)
	, InitMethod(InInitMethod)
{
	check(InModule);
	check(InObject);

	DataInterface = InModule;

#if UE_ENABLE_DEBUG_DRAWING
	if(Object && Object->GetWorld())
	{
		DebugDraw = MakeUnique<UE::AnimNext::Debug::FDebugDraw>(Object);
	}
#endif
}

FAnimNextModuleInstance::~FAnimNextModuleInstance()
{
	ResetBindingsAndInstanceData();

#if UE_ENABLE_DEBUG_DRAWING
	DebugDraw.Reset();
#endif

	Object = nullptr;
	DataInterface = nullptr;
	Handle.Reset();
}

namespace UE::AnimNext::Private
{

struct FImplementedModuleEvent
{
	UScriptStruct* Struct = nullptr;
	FModuleEventBindingFunction Binding;
	FName EventName;
	EModuleEventPhase Phase = EModuleEventPhase::Execute;
	bool bUserEvent = false;
};

static TArray<FImplementedModuleEvent> GAllModuleEvents;
static TArray<FImplementedModuleEvent> GImplementedModuleEvents;

void CacheAllModuleEvents()
{
	check(IsInGameThread());	// This function cannot be run concurrently because of static usage

	if(GAllModuleEvents.Num() == 0)
	{
		for(TObjectIterator<UScriptStruct> It; It; ++It)
		{
			UScriptStruct* Struct = *It;
			if(Struct->IsChildOf(FRigUnit_AnimNextModuleEventBase::StaticStruct()) && Struct != FRigUnit_AnimNextModuleEventBase::StaticStruct())
			{
				TInstancedStruct<FRigUnit_AnimNextModuleEventBase> StructInstance;
				StructInstance.InitializeAsScriptStruct(Struct);
				FImplementedModuleEvent& NewEvent = GAllModuleEvents.AddDefaulted_GetRef();
				NewEvent.Struct = Struct;
				NewEvent.Binding = StructInstance.Get().GetBindingFunction();
				NewEvent.EventName = StructInstance.Get().GetEventName();
				NewEvent.Phase = StructInstance.Get().GetEventPhase();
				NewEvent.bUserEvent = Struct != FRigUnit_AnimNextExecuteBindings_GT::StaticStruct() &&
									  Struct != FRigUnit_AnimNextExecuteBindings_WT::StaticStruct();
			}
		}

		Algo::SortBy(GAllModuleEvents, &FImplementedModuleEvent::Phase);
		GImplementedModuleEvents.Reserve(GAllModuleEvents.Num());
	}
}

// Gets information about the module events that are implemented by the supplied VM
static TConstArrayView<FImplementedModuleEvent> GetImplementedModuleEvents(const URigVM* VM)
{
	check(IsInGameThread());	// This function cannot be run concurrently because of static usage
	check(GAllModuleEvents.Num() > 0);	// Call CacheAllModuleEvents before this function

	// Get all the module events from the VM entry points
	const TArray<FName>& EntryNames = VM->GetEntryNames();
	GImplementedModuleEvents.Reset();
	for(const FImplementedModuleEvent& ModuleEvent : GAllModuleEvents)
	{
		if(EntryNames.Contains(ModuleEvent.EventName))
		{
			GImplementedModuleEvents.Add(ModuleEvent);
		}
	}

	return GImplementedModuleEvents;
}

}

void FAnimNextModuleInstance::Initialize()
{
	SCOPE_CYCLE_COUNTER(STAT_AnimNext_InitializeInstance);
	
	using namespace UE::AnimNext;

	check(IsInGameThread());

	FModuleWriteGuard Guard(this);

	check(Object)
	const UAnimNextModule* Module = GetModule();
	check(Module);
	check(Handle.IsValid());

	UWorld* World = Object->GetWorld();
	if(World)
	{
		WorldType = World->WorldType;
	}

	// Get all the module events from the VM entry points, sorted by phase
	URigVM* VM = Module->RigVM;
	TConstArrayView<Private::FImplementedModuleEvent> ImplementedModuleEvents = Private::GetImplementedModuleEvents(VM);

	// Setup tick function graph using module events
	if (ImplementedModuleEvents.Num() > 0)
	{
		TransitionToRunState(ERunState::CreatingTasks);

		// Allocate tick functions
		TickFunctions.SetNum(ImplementedModuleEvents.Num()); 
		for (TEnumerateRef<const Private::FImplementedModuleEvent> ModuleEvent : EnumerateRange(ImplementedModuleEvents))
		{
			FModuleEventTickFunction& TickFunction = TickFunctions[ModuleEvent.GetIndex()];
			TickFunction.ModuleInstance = this;
			TickFunction.EventName = ModuleEvent->EventName;
			TickFunction.bUserEvent = ModuleEvent->bUserEvent;
		}

		// Bind tick functions (done in a second pass to allow functions to add prerequisites between each other)
		for (TEnumerateRef<const Private::FImplementedModuleEvent> ModuleEvent : EnumerateRange(ImplementedModuleEvents))
		{
			FModuleEventTickFunction& TickFunction = TickFunctions[ModuleEvent.GetIndex()];
			// Add prerequisite on end tick function
			EndTickFunction.AddPrerequisite(Object, TickFunction);
			FTickFunctionBindingContext Context(*this, Object, World, ModuleEvent.GetIndex());
			ModuleEvent->Binding(Context, TickFunction);
		}

		// Bind end tick function to this instance
		EndTickFunction.ModuleInstance = this;

		TransitionToRunState(ERunState::BindingTasks);

		// Register our tick functions
		if(World)
		{
			ULevel* Level = World->PersistentLevel;
			for (FModuleEventTickFunction& TickFunction : TickFunctions)
			{
				TickFunction.RegisterTickFunction(Level);
			}
			EndTickFunction.RegisterTickFunction(Level);
		}

		TransitionToRunState(ERunState::PendingInitialUpdate);

		// Initialize variables
		const int32 NumVariables = Module->VariableDefaults.GetNumPropertiesInBag();
#if WITH_EDITOR
		if(bIsRecreatingOnCompile)
		{
			Variables.MigrateToNewBagInstance(Module->VariableDefaults);
		}
		else
#endif
		{
			Variables = Module->VariableDefaults;
		}

		if(Module->GetPublicVariableDefaults().GetPropertyBagStruct())
		{
			PublicVariablesProxy.Data = Module->GetPublicVariableDefaults();
			TConstArrayView<FPropertyBagPropertyDesc> ProxyDescs = PublicVariablesProxy.Data.GetPropertyBagStruct()->GetPropertyDescs();
			PublicVariablesProxy.DirtyFlags.SetNum(ProxyDescs.Num(), false);
		}

		// Initialize the RigVM context
		ExtendedExecuteContext = Module->GetRigVMExtendedExecuteContext();

		if(NumVariables > 0)
		{
			// Setup external variables memory ptrs manually as we dont follow the pattern of owning multiple URigVMHosts like control rig.
			// InitializeVM() is called, but only sets up handles for the defaults in the module, not for an instance
			TArray<FRigVMExternalVariableRuntimeData> ExternalVariableRuntimeData;
			ExternalVariableRuntimeData.Reserve(NumVariables);
			TConstArrayView<FPropertyBagPropertyDesc> Descs = Variables.GetPropertyBagStruct()->GetPropertyDescs();
			uint8* BasePtr = Variables.GetMutableValue().GetMemory();
			for(int32 VariableIndex = 0; VariableIndex < NumVariables; ++VariableIndex)
			{
				ExternalVariableRuntimeData.Emplace(Descs[VariableIndex].CachedProperty->ContainerPtrToValuePtr<uint8>(BasePtr));
			}
			ExtendedExecuteContext.ExternalVariableRuntimeData = MoveTemp(ExternalVariableRuntimeData);
		}

		// Now initialize the 'instance', cache memory handles etc. in the context
		VM->InitializeInstance(ExtendedExecuteContext);

		// Allocate compiled-in module components
		for(UScriptStruct* ComponentStruct : Module->RequiredComponents)
		{
			const FName ComponentName = ComponentStruct->GetFName();
			const int32 ComponentNameHash = GetTypeHash(ComponentName);

			TInstancedStruct<FAnimNextModuleInstanceComponent> Component(ComponentStruct);
			Component.GetMutable<FAnimNextModuleInstanceComponent>().Initialize(*this);
			AddComponentInternal(ComponentNameHash, ComponentName, MoveTemp(Component));
		}

		// Just pause now if we arent needing an initial update
		if(InitMethod == EAnimNextModuleInitMethod::None)
		{
			Enable(false);
		}
#if WITH_EDITOR
		else if(World)
		{
			// In editor worlds we run a linearized 'initial tick' to ensure we generate an initial output pose, as these worlds dont always tick
			if( World->WorldType == EWorldType::Editor ||
				World->WorldType == EWorldType::EditorPreview)
			{
				FModuleEventTickFunction::InitializeAndRunModule(*this);
			}
		}
#endif
	}
}

void FAnimNextModuleInstance::Uninitialize()
{
	for(TPair<FName, TInstancedStruct<FAnimNextModuleInstanceComponent>>& ComponentPair : ComponentMap)
	{
		ComponentPair.Value.GetMutable<FAnimNextModuleInstanceComponent>().Uninitialize();
	}
}

void FAnimNextModuleInstance::RemoveAllTickDependencies()
{
	using namespace UE::AnimNext;

	check(IsInGameThread());

	for (FModuleEventTickFunction& TickFunction : TickFunctions)
	{
		TickFunction.RemoveAllExternalSubsequents();
	}
}

void FAnimNextModuleInstance::ResetBindingsAndInstanceData()
{
	using namespace UE::AnimNext;

	check(IsInGameThread());

	FModuleWriteGuard Guard(this);

	TransitionToRunState(ERunState::None);

	for (FModuleEventTickFunction& TickFunction : TickFunctions)
	{
		// We should have released all external dependencies by now via RemoveAllTickDependencies
		check(TickFunction.ExternalSubsequents.Num() == 0);
		TickFunction.UnRegisterTickFunction();
	}

	EndTickFunction.UnRegisterTickFunction();

	TickFunctions.Reset();

	ExtendedExecuteContext.Reset();

#if WITH_EDITOR
	if(!bIsRecreatingOnCompile)
#endif
	{
		Variables.Reset();
	}
}

void FAnimNextModuleInstance::QueueInputTraitEvent(FAnimNextTraitEventPtr Event)
{
	UE::AnimNext::FModuleWriteGuard Guard(this);

	InputEventList.Push(MoveTemp(Event));
}

void FAnimNextModuleInstance::QueueOutputTraitEvent(FAnimNextTraitEventPtr Event)
{
	UE::AnimNext::FModuleWriteGuard Guard(this);

	OutputEventList.Push(MoveTemp(Event));
}

bool FAnimNextModuleInstance::IsEnabled() const
{
	using namespace UE::AnimNext;

	check(IsInGameThread());

	return RunState == ERunState::Running;
}

void FAnimNextModuleInstance::Enable(bool bInEnabled)
{
	using namespace UE::AnimNext;

	check(IsInGameThread());

	FModuleWriteGuard Guard(this);

	if(RunState == ERunState::PendingInitialUpdate || RunState == ERunState::Paused || RunState == ERunState::Running)
	{
		for (FModuleEventTickFunction& TickFunction : TickFunctions)
		{
			TickFunction.SetTickFunctionEnable(bInEnabled);
		}
		EndTickFunction.SetTickFunctionEnable(bInEnabled);

		TransitionToRunState(bInEnabled ? ERunState::Running : ERunState::Paused);
	}
}

void FAnimNextModuleInstance::TransitionToRunState(ERunState InNewState)
{
	UE::AnimNext::FModuleWriteGuard Guard(this);

	switch(InNewState)
	{
	case ERunState::None:
		check(RunState == ERunState::None || RunState == ERunState::PendingInitialUpdate || RunState == ERunState::Paused || RunState == ERunState::Running);
		break;
	case ERunState::CreatingTasks:
		check(RunState == ERunState::None);
		break;
	case ERunState::BindingTasks:
		check(RunState == ERunState::CreatingTasks);
		break;
	case ERunState::PendingInitialUpdate:
		check(RunState == ERunState::BindingTasks);
		break;
	case ERunState::Running:
		check(RunState == ERunState::PendingInitialUpdate || RunState == ERunState::Paused || RunState == ERunState::Running);
		break;
	case ERunState::Paused:
		check(RunState == ERunState::PendingInitialUpdate || RunState == ERunState::Paused || RunState == ERunState::Running);
		break;
	default:
		checkNoEntry();
	}

	RunState = InNewState;
}

void FAnimNextModuleInstance::CopyProxyVariables()
{
	UE::AnimNext::FModuleWriteGuard Guard(this);

	// TODO: we can avoid the copies here by adopting a scheme where we:
	// - Hold double-buffered memory handles
	// - Update the memory handle's ptr to the currently-written double-buffered public variable on write
	// - Swap the memory handles in ExtendedExecuteContext here
	// 
//	if(IAnimNextVariableProxyHost* ProxyHost = Cast<IAnimNextVariableProxyHost>(Object))
	if(ProxyHost)
	{
		// Flip the proxy
		ProxyHost->FlipPublicVariablesProxy(UE::AnimNext::FProxyVariablesContext(*this));

		if(PublicVariablesProxy.bIsDirty)
		{
			// Copy dirty properties
			TConstArrayView<FPropertyBagPropertyDesc> ProxyDescs = Variables.GetPropertyBagStruct()->GetPropertyDescs();
			TConstArrayView<FPropertyBagPropertyDesc> PublicProxyDescs = PublicVariablesProxy.Data.GetPropertyBagStruct()->GetPropertyDescs();
			const uint8* SourceContainerPtr = PublicVariablesProxy.Data.GetValue().GetMemory();
			uint8* TargetContainerPtr = Variables.GetMutableValue().GetMemory();
			for (TConstSetBitIterator<> It(PublicVariablesProxy.DirtyFlags); It; ++It)
			{
				const int32 Index = It.GetIndex();
				const FProperty* SourceProperty = PublicProxyDescs[Index].CachedProperty;
				const FProperty* TargetProperty = ProxyDescs[Index].CachedProperty;
				checkSlow(SourceProperty->GetClass() == TargetProperty->GetClass());
				ProxyDescs[Index].CachedProperty->CopyCompleteValue_InContainer(TargetContainerPtr, SourceContainerPtr);
			}

			// Reset dirty flags
			PublicVariablesProxy.DirtyFlags.SetRange(0, PublicVariablesProxy.DirtyFlags.Num(), false);
			PublicVariablesProxy.bIsDirty = false;
		}
	}

#if ANIMNEXT_TRACE_ENABLED
	bTracedThisFrame = false;
#endif
}

#if ANIMNEXT_TRACE_ENABLED
void FAnimNextModuleInstance::Trace()
{
	if (!bTracedThisFrame)
	{
		TRACE_ANIMNEXT_VARIABLES(this, Object);
		bTracedThisFrame = true;
	}
}
#endif

const UAnimNextModule* FAnimNextModuleInstance::GetModule() const
{
	return CastChecked<UAnimNextModule>(DataInterface);
}

#if WITH_EDITOR
void FAnimNextModuleInstance::OnModuleCompiled()
{
	using namespace UE::AnimNext;

	FGuardValue_Bitfield(bIsRecreatingOnCompile, true);

	ResetBindingsAndInstanceData();
	Initialize();
}
#endif

const FAnimNextModuleInstanceComponent* FAnimNextModuleInstance::TryGetComponent(int32 ComponentNameHash, FName ComponentName) const
{
	UE::AnimNext::FModuleWriteGuard Guard(this);

	if (const TInstancedStruct<FAnimNextModuleInstanceComponent>* InstancedComponent = ComponentMap.FindByHash(ComponentNameHash, ComponentName))
	{
		return InstancedComponent->GetPtr();
	}

	return nullptr;
}
FAnimNextModuleInstanceComponent* FAnimNextModuleInstance::TryGetComponent(int32 ComponentNameHash, FName ComponentName) 
{
	UE::AnimNext::FModuleWriteGuard Guard(this);

	if (TInstancedStruct<FAnimNextModuleInstanceComponent>* InstancedComponent = ComponentMap.FindByHash(ComponentNameHash, ComponentName))
	{
		return InstancedComponent->GetMutablePtr();
	}

	return nullptr;
}

FAnimNextModuleInstanceComponent& FAnimNextModuleInstance::AddComponentInternal(int32 ComponentNameHash, FName ComponentName, TInstancedStruct<FAnimNextModuleInstanceComponent>&& Component)
{
	UE::AnimNext::FModuleWriteGuard Guard(this);

	TInstancedStruct<FAnimNextModuleInstanceComponent>& InstancedComponent = ComponentMap.AddByHash(ComponentNameHash, ComponentName, Component);
	
	FAnimNextModuleInstanceComponent* ModuleInstanceComponent = InstancedComponent.GetMutablePtr();
	check(ModuleInstanceComponent != nullptr);

	return *ModuleInstanceComponent;
}

#if UE_ENABLE_DEBUG_DRAWING
FRigVMDrawInterface* FAnimNextModuleInstance::GetDebugDrawInterface()
{
	UE::AnimNext::FModuleWriteGuard Guard(this);

	return DebugDraw ? &DebugDraw->DrawInterface : nullptr;
}

void FAnimNextModuleInstance::ShowDebugDrawing(bool bInShowDebugDrawing)
{
	UE::AnimNext::FModuleWriteGuard Guard(this);

	if(DebugDraw)
	{
		DebugDraw->SetEnabled(bInShowDebugDrawing);
	}
}
#endif

void FAnimNextModuleInstance::DisableInitializeEvent()
{
	if(InitializeEventIndex != INDEX_NONE)
	{
		check(IsInGameThread());
		check(TickFunctions.IsValidIndex(InitializeEventIndex));
		check(TickFunctions[InitializeEventIndex].EventName == FRigUnit_AnimNextInitializeEvent::EventName);
		TickFunctions[InitializeEventIndex].SetTickFunctionEnable(false);
	}
}

void FAnimNextModuleInstance::RunTaskOnGameThread(TUniqueFunction<void(void)>&& InFunction)
{
	if(IsInGameThread())
	{
		InFunction();
	}
	else
	{
		FFunctionGraphTask::CreateAndDispatchWhenReady(MoveTemp(InFunction), TStatId(), nullptr, ENamedThreads::GameThread);
	}
}

void FAnimNextModuleInstance::GetModuleEventNames(TArray<FString>& OutNames, bool bIncludeInternal)
{
	using namespace UE::AnimNext::Private;

	check(IsInGameThread());			// This function cannot be run concurrently because of static usage
	check(GAllModuleEvents.Num() > 0);	// Call CacheAllModuleEvents before this function
	
	for(const FImplementedModuleEvent& ModuleEvent : GAllModuleEvents)
	{
#if WITH_METADATA
		bool bIsHidden = ModuleEvent.Struct->HasMetaData(FRigVMStruct::HiddenMetaName);
#else
		bool bIsHidden = false;
#endif
	
		if(bIncludeInternal || !bIsHidden)
		{
			OutNames.Add(ModuleEvent.EventName.ToString());
		}
	}
}

UE::AnimNext::FModuleEventTickFunction* FAnimNextModuleInstance::FindTickFunction(FName InEventName)
{
	using namespace UE::AnimNext;

	FModuleWriteGuard Guard(this);

	for(FModuleEventTickFunction& TickFunction : TickFunctions)
	{
		if(TickFunction.EventName == InEventName)
		{
			return &TickFunction;
		}
	}
	return nullptr;
}

const UE::AnimNext::FModuleEventTickFunction* FAnimNextModuleInstance::FindTickFunction(FName InEventName) const
{
	using namespace UE::AnimNext;

	FModuleWriteGuard Guard(this);

	for(const FModuleEventTickFunction& TickFunction : TickFunctions)
	{
		if(TickFunction.EventName == InEventName)
		{
			return &TickFunction;
		}
	}
	return nullptr;
}

void FAnimNextModuleInstance::EndExecution(float InDeltaTime)
{
	UE::AnimNext::FModuleWriteGuard Guard(this);

	// Give the module a chance to handle events
	RaiseTraitEvents(OutputEventList);

	// Give each component a chance to finalize execution
	for(auto It = ComponentMap.CreateIterator(); It; ++It)
	{
		FAnimNextModuleInstanceComponent& Component = It->Value.GetMutable<FAnimNextModuleInstanceComponent>();
		Component.OnEndExecution(InDeltaTime);
	}
}

void FAnimNextModuleInstance::RaiseTraitEvents(const UE::AnimNext::FTraitEventList& EventList)
{
	UE::AnimNext::FModuleWriteGuard Guard(this);

	for(auto It = ComponentMap.CreateIterator(); It; ++It)
	{
		FAnimNextModuleInstanceComponent& Component = It->Value.GetMutable<FAnimNextModuleInstanceComponent>();

		// Event handlers can raise events and as such the list may change while we iterate
		// However, if an event is added while we iterate, we will not visit it
		const int32 NumEvents = EventList.Num();
		for (int32 EventIndex = 0; EventIndex < NumEvents; ++EventIndex)
		{
			const FAnimNextTraitEventPtr Event = EventList[EventIndex];
			if (Event->IsValid())
			{
				Component.OnTraitEvent(*Event);
			}
		}
	}
}

void FAnimNextModuleInstance::AddPrerequisite(FAnimNextModuleInstance& InPrerequisiteInstance)
{
	check(IsInGameThread());

	UE::AnimNext::FModuleWriteGuard Guard(this);

	FPrerequisiteReference* FoundReference = PrerequisiteRefs.FindByPredicate([&InPrerequisiteInstance](const FPrerequisiteReference& InPrerequisiteRef)
	{
		return InPrerequisiteRef.Handle == InPrerequisiteInstance.Handle;
	});

	if(FoundReference)
	{
		FoundReference->ReferenceCount++;
	}
	else
	{
		// Ensure all of our tick functions execute after the prerequisite's end tick function
		EndTickFunction.AddPrerequisite(InPrerequisiteInstance.Object, InPrerequisiteInstance.EndTickFunction);
		for(UE::AnimNext::FModuleEventTickFunction& TickFunction : TickFunctions)
		{
			TickFunction.AddPrerequisite(InPrerequisiteInstance.Object, InPrerequisiteInstance.EndTickFunction);
		}

		PrerequisiteRefs.Add({ InPrerequisiteInstance.Handle, 1});
	}
}

void FAnimNextModuleInstance::RemovePrerequisite(FAnimNextModuleInstance& InPrerequisiteInstance)
{
	check(IsInGameThread());

	UE::AnimNext::FModuleWriteGuard Guard(this);

	int32 FoundIndex = PrerequisiteRefs.IndexOfByPredicate([&InPrerequisiteInstance](const FPrerequisiteReference& InPrerequisiteRef)
	{
		return InPrerequisiteRef.Handle == InPrerequisiteInstance.Handle;
	});

	ensureAlways(FoundIndex != INDEX_NONE);	// Shouldnt really be calling this if we dont have a prerequisite already
	if(FoundIndex != INDEX_NONE)
	{
		FPrerequisiteReference& FoundReference = PrerequisiteRefs[FoundIndex]; 
		FoundReference.ReferenceCount--;
		if(FoundReference.ReferenceCount == 0)
		{
			// Remove dependency on the prerequisite's end tick function
			EndTickFunction.RemovePrerequisite(InPrerequisiteInstance.Object, InPrerequisiteInstance.EndTickFunction);
			for(UE::AnimNext::FModuleEventTickFunction& TickFunction : TickFunctions)
			{
				TickFunction.RemovePrerequisite(InPrerequisiteInstance.Object, InPrerequisiteInstance.EndTickFunction);
			}

			PrerequisiteRefs.RemoveAtSwap(FoundIndex, EAllowShrinking::No);
		}
	}
}

bool FAnimNextModuleInstance::IsPrerequisite(const FAnimNextModuleInstance& InPrerequisiteInstance) const
{
	UE::AnimNext::FModuleWriteGuard Guard(this);
	return PrerequisiteRefs.ContainsByPredicate([&InPrerequisiteInstance](const FPrerequisiteReference& InPrerequisiteRef)
	{
		return InPrerequisiteRef.Handle == InPrerequisiteInstance.Handle;
	});
}

void FAnimNextModuleInstance::ForEachPrerequisite(TFunctionRef<void(FAnimNextModuleInstance& InPrerequisiteInstance)> InFunction) const
{
	UE::AnimNext::FModuleWriteGuard Guard(this);

	if(Pool == nullptr)
	{
		return;
	}

	for(const FPrerequisiteReference& PrerequisiteHandle : PrerequisiteRefs)
	{
		FAnimNextModuleInstance* PrerequisiteInstance = Pool->TryGet(PrerequisiteHandle.Handle);
		if(PrerequisiteInstance == nullptr)
		{
			continue;
		}

		InFunction(*PrerequisiteInstance);
	}
}

void FAnimNextModuleInstance::RunRigVMEvent(FName InEventName, float InDeltaTime)
{
	UE::AnimNext::FModuleWriteGuard PrerequisiteGuard(this);

	URigVM* VM = GetModule()->RigVM;
	if(VM == nullptr)
	{
		return;
	}

	if(!VM->ContainsEntry(InEventName))
	{
		return;
	}

	check(ExtendedExecuteContext.VMHash == VM->GetVMHash());

	FAnimNextExecuteContext& AnimNextContext = ExtendedExecuteContext.GetPublicDataSafe<FAnimNextExecuteContext>();

	// RigVM setup
	AnimNextContext.SetDeltaTime(InDeltaTime);
	AnimNextContext.SetOwningObject(Object);

#if UE_ENABLE_DEBUG_DRAWING
	AnimNextContext.SetDrawInterface(GetDebugDrawInterface());
#endif

	// Insert our context data for the scope of execution
	FAnimNextModuleContextData ContextData(this);
	UE::AnimNext::FScopedExecuteContextData ContextDataScope(AnimNextContext, ContextData);

	// Run the VM for this event
	VM->ExecuteVM(ExtendedExecuteContext, InEventName);
}


TArrayView<UE::AnimNext::FModuleEventTickFunction> FAnimNextModuleInstance::GetTickFunctions()
{
	UE::AnimNext::FModuleWriteGuard PrerequisiteGuard(this);

	return TickFunctions;
}

void FAnimNextModuleInstance::QueueTask(FName InModuleEventName, TUniqueFunction<void(const UE::AnimNext::FModuleTaskContext&)>&& InTaskFunction, UE::AnimNext::ETaskRunLocation InLocation)
{
	using namespace UE::AnimNext;

	TSpscQueue<TUniqueFunction<void(const FModuleTaskContext&)>>* Queue = nullptr;
	FModuleEventTickFunction* FoundTickFunction = nullptr;
	if(TickFunctions.Num() > 0)
	{
		if(InModuleEventName == NAME_None)
		{
			// passing NAME_None means 'any tick function' in this context, so just use the first one
			FoundTickFunction = &TickFunctions[0];
		}
		else
		{
			FoundTickFunction = TickFunctions.FindByPredicate([InModuleEventName](const FModuleEventTickFunction& InTickFunction)
			{
				return InTickFunction.EventName == InModuleEventName;
			});
		}
	}

	if (FoundTickFunction)
	{
		switch (InLocation)
		{
		case ETaskRunLocation::Before:
			Queue = &FoundTickFunction->PreExecuteTasks;
			break;
		case ETaskRunLocation::After:
			Queue = &FoundTickFunction->PostExecuteTasks;
			break;
		}
	}

	if (Queue)
	{
		Queue->Enqueue(MoveTemp(InTaskFunction));
	}
	else
	{
		UE_LOGFMT(LogAnimation, Warning, "QueueTask: Could not find event '{EventName}' in module '{ModuleName}'", InModuleEventName, GetDataInterfaceName());
	}
}

void FAnimNextModuleInstance::QueueTaskOnOtherModule(const UE::AnimNext::FModuleHandle InOtherModuleHandle, FName InModuleEventName, TUniqueFunction<void(const UE::AnimNext::FModuleTaskContext&)>&& InTaskFunction, UE::AnimNext::ETaskRunLocation InLocation)
{
	if (Pool == nullptr)
	{
		return;
	}

	FAnimNextModuleInstance* OtherModuleInstance = Pool->TryGet(InOtherModuleHandle);
	if (OtherModuleInstance == nullptr)
	{
		return;
	}

	OtherModuleInstance->QueueTask(InModuleEventName, MoveTemp(InTaskFunction), InLocation);
}