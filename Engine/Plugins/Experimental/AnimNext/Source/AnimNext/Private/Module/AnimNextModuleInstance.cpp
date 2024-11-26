// Copyright Epic Games, Inc. All Rights Reserved.

#include "Module/AnimNextModuleInstance.h"

#if UE_ENABLE_DEBUG_DRAWING
#include "AnimNextDebugDraw.h"
#endif
#include "Engine/World.h"
#include "AnimNextStats.h"
#include "Async/TaskGraphInterfaces.h"
#include "SceneInterface.h"
#include "Algo/TopologicalSort.h"
#include "Logging/StructuredLog.h"
#include "Misc/EnumerateRange.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "Module/ProxyVariablesContext.h"
#include "UObject/UObjectIterator.h"
#include "Variables/IAnimNextVariableProxyHost.h"

DEFINE_STAT(STAT_AnimNext_InitializeInstance);

FAnimNextModuleInstance::FAnimNextModuleInstance() = default;

FAnimNextModuleInstance::FAnimNextModuleInstance(
		UAnimNextModule* InModule,
		UObject* InObject,
		EAnimNextModuleInitMethod InInitMethod)
	: Object(InObject)
	, RunState(ERunState::None)
	, InitMethod(InInitMethod)
{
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

void FAnimNextModuleInstance::ResetBindingsAndInstanceData()
{
	using namespace UE::AnimNext;

	check(IsInGameThread());

	TransitionToRunState(ERunState::None);

	for (FModuleEventTickFunction& TickFunction : TickFunctions)
	{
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

void FAnimNextModuleInstance::Invalidate()
{
	using namespace UE::AnimNext;

	ResetBindingsAndInstanceData();

	DataInterface = nullptr;
	Object = nullptr;
	Handle.Reset();
}

void FAnimNextModuleInstance::ClearTickFunctionPauseFlags()
{
	using namespace UE::AnimNext;

	check(IsInGameThread());

	for (FModuleEventTickFunction& TickFunction : TickFunctions)
	{
		TickFunction.bTickEvenWhenPaused = false;
	}
	EndTickFunction.bTickEvenWhenPaused = false;
}

void FAnimNextModuleInstance::QueueInputTraitEvent(FAnimNextTraitEventPtr Event)
{
	InputEventList.Push(MoveTemp(Event));
}

void FAnimNextModuleInstance::QueueOutputTraitEvent(FAnimNextTraitEventPtr Event)
{
	OutputEventList.Push(MoveTemp(Event));
}

void FAnimNextModuleInstance::Enable(bool bInEnabled)
{
	using namespace UE::AnimNext;

	check(IsInGameThread());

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
	// TODO: we can avoid the copies here by adopting a scheme where we:
	// - Hold double-buffered memory handles
	// - Update the memory handle's ptr to the currently-written double-buffered public variable on write
	// - Swap the memory handles in ExtendedExecuteContext here
	if(IAnimNextVariableProxyHost* ProxyHost = Cast<IAnimNextVariableProxyHost>(Object))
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
}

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

const FModuleInstanceComponent* FAnimNextModuleInstance::TryGetComponent(int32 ComponentNameHash, FName ComponentName) const
{
	if (const TInstancedStruct<FModuleInstanceComponent>* InstancedComponent = ComponentMap.FindByHash(ComponentNameHash, ComponentName))
	{
		return InstancedComponent->GetPtr();
	}

	return nullptr;
}
FModuleInstanceComponent* FAnimNextModuleInstance::TryGetComponent(int32 ComponentNameHash, FName ComponentName) 
{
	if (TInstancedStruct<FModuleInstanceComponent>* InstancedComponent = ComponentMap.FindByHash(ComponentNameHash, ComponentName))
	{
		return InstancedComponent->GetMutablePtr();
	}

	return nullptr;
}

FModuleInstanceComponent& FAnimNextModuleInstance::AddComponentInternal(int32 ComponentNameHash, FName ComponentName, TInstancedStruct<FModuleInstanceComponent>&& Component)
{
	TInstancedStruct<FModuleInstanceComponent>& InstancedComponent = ComponentMap.AddByHash(ComponentNameHash, ComponentName, Component);
	
	FModuleInstanceComponent* ModuleInstanceComponent = InstancedComponent.GetMutablePtr();
	check(ModuleInstanceComponent != nullptr);

	return *ModuleInstanceComponent;
}

#if UE_ENABLE_DEBUG_DRAWING
FRigVMDrawInterface* FAnimNextModuleInstance::GetDebugDrawInterface()
{
	return DebugDraw ? &DebugDraw->DrawInterface : nullptr;
}

void FAnimNextModuleInstance::ShowDebugDrawing(bool bInShowDebugDrawing)
{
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
	
	for(FModuleEventTickFunction& TickFunction : TickFunctions)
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
	// Give the module a chance to handle events
	RaiseTraitEvents(OutputEventList);

	// Give each component a chance to finalize execution
	for(auto It = ComponentMap.CreateIterator(); It; ++It)
	{
		FModuleInstanceComponent& Component = It->Value.GetMutable<FModuleInstanceComponent>();
		Component.OnEndExecution(InDeltaTime);
	}
}

void FAnimNextModuleInstance::RaiseTraitEvents(const UE::AnimNext::FTraitEventList& EventList)
{
	for(auto It = ComponentMap.CreateIterator(); It; ++It)
	{
		FModuleInstanceComponent& Component = It->Value.GetMutable<FModuleInstanceComponent>();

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

void FAnimNextModuleInstance::RunRigVMEvent(FName InEventName, float InDeltaTime)
{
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