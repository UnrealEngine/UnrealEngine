// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseContentScope.h"
#include "HAL/IConsoleManager.h"
#include "UObject/GCObject.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "VerseTask.h"
#include "VerseTaskGroup.h"
#include "VerseVM/VVMContentScope.h"
#include "VerseVM/VVMTaskGroup.h"

static int32 GVerseContentScopeMaxActorQuota = 20000;
static FAutoConsoleVariableRef CVerseContentScopeMaxActorQuota(
	TEXT("Verse.ContentScope.ActorQuota"),
	GVerseContentScopeMaxActorQuota,
	TEXT("Limit per content scope for spawning actors\n"),
	ECVF_Default
);

namespace verse
{

class FContentScopeImpl : public FContentScope, public FGCObject
{
public:
	explicit FContentScopeImpl(const UObject* InInstantiationOuter)
		: FContentScope(InInstantiationOuter)
		, AvailableActors(GVerseContentScopeMaxActorQuota)
	{
		SetCreatorDebugNameFromObject(InInstantiationOuter);

		UE_LOGF(LogContentScope, Verbose, "ContentScope: Created [%p] | [%ls]", this, InInstantiationOuter ? *InInstantiationOuter->GetName() : TEXT("[Unknown]"));

#if WITH_EDITOR
		FCoreUObjectDelegates::OnObjectsReplaced.AddRaw(this, &FContentScopeImpl::HandleObjectsReplaced);
		FCoreUObjectDelegates::OnObjectsReinstanced.AddRaw(this, &FContentScopeImpl::HandleObjectsReplaced);
#endif
	}

	virtual ~FContentScopeImpl() override
	{
#if WITH_EDITOR
		FCoreUObjectDelegates::OnObjectsReplaced.RemoveAll(this);
		FCoreUObjectDelegates::OnObjectsReinstanced.RemoveAll(this);
#endif

		if (!WasTerminated())
		{
			Terminate();
		}
	}

	FContentScopeImpl(const FContentScopeImpl& Other) = delete;
	FContentScopeImpl(FContentScopeImpl&& Other) = default;

#if WITH_VERSE_BPVM
	virtual verse::task_group* GetTaskGroup() override
#else
	virtual Verse::VTaskGroup* GetTaskGroup() override
#endif
	{
		if (!TaskGroup && !bTerminated)
		{
			InitializeTaskGroup();
		}
		return TaskGroup.Get();
	}

	virtual bool HasActiveTasks() const override
	{
		return TaskGroup && TaskGroup->HasActiveTasks();
	}

	virtual bool HasContent() const override
	{
		if (AvailableActors < GVerseContentScopeMaxActorQuota)
		{
			return true;
		}

		return HasActiveTasks() || OnContentScopeCleanup.IsBound();
	}

	virtual void Terminate() override
	{
		UE_LOGF(LogContentScope, Verbose, "ContentScope: Terminated [%p] | [%ls (%ls)] HasContent: [%i]", this, InstantiationOuter.IsValid() ? *InstantiationOuter.Get()->GetName() : TEXT("[Unknown]"), *GetCreatorDebugName(), HasContent() ? 1 : 0);

		bTerminated = true;
		OnContentScopeCleanup.Broadcast(bTerminated);
		OnContentScopeCleanup.Clear();

		TerminateTaskGroup();
	}

	virtual void ResetTerminationState() override
	{
		if (bTerminated)
		{
			bTerminated = false;
			InitializeTaskGroup();
		}
	}

	virtual bool ReserveActorFromQuota() override
	{
		if (AvailableActors > 0)
		{
			AvailableActors--;
			return true;
		}
		else
		{
			return false;
		}
	}

	virtual bool CanReserveActorFromQuota() const override
	{
		return AvailableActors > 0;
	}

	virtual void ReleaseActorToQuota() override { AvailableActors++; }

private:
#if WITH_VERSE_BPVM
	void InitializeTaskGroup()
	{
		static int RootTaskGroupNameCounter = 0;
		FName Name("RootTaskGroup");
		Name.SetNumber(RootTaskGroupNameCounter++);

		TaskGroup = NewObject<task_group>(GetTransientPackage(), Name);
		TaskGroup->Initialize();
	}
#else
	AUTORTFM_OPEN void InitializeTaskGroup()
	{
		Verse::FRunningContext Context = Verse::FRunningContextPromise{};
		TaskGroup.SetTransactionally(Context, Verse::VTaskGroup::New(Context));
	}
#endif

	void TerminateTaskGroup()
	{
#if WITH_VERSE_BPVM
		if (TaskGroup != nullptr)
		{
			TaskGroup->TerminateAll();

			task_group* LocalTaskGroup = TaskGroup;
			TaskGroup = nullptr;

			// Note: we're capturing a raw pointer to LocalTaskGroup here in a lambda that will run when the last FContentScopeGuard is popped.
			// This relies on the invariant that UE garbage collection will not run and free the task_group while there is a FContentScopeGuard active.
			FContentScopeGuard::OnInactive([LocalTaskGroup]
				{
					LocalTaskGroup->Shutdown();
				});
		}
#else
		if (TaskGroup != nullptr)
		{
			// Task termination is transactionally-unsafe.
			UE_AUTORTFM_ONCOMMIT(this)
			{
				Verse::FAllocationContext Context = Verse::FAllocationContextPromise{};
				TaskGroup->TerminateAll(Context);
				TaskGroup.Reset();
			};
		}
#endif // WITH_VERSE_BPVM
	}


#if WITH_EDITOR
	void HandleObjectsReplaced(const TMap<UObject*, UObject*>& OldToNewInstanceMap)
	{
#if WITH_VERSE_BPVM
		if (UObject* const* Replaced = OldToNewInstanceMap.Find(TaskGroup))
		{
			bool WasInitialized = TaskGroup->IsInitialized();

			if (WasInitialized)
			{
				TaskGroup->Shutdown();
			}

			TaskGroup = Cast<verse::task_group>(*Replaced);

			if (WasInitialized)
			{
				TaskGroup->Initialize();
			}
		}
#else
		// VTaskGroups aren't UObjects, so they can't be affected by UObject replacement.
#endif
	}
#endif

	// FSerializableObject interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override
	{
#if WITH_VERSE_BPVM
		Collector.AddReferencedObject(TaskGroup);
#else
		Collector.AddReferencedVerseValue(TaskGroup);
#endif
	}

	virtual FString GetReferencerName() const override
	{
		return CreatorDebugName;
	}
	// End of FSerializableObject interface

#if WITH_VERSE_BPVM
	TObjectPtr<verse::task_group> TaskGroup;
#else
	Verse::TWriteBarrier<Verse::VTaskGroup> TaskGroup;
#endif
	int32 AvailableActors = 0;
};

TSharedRef<FContentScope> MakeContentScope(const UObject* InstantiationOuter)
{
	return MakeShared<FContentScopeImpl>(InstantiationOuter);
}

FTransientContentScopeGuard::FTransientContentScopeGuard(UObject* InInstantiationOuter)
	: ContentScope(MakeContentScope(InInstantiationOuter))
	, ScopeGuard(InPlace, ContentScope.ToSharedRef())
{
}

FTransientContentScopeGuard::~FTransientContentScopeGuard()
{
	ScopeGuard.Reset();
	FContentScopeGuard::ScheduleTerminateContentScope(ContentScope.ToSharedRef());
}

} // namespace verse
