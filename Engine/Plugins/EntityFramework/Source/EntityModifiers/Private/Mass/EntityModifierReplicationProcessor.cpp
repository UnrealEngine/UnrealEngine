// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/EntityModifierReplicationProcessor.h"

#include "EntityModifierBase.h"
#include "EntityModifiersUtils.h"
#include "IEntityModifierEvaluateRelevancySource.h"
#include "MassExecutionContext.h"
#include "Mass/EntityModifierEvaluateRelevancyFragment.h"
#include "Verse.Verse.gen.h"
#include "Mass/EntityModifierEvaluateRelevancyFragment.h"

UEntityModifierReplicationProcessor::UEntityModifierReplicationProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, EntityQuery(*this)
{
	bRequiresGameThreadExecution = false;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::Server);
}

void UEntityModifierReplicationProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FEntityModifierEvaluateRelevancyFragment>(EMassFragmentAccess::ReadWrite);
}

void UEntityModifierReplicationProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	const UObject* EntityManagerOwner = ExecutionContext.GetEntityManagerChecked().GetOwner();
	check(EntityManagerOwner);

	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[](FMassExecutionContext& Context)
		{
			TArrayView<FEntityModifierEvaluateRelevancyFragment> RelevancyFragments = Context.GetMutableFragmentView<FEntityModifierEvaluateRelevancyFragment>();

			struct FDeferredCommand
			{
				TWeakObjectPtr<UEntityModifierBase> WeakModifier;
				TWeakObjectPtr<UObject> WeakSource;
				bool bRelevant = false;
			};

			TArray<FDeferredCommand, TInlineAllocator<8>> DeferredCommands;

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				FEntityModifierEvaluateRelevancyFragment& RelevancyFragment = RelevancyFragments[EntityIt];

				// See if we need to update source relevancy
				if (TObjectPtr<UEntityModifierBase> Modifier = RelevancyFragment.Modifier.Get())
				{
					for (TPair<TObjectKey<UObject>, FEntityModifierEvaluateRelevancyFragment::FSourceTracker>& SourcePair : RelevancyFragment.Sources)
					{
						UObject* SourceObject = SourcePair.Key.ResolveObjectPtr();
						if (const IEntityModifierEvaluateRelevancySource* Source = Cast<IEntityModifierEvaluateRelevancySource>(SourceObject))
						{
							uint32 SourceGeneration = Source->GetGeneration();
							if (!SourcePair.Value.bRelevantWith && SourcePair.Value.Generation == SourceGeneration)
							{
								DeferredCommands.Add({.WeakModifier = Modifier, .WeakSource = SourceObject, .bRelevant = true});
								SourcePair.Value.bRelevantWith = true;
							}
							else if (SourcePair.Value.bRelevantWith && SourcePair.Value.Generation != SourceGeneration)
							{
								DeferredCommands.Add({.WeakModifier = Modifier, .WeakSource = SourceObject, .bRelevant = false});
								SourcePair.Value.bRelevantWith = false;
							}
						}
					}
				}
			}

			if (DeferredCommands.Num() > 0)
			{
				Context.Defer().PushCommand<FMassDeferredSetCommand>(
					[DeferredCommands = MoveTemp(DeferredCommands)](FMassEntityManager& DeferredEntityManager)
					{
						for (const FDeferredCommand& Command : DeferredCommands)
						{
							TObjectPtr<UEntityModifierBase> Modifier = Command.WeakModifier.Get();
							IEntityModifierEvaluateRelevancySource* Source = Cast<IEntityModifierEvaluateRelevancySource>(Command.WeakSource.Get());
							if (Modifier && Source)
							{
								// Ensure our net adapter is initialized
								if (!Modifier->NetAdapter.IsInitialized())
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
								
								if (Command.bRelevant)
								{
									UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierReplicationProcessor: %ls RelevantWith %ls", *verse::Modifiers::NetModeToString(Modifier->GetWorld()), *Modifier->GetFName().ToString(), *Source->GetSourceObject()->GetFName().ToString());
									Modifier->NetAdapter.RelevantWith(Source->GetSourceObject());
								}
								else
								{
									UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierReplicationProcessor: %ls RemoveRelevantWith %ls", *verse::Modifiers::NetModeToString(Modifier->GetWorld()), *Modifier->GetFName().ToString(), *Source->GetSourceObject()->GetFName().ToString());
									Modifier->NetAdapter.RemoveRelevantWith(Source->GetSourceObject());
								}
							}
						}
					}
				);
			}
		});
}