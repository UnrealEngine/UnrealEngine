// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModifierStack/EntitySkeletonModifierStackImpl.h"

#include "EntitySkeletalAnimation.h"
#include "Injection/InjectionUtils.h"
#include "Module/AnimNextModuleInitMethod.h"
#include "VerseModifierStack.h"
#include "Injection/InjectionSiteTrait.h"
#include "Cancelable.h"
#include "Entity.h"
#include "EntityModifierStackAsset.h"
#include "UAFGraphFactoryAsset_SkeletonModifier.h"
#include "EntityVerseEngineSubsystem.h"
#include "IEntitySkeletonModifierImplInterface.h"
#include "LayerStackTrait.h"
#include "ReplicationEntityComponent.h"
#include "Module/AnimNextModuleInstance.h"
#include "UAF/UAFAssetFactory.h"
#include "Utils/ContentScopeRepository.h"
#include "EntityEasingModifier.h"
#include "EntityModifiersUtils.h"

FUAFWeakSystemReference UEntitySkeletonModifierStackImpl::GetSystemReference() const
{
	return FUAFWeakSystemReference(SystemReference);
}

void UEntitySkeletonModifierStackImpl::OnModifierAdded(const FVerseModifierStackEntry& InEntry)
{
	AddReplicatedData(InEntry);
	BeginSimulationForEntry(InEntry);
}

void UEntitySkeletonModifierStackImpl::OnModifierRemoved(const FVerseModifierStackEntry& InEntry)
{
	EndSimulationForEntry(InEntry);
	RemoveReplicatedData(InEntry);
}

void UEntitySkeletonModifierStackImpl::OnModifiersChanged()
{
	UpdateStackMirror();
}

void UEntitySkeletonModifierStackImpl::UpdateStackMirror() const
{
	if (!verse::SkeletalAnimation::IsOutputObservable(GetStack()))
	{
		return;
	}

	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntitySkeletonModifierStackImpl::UpdateStackMirror: Stack:", *verse::Modifiers::NetModeToString(this));

	// Build the mirrored set of stack entries
	TArray<FUAFLayerStackElement> Elements;
	const int32 NumEntries = GetNumStackEntries();
	Elements.Reserve(NumEntries);
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		const TOptional<FVerseModifierStackEntry> Entry = GetStackEntry(EntryIndex);
		if (Entry.IsSet())
		{
			TInterfaceInstance<verse::modifier> Modifier = Entry.GetValue().GetModifier();
			if (const IEntitySkeletonModifierImplInterface* SkeletonModifier = verse::skeletal_animation::GetImplForModifier(Modifier))
			{
				// Dont create this mirrored entry unless a graph reference is there to use - we may have deferred loading assets
				const UE::UAF::FWeakAnimGraphReference& GraphReference = SkeletonModifier->GetGraphReference(Modifier);
				if (GraphReference.IsValid())
				{
					FUAFLayerStackElement NewElement;
					NewElement.ElementDesc.Asset = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFGraphFactoryAsset>(Modifier.GetObject());
					NewElement.ElementDesc.WeakGraphReference = UE::UAF::FWeakAnimGraphReference(GraphReference);
					Elements.Add(MoveTemp(NewElement));

					auto GetAnimNameInModifier = [&Modifier]() -> FString
					{
						if (verse::easing_modifier* EasingModifier = Cast<verse::easing_modifier>(Modifier.GetObject().Get()))
						{
							if (verse::skeletal_animation* SkelAnim = Cast<verse::skeletal_animation>(EasingModifier->Target.Get().GetObject().Get()))
							{
								TValueOrError<UObject*, verse::skeletal_animation::EAssetError> Result = SkelAnim->GetUEAsset();
								if (Result.HasValue())
								{
									return Result.GetValue()->GetName();
								}
							}
						}

						return FString(TEXT("Unknown"));
					};

					UE_LOGF(LogEntitySkeletalAnimation, Verbose, "\t[%d]: %ls", EntryIndex, *GetAnimNameInModifier());
				}
			}
		}
	}

	// Send entries to system component
	SystemReference.QueueInputTraitEvent(MakeShared<UE::UAF::FLayerStack_RefreshEvent>(MoveTemp(Elements)));
}

void UEntitySkeletonModifierStackImpl::OnTimelineFinished(TInterfaceInstance<verse::modifier> InModifier) const
{
	verse::entity* Entity = GetTypedOuter<verse::entity>();
	check(Entity);

#if WITH_SERVER_CODE
	// Call back into Verse to cancel the modifier (only on servers/standalone - stack entry removal happens via replication on clients)
	UWorld* World = Entity->GetWorld();
	if (World->IsNetMode(NM_DedicatedServer) || World->IsNetMode(NM_Standalone))
	{
		// Call cancel on all entries that use the modifier
		const int32 NumEntries = GetNumStackEntries();
		for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
		{
			const TOptional<FVerseModifierStackEntry> Entry = GetStackEntry(EntryIndex);
			if (Entry.IsSet() && Entry.GetValue().GetModifier().GetObject() == InModifier.GetObject())
			{
				UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), Entity->GetRootEntity());
				Entry.GetValue().GetCancelable()->Cancel(verse::FExecutionContext::GetActiveContext());
			}
		}
	}
#endif
}

void UEntitySkeletonModifierStackImpl::OnAddedToWorld()
{
	if (verse::SkeletalAnimation::IsOutputObservable(GetStack()))
	{
		SystemReference = UE::UAF::FSystemReference(FUAFGraphFactoryAsset_EntitySkeletonModifierStack(GetStack()), GetStack(), EAnimNextModuleInitMethod::InitializeAndPauseInEditor);
	}

	Super::OnAddedToWorld();

	if (verse::SkeletalAnimation::IsOutputObservable(GetStack()))
	{
		UpdateStackMirror();

#if WITH_EDITOR
		SystemReference.RunInitialTickInEditor();
#endif
	}
}

void UEntitySkeletonModifierStackImpl::OnRemoveFromWorld()
{
	Super::OnRemoveFromWorld();

	SystemReference.Reset();
}

