// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/EntityModifierRelevancyProcessor.h"

#include "EntityModifierBase.h"
#include "EntityModifiersUtils.h"
#include "IEntityModifierRelevancyTarget.h"
#include "Mass/ExecutionContext.h"
#include "Engine/World.h"
#include "Mass/EntityModifierRelevancyFragment.h"
#include "Verse.Verse.gen.h"

UEntityModifierRelevancyProcessor::UEntityModifierRelevancyProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, EntityQuery(*this)
{
	bRequiresGameThreadExecution = false;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::All);
}

void UEntityModifierRelevancyProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FEntityModifierRelevancyFragment>(EMassFragmentAccess::ReadWrite);
}

void UEntityModifierRelevancyProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	const UObject* EntityManagerOwner = ExecutionContext.GetEntityManagerChecked().GetOwner();
	check(EntityManagerOwner);

	const bool bIsServer = GetWorld()->IsNetMode(NM_DedicatedServer);

	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[bIsServer](FMassExecutionContext& Context)
		{
			TArrayView<FEntityModifierRelevancyFragment> RelevancyFragments = Context.GetMutableFragmentView<FEntityModifierRelevancyFragment>();

			struct FDeferredCommand
			{
				TWeakObjectPtr<UEntityModifierBase> WeakModifier;
				TWeakObjectPtr<UObject> WeakTarget;
				bool bRelevant = false;
			};

			TArray<FDeferredCommand, TInlineAllocator<8>> DeferredCommands;

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				FEntityModifierRelevancyFragment& RelevancyFragment = RelevancyFragments[EntityIt];

				// See if we need to update source relevancy
				if (TObjectPtr<UEntityModifierBase> Modifier = RelevancyFragment.Modifier.Get())
				{
					for (TPair<TObjectKey<UObject>, FEntityModifierRelevancyFragment::FTargetTracker>& TargetPair : RelevancyFragment.Targets)
					{
						UObject* SourceObject = TargetPair.Key.ResolveObjectPtr();
						if (const IEntityModifierRelevancyTarget* Source = Cast<IEntityModifierRelevancyTarget>(SourceObject))
						{
							uint32 SourceGeneration = Source->GetGeneration();
							if (!TargetPair.Value.bRelevantWith && TargetPair.Value.Generation == SourceGeneration)
							{
								DeferredCommands.Add({.WeakModifier = Modifier, .WeakTarget = SourceObject, .bRelevant = true});
								TargetPair.Value.bRelevantWith = true;
							}
							else if (TargetPair.Value.bRelevantWith && TargetPair.Value.Generation != SourceGeneration)
							{
								DeferredCommands.Add({.WeakModifier = Modifier, .WeakTarget = SourceObject, .bRelevant = false});
								TargetPair.Value.bRelevantWith = false;
							}
						}
					}
				}
			}

			if (DeferredCommands.Num() > 0)
			{
				Context.Defer().PushCommand<FMassDeferredSetCommand>(
					[DeferredCommands = MoveTemp(DeferredCommands), bIsServer](FMassEntityManager& DeferredEntityManager)
					{
						for (const FDeferredCommand& Command : DeferredCommands)
						{
							TObjectPtr<UEntityModifierBase> Modifier = Command.WeakModifier.Get();
							IEntityModifierRelevancyTarget* Target = Cast<IEntityModifierRelevancyTarget>(Command.WeakTarget.Get());
							if (Modifier && Target)
							{
								if (bIsServer)
								{
									// Ensure our net adapter is initialized
									if (!Modifier->NetAdapter.IsInitialized() && Modifier->GetWorld())
									{
										const UE::Net::FRootObjectSettings ReplicationSettings
										{
											.bIsNotRouted = true,  // Can only be replicated via other root objects
											.bOnlyReplicateWhenLinked = true,  // StopReplication when not linked to other root objects
										};
										Modifier->NetAdapter.Configure(ReplicationSettings);
										Modifier->NetAdapter.InitAdapter(Modifier);
										Modifier->NetAdapter.SetAttachedLevel(Modifier->GetWorld()->PersistentLevel);
									}
								}

								if (Command.bRelevant)
								{
									UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierRelevancyProcessor: %ls RelevantWith %ls", *verse::Modifiers::NetModeToString(Modifier->GetWorld()), *Modifier->GetFName().ToString(), *Target->GetNetRelevantObject()->GetFName().ToString());
									if (bIsServer)
									{
										Modifier->NetAdapter.RelevantWith(Target->GetNetRelevantObject());
									}
									Modifier->OnRelevantWith(Target);
								}
								else
								{
									UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierRelevancyProcessor: %ls RemoveRelevantWith %ls", *verse::Modifiers::NetModeToString(Modifier->GetWorld()), *Modifier->GetFName().ToString(), *Target->GetNetRelevantObject()->GetFName().ToString());
									if (bIsServer)
									{
										Modifier->NetAdapter.RemoveRelevantWith(Target->GetNetRelevantObject());
									}
									Modifier->OnRemoveRelevantWith(Target);
								}
							}
						}
					}
				);
			}
		});
}