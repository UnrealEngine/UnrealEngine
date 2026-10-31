// Copyright Epic Games, Inc. All Rights Reserved.

#include "SolarisLatentTask.h"

#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#if WITH_ENGINE
#include "Engine/Engine.h"
#include "Engine/LatentActionManager.h"
#include "Engine/World.h"
#endif

#if WITH_VERSE_BPVM
#include "VerseVM/VVMContentScope.h"
#include "VerseVM/VVMRuntimeError.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(SolarisLatentTask)

namespace Verse::LatentTask
{
	const FName CompletedFunctionName("OnLatentActionCompleted");

	static const FStructProperty* FindLatentInfoParameter(const UFunction& Function)
	{
#if WITH_ENGINE
		for (TFieldIterator<FStructProperty> ParamIt(&Function, EFieldIterationFlags::None); ParamIt && ParamIt->HasAnyPropertyFlags(CPF_Parm); ++ParamIt)
		{
			if (!ParamIt->HasAnyPropertyFlags(CPF_ReturnParm) && ParamIt->Struct == FLatentActionInfo::StaticStruct())
			{
				return *ParamIt;
			}
		}
#endif
		return nullptr;
	}

	bool IsLatentFunction(const UFunction& Function)
	{
		if (FindLatentInfoParameter(Function) == nullptr)
		{
			return false;
		}
#if WITH_EDITORONLY_DATA
		return Function.HasMetaData(TEXT("Latent"));
#else
		return true;
#endif
	}

	bool IsLatentInfoParameter(const UFunction& Function, const FProperty& Parameter)
	{
		return IsLatentFunction(Function) && FindLatentInfoParameter(Function) == &Parameter;
	}
}

#if WITH_VERSE_BPVM

/** In the task's user data, so that freeing the task (cancel, terminate, completion) removes a pending action. */
struct FLatentCallTaskOnFree
{
	explicit FLatentCallTaskOnFree(ULatentCallTask* InTask) : Task(InTask)
	{
	}

	FLatentCallTaskOnFree(const FLatentCallTaskOnFree&) = delete;

	~FLatentCallTaskOnFree()
	{
		Task->RemovePendingAction();
	}

	ULatentCallTask* Task;
};

void ULatentCallTask::Initialize(UFunction& InFunction, FName InWorldContextParameterName)
{
	if (!ensure(Function == nullptr && Parms == nullptr))
	{
		return;
	}
	Function = &InFunction;
	WorldContextParameterName = InWorldContextParameterName;
	const int32 Size = FMath::Max<int32>(InFunction.ParmsSize, 1);
	Parms = static_cast<uint8*>(FMemory::Malloc(Size, 16));
	FMemory::Memzero(Parms, Size);
	for (TFieldIterator<FProperty> ParamIt(&InFunction, EFieldIterationFlags::None); ParamIt && ParamIt->HasAnyPropertyFlags(CPF_Parm); ++ParamIt)
	{
		ParamIt->InitializeValue_InContainer(Parms);
	}
}

void* ULatentCallTask::FindParameter(FName Name, const FProperty** OutParameter) const
{
	const FProperty* Parameter = (Function && Parms) ? Function->FindPropertyByName(Name) : nullptr;
	if (OutParameter)
	{
		*OutParameter = Parameter;
	}
	return Parameter ? Parameter->ContainerPtrToValuePtr<void>(Parms) : nullptr;
}

