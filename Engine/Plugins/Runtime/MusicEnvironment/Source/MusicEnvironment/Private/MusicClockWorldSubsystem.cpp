// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MusicClockWorldSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "MusicEnvironmentSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MusicClockWorldSubsystem)

UMusicClockWorldSubsystem* UMusicClockWorldSubsystem::Get(const UObject* WorldContextObject)
{
	if (!WorldContextObject || !GEngine)
	{
		return nullptr;
	}
	const UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull);
	return World ? World->GetSubsystem<UMusicClockWorldSubsystem>() : nullptr;
}

TArray<FTaggedMusicClock> UMusicClockWorldSubsystem::GetAllTaggedClocks() const
{
	TArray<FTaggedMusicClock> Result;
	Result.Reserve(TaggedClocks.Num());
	for (const TPair<FGameplayTag, TWeakInterfacePtr<IMusicEnvironmentClockSource>>& Entry : TaggedClocks)
	{
		if (Entry.Value.IsValid())
		{
			FTaggedMusicClock& TaggedClock = Result.AddDefaulted_GetRef();
			TaggedClock.Tag = Entry.Key;
			TaggedClock.Clock = Entry.Value.ToScriptInterface();
		}
	}
	return Result;
}

TArray<FTaggedMusicClock> UMusicClockWorldSubsystem::FindClocksMatching(const FGameplayTag& Tag, bool bExactMatch) const
{
	TArray<FTaggedMusicClock> Result;
	if (bExactMatch)
	{
		const TWeakInterfacePtr<IMusicEnvironmentClockSource>* Clock = TaggedClocks.Find(Tag);
		if (Clock && Clock->IsValid())
		{
			FTaggedMusicClock& TaggedClock = Result.AddDefaulted_GetRef();
			TaggedClock.Tag = Tag;
			TaggedClock.Clock = Clock->ToScriptInterface();
		}
		return Result;
	}
	for (const TPair<FGameplayTag, TWeakInterfacePtr<IMusicEnvironmentClockSource>>& Entry : TaggedClocks)
	{
		if (Entry.Value.IsValid() && Entry.Key.MatchesTag(Tag))
		{
			FTaggedMusicClock& TaggedClock = Result.AddDefaulted_GetRef();
			TaggedClock.Tag = Entry.Key;
			TaggedClock.Clock = Entry.Value.ToScriptInterface();
		}
	}
	return Result;
}

bool UMusicClockWorldSubsystem::AddTaggedClock(const FGameplayTag& Tag, TScriptInterface<IMusicEnvironmentClockSource> InClock)
{
	return AddTaggedClock(Tag, InClock.GetObject());
}

bool UMusicClockWorldSubsystem::AddTaggedClock(const FGameplayTag& Tag, UObject* InClock)
{
	if (!Tag.IsValid())
	{
		UE_LOGF(LogMusicEnvironment, Warning, "AddTaggedClock: ignoring '%ls' because the tag is invalid.", *GetNameSafe(InClock));
		return false;
	}
	if (!CanRegisterClock(InClock, TEXT("AddTaggedClock")))
	{
		return false;
	}

	if (UObject* ExistingClock = GetLiveTaggedClock(Tag))
	{
		if (ExistingClock == InClock)
		{
			return true;
		}
		UE_LOGF(LogMusicEnvironment, Warning, "The clock tagged '%ls' is being replaced by '%ls'.", *Tag.ToString(), *GetNameSafe(InClock));
	}
	TaggedClocks.Add(Tag, TWeakInterfacePtr<IMusicEnvironmentClockSource>(InClock));
	BroadcastTaggedClockChanged(Tag, InClock);
	return true;
}

void UMusicClockWorldSubsystem::RemoveTaggedClock(TScriptInterface<IMusicEnvironmentClockSource> InClock)
{
	RemoveTaggedClock(InClock.GetObject());
}

void UMusicClockWorldSubsystem::RemoveTaggedClock(UObject* InClock)
{
	if (!InClock)
	{
		return;
	}
	TArray<FGameplayTag> RemovedTags;
	for (TMap<FGameplayTag, TWeakInterfacePtr<IMusicEnvironmentClockSource>>::TIterator It = TaggedClocks.CreateIterator(); It; ++It)
	{
		if (It.Value().GetWeakObjectPtr().Get(true) == InClock)
		{
			RemovedTags.Add(It.Key());
			It.RemoveCurrent();
		}
	}
	for (const FGameplayTag& Tag : RemovedTags)
	{
		BroadcastTaggedClockChanged(Tag, nullptr);
	}
}

void UMusicClockWorldSubsystem::RemoveClockWithTag(const FGameplayTag& Tag)
{
	if (TaggedClocks.Remove(Tag) > 0)
	{
		BroadcastTaggedClockChanged(Tag, nullptr);
	}
}

TScriptInterface<IMusicEnvironmentClockSource> UMusicClockWorldSubsystem::GetGlobalMusicClockAuthority() const
{
	for (int32 Index = GlobalClockSourceStack.Num() - 1; Index >= 0; --Index)
	{
		if (GlobalClockSourceStack[Index].IsValid())
		{
			return GlobalClockSourceStack[Index].ToScriptInterface();
		}
	}
	return nullptr;
}

bool UMusicClockWorldSubsystem::PushGlobalMusicClockAuthority(TScriptInterface<IMusicEnvironmentClockSource> InClock)
{
	return PushGlobalMusicClockAuthority(InClock.GetObject());
}

bool UMusicClockWorldSubsystem::PushGlobalMusicClockAuthority(UObject* InClock)
{
	if (!CanRegisterClock(InClock, TEXT("PushGlobalMusicClockAuthority")))
	{
		return false;
	}
	GlobalClockSourceStack.Add(TWeakInterfacePtr<IMusicEnvironmentClockSource>(InClock));
	BroadcastAuthorityIfChanged();
	return true;
}

void UMusicClockWorldSubsystem::RemoveGlobalClockAuthority(TScriptInterface<IMusicEnvironmentClockSource> InClock)
{
	RemoveGlobalClockAuthority(InClock.GetObject());
}

void UMusicClockWorldSubsystem::RemoveGlobalClockAuthority(UObject* InClock)
{
	if (!InClock)
	{
		return;
	}
	GlobalClockSourceStack.RemoveAll([InClock](const TWeakInterfacePtr<IMusicEnvironmentClockSource>& Entry) { return Entry.GetWeakObjectPtr().Get(true) == InClock; });
	BroadcastAuthorityIfChanged();
}

void UMusicClockWorldSubsystem::PopMusicClockAuthority()
{
	while (!GlobalClockSourceStack.IsEmpty() && !GlobalClockSourceStack.Last().IsValid())
	{
		GlobalClockSourceStack.Pop(EAllowShrinking::No);
	}
	if (!GlobalClockSourceStack.IsEmpty())
	{
		GlobalClockSourceStack.Pop(EAllowShrinking::No);
	}
	BroadcastAuthorityIfChanged();
}

void UMusicClockWorldSubsystem::Deinitialize()
{
	OnDeinitialize.Broadcast();
	OnDeinitialize.Clear();
	OnTaggedClockChanged.Clear();
	OnAuthorityChanged.Clear();
	OnTaggedClockAddedBP.Clear();
	OnTaggedClockRemovedBP.Clear();
	OnAuthorityChangedBP.Clear();
	PendingFunctions.Reset();
	TaggedClocks.Reset();
	GlobalClockSourceStack.Reset();
	LastAuthority = FObjectKey();

	Super::Deinitialize();
}

void UMusicClockWorldSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	TArray<FGameplayTag> DeadTags;
	for (TMap<FGameplayTag, TWeakInterfacePtr<IMusicEnvironmentClockSource>>::TIterator It = TaggedClocks.CreateIterator(); It; ++It)
	{
		if (!It.Value().IsValid())
		{
			DeadTags.Add(It.Key());
			It.RemoveCurrent();
		}
	}
	GlobalClockSourceStack.RemoveAll([](const TWeakInterfacePtr<IMusicEnvironmentClockSource>& Entry) { return !Entry.IsValid(); });

	for (const FGameplayTag& Tag : DeadTags)
	{
		BroadcastTaggedClockChanged(Tag, nullptr);
	}
	BroadcastAuthorityIfChanged();
}

bool UMusicClockWorldSubsystem::IsTickable() const
{
	return !TaggedClocks.IsEmpty() || !GlobalClockSourceStack.IsEmpty();
}

TStatId UMusicClockWorldSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UMusicClockWorldSubsystem, STATGROUP_Tickables);
}

bool UMusicClockWorldSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return Super::DoesSupportWorldType(WorldType) || WorldType == EWorldType::EditorPreview || WorldType == EWorldType::GamePreview;
}

bool UMusicClockWorldSubsystem::CanRegisterClock(const UObject* InClock, const TCHAR* Caller) const
{
	if (!IsValid(InClock))
	{
		UE_LOGF(LogMusicEnvironment, Warning, "%ls: '%ls' is null or being destroyed.", Caller, *GetNameSafe(InClock));
		return false;
	}
	if (!InClock->Implements<UMusicEnvironmentClockSource>())
	{
		UE_LOGF(LogMusicEnvironment, Warning, "%ls: '%ls' is not a music clock source.", Caller, *GetNameSafe(InClock));
		return false;
	}
	if (InClock->GetWorld() != GetWorld())
	{
		UE_LOGF(LogMusicEnvironment, Warning, "%ls: '%ls' belongs to world '%ls', not '%ls'.", Caller, *GetNameSafe(InClock), *GetNameSafe(InClock->GetWorld()), *GetNameSafe(GetWorld()));
		return false;
	}
	return true;
}

void UMusicClockWorldSubsystem::BroadcastTaggedClockChanged(const FGameplayTag& Tag, UObject* Clock)
{
	RunInBroadcastOrder([this, Tag, Clock = TScriptInterface<IMusicEnvironmentClockSource>(Clock)]()
	{
		OnTaggedClockChanged.Broadcast(Tag, Clock);
		if (Clock)
		{
			OnTaggedClockAddedBP.Broadcast(Tag, Clock);
		}
		else
		{
			OnTaggedClockRemovedBP.Broadcast(Tag);
		}
	});
}

void UMusicClockWorldSubsystem::BroadcastAuthorityIfChanged()
{
	const TScriptInterface<IMusicEnvironmentClockSource> Authority = GetGlobalMusicClockAuthority();
	const FObjectKey AuthorityKey(Authority.GetObject());
	if (AuthorityKey != LastAuthority)
	{
		LastAuthority = AuthorityKey;
		RunInBroadcastOrder([this, Authority]()
		{
			OnAuthorityChanged.Broadcast(Authority);
			OnAuthorityChangedBP.Broadcast(Authority);
		});
	}
}

void UMusicClockWorldSubsystem::RunInBroadcastOrder(TFunction<void()>&& Function)
{
	PendingFunctions.Add(MoveTemp(Function));
	if (bIsRunningPending)
	{
		return;
	}
	TGuardValue<bool> RunningGuard(bIsRunningPending, true);
	for (int32 Index = 0; Index < PendingFunctions.Num(); ++Index)
	{
		// Calling the function can grow the array, so move it out of the array before calling it.
		const TFunction<void()> Pending = MoveTemp(PendingFunctions[Index]);
		Pending();
	}
	PendingFunctions.Reset();
}

UObject* UMusicClockWorldSubsystem::GetLiveTaggedClock(const FGameplayTag& Tag) const
{
	const TWeakInterfacePtr<IMusicEnvironmentClockSource>* Clock = TaggedClocks.Find(Tag);
	return Clock && Clock->IsValid() ? Clock->GetObject() : nullptr;
}