uint64 ULatentCallTask::Update()
{
	// Runtime errors raised here belong to the task's scope.
	TOptional<verse::FContentScopeGuard> Guard;
	if (_ContentScope.IsValid())
	{
		Guard.Emplace(_ContentScope.ToSharedRef());
	}

	if (_Phase != EPhase::Active || bCalled)
	{
		// Re-entered: still waiting, or done.
		return static_cast<uint64>((bPending && _Phase == EPhase::Active) ? ECoroutineResult::Suspend : ECoroutineResult::Complete);
	}

	bCalled = true;

#if WITH_ENGINE
	if (Function == nullptr || Parms == nullptr)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_NativeInternal, TEXT("The latent call task `%s` has no latent function."), *GetName());
		return static_cast<uint64>(ECoroutineResult::Complete);
	}

	const bool bIsInstanceMethod = !Function->HasAnyFunctionFlags(FUNC_Static);
	if (bIsInstanceMethod && Receiver == nullptr)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_NativeInternal, TEXT("Called the latent function `%s` on a null object."), *Function->GetName());
		return static_cast<uint64>(ECoroutineResult::Complete);
	}

	// The world context: the task's scope's instantiation outer (an actor under the BPVerse per-actor scopes), what
	// FCodeGenerator::EmitWorldContext passes to a synchronous call. The action is registered in the world the function
	// finds from it, or from the receiver of an instance method without a world context. The parameter is found by the
	// name the code generator recorded (the `WorldContext` metadata is editor-only), as results are (FindParameter).
	UObject* ScopeContext = _ContentScope.IsValid() ? const_cast<UObject*>(_ContentScope->GetWorldContext()) : nullptr;
	const FObjectPropertyBase* WorldContextParameter = WorldContextParameterName.IsNone()
		? nullptr
		: CastField<FObjectPropertyBase>(Function->FindPropertyByName(WorldContextParameterName));
	if (!WorldContextParameterName.IsNone() && WorldContextParameter == nullptr)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_NativeInternal, TEXT("The latent function `%s` has no object parameter `%s` to take the world context."), *Function->GetName(), *WorldContextParameterName.ToString());
		return static_cast<uint64>(ECoroutineResult::Complete);
	}

	UObject* WorldSource = (WorldContextParameter || !bIsInstanceMethod) ? ScopeContext : Receiver.Get();
	UWorld* WorldPtr = (WorldSource && GEngine) ? GEngine->GetWorldFromContextObject(WorldSource, EGetWorldErrorMode::LogAndReturnNull) : nullptr;
	if (WorldPtr == nullptr)
	{
		RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_NativeInternal, TEXT("The latent function `%s` was called with no world to run in."), *Function->GetName());
		return static_cast<uint64>(ECoroutineResult::Complete);
	}

	World = WorldPtr;

	if (WorldContextParameter)
	{
		WorldContextParameter->SetObjectPropertyValue_InContainer(Parms, ScopeContext);
	}

	static int32 NextUUID = 0;
	UUID = (++NextUUID > 0) ? NextUUID : (NextUUID = 1); // Never INDEX_NONE (FLatentActionInfo's "no node").
	if (const FStructProperty* LatentInfoParameter = Verse::LatentTask::FindLatentInfoParameter(*Function))
	{
		*LatentInfoParameter->ContainerPtrToValuePtr<FLatentActionInfo>(Parms) = FLatentActionInfo(/*Linkage*/ 0, UUID, *Verse::LatentTask::CompletedFunctionName.ToString(), this);
	}

	// Pending across the call, so that a cancel from inside it removes whatever got registered.
	bPending = true;
	_UserData.New<FLatentCallTaskOnFree>(this);

	UObject* Target = bIsInstanceMethod ? Receiver.Get() : Function->GetOuterUClass()->GetDefaultObject();
	// As the synchronous reflected call: a non-final method dispatches by name, reaching a Blueprint or Verse override,
	// which has the overridden function's parameter layout.
	UFunction* Callee = (bIsInstanceMethod && !Function->HasAnyFunctionFlags(FUNC_Final)) ? Target->FindFunctionChecked(Function->GetFName()) : Function.Get();
	Target->ProcessEvent(Callee, Parms);

	// The call may have ended the task (a runtime error terminating its scope frees it).
	if (_Phase != EPhase::Active || !bPending)
	{
		return static_cast<uint64>(ECoroutineResult::Complete);
	}
	if (WorldPtr->GetLatentActionManager().GetNumActionsForObject(this) > 0)
	{
		_bEverSuspended = true;
		return static_cast<uint64>(ECoroutineResult::Suspend);
	}

	// No action was registered (the function returned early): done at once, results as the call left them.
	bPending = false;
#endif // WITH_ENGINE
	return static_cast<uint64>(ECoroutineResult::Complete);
}

void ULatentCallTask::OnLatentActionCompleted(int32 Linkage)
{
	// Stale calls: the task already completed, was cancelled, or never waited.
	if (_Phase != EPhase::Active || !bPending)
	{
		return;
	}
	// The completing action is already off the manager; the outputs it wrote are in the parameter block.
	bPending = false;

	// As TVerseCall::Return: before the first suspension the caller is still on the stack and reads the result from
	// Update's return; afterwards it has suspended on this task and is resumed.
	if (_bEverSuspended)
	{
		Complete();
	}
}

void ULatentCallTask::RemovePendingAction()
{
#if WITH_ENGINE
	if (bPending)
	{
		bPending = false;
		if (UWorld* WorldPtr = World.Get())
		{
			// Only queued: the manager drops the action at the start of its next pass. Until then it may still run
			// (when the cancel came from another action's callback in the same pass) and write an output into the
			// parameter block, which lives until this object is destroyed.
			WorldPtr->GetLatentActionManager().RemoveActionsForObject(this);
		}
	}
#endif
}

void ULatentCallTask::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);
	ULatentCallTask* This = static_cast<ULatentCallTask*>(InThis);
	Collector.AddReferencedObject(This->Function, This);
	Collector.AddReferencedObject(This->Receiver, This);
	if (This->Function && This->Parms)
	{
		Collector.AddPropertyReferences(This->Function, This->Parms, This);
	}
}

void ULatentCallTask::BeginDestroy()
{
	// The user data refers to this object; delete it now rather than from verse::task's destructor.
	_UserData.Delete();
	RemovePendingAction();
	if (Parms)
	{
		// At exit the native function may already be gone; leak the parameters' contents rather than touch it.
		if (Function && !GExitPurge)
		{
			for (TFieldIterator<FProperty> ParamIt(Function, EFieldIterationFlags::None); ParamIt && ParamIt->HasAnyPropertyFlags(CPF_Parm); ++ParamIt)
			{
				ParamIt->DestroyValue_InContainer(Parms);
			}
		}
		FMemory::Free(Parms);
		Parms = nullptr;
	}
	Super::BeginDestroy();
}

#endif // WITH_VERSE_BPVM
