// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicValidation.h"

#if WITH_EDITOR

#include "StructUtils/InstancedStruct.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicEventCollection.h"

#define LOCTEXT_NAMESPACE "SubsonicValidation"

namespace UE::Subsonic::Core::Validation
{
	namespace ValidationPrivate
	{
		// Stamps the owning event tag (and, optionally, the action index) onto every finding added
		// since FirstIndex, so individual action overrides do not have to know their row context.
		void StampFindings(TArray<FSubsonicDataValidationContext>& OutValidationContext, int32 FirstIndex, const FGameplayTag& EventTag, int32 ActionIndex)
		{
			for (int32 Index = FirstIndex; Index < OutValidationContext.Num(); ++Index)
			{
				if (!OutValidationContext[Index].EventTag.IsValid())
				{
					OutValidationContext[Index].EventTag = EventTag;
				}
				if (ActionIndex != INDEX_NONE && OutValidationContext[Index].ActionIndex == INDEX_NONE)
				{
					OutValidationContext[Index].ActionIndex = ActionIndex;
				}
			}
		}
	} // namespace ValidationPrivate

	void ValidateDefinition(const FSubsonicEventCollectionDefinition& Definition, const FPassContext& Context, TArray<FSubsonicDataValidationContext>& OutValidationContext)
	{
		for (const TPair<FGameplayTag, FSubsonicEvent>& EventPair : Definition.GetEvents())
		{
			const FGameplayTag& EventTag = EventPair.Key;
			const FSubsonicEvent& Event = EventPair.Value;

			// Built-in: an event's tag is its identity (and map key); an empty tag is malformed.
			if (!EventTag.IsValid())
			{
				OutValidationContext.Add(FSubsonicDataValidationContext
				{
					.Severity = ESeverity::Error,
					.Message = LOCTEXT("EmptyEventTag", "Event has an empty or invalid tag."),
					.ProducerId = "BuiltInEvent"
				});
			}

			// Each action self-validates through its editor-only IsDataValid override.
			const TArray<FSubsonicEventActionDefinition>& Actions = Event.GetActionCollection();
			for (int32 ActionIndex = 0; ActionIndex < Actions.Num(); ++ActionIndex)
			{
				const FSubsonicEventActionBase* ActionMemory = Actions[ActionIndex].GetAction().GetPtr();
				if (ActionMemory == nullptr)
				{
					continue;
				}

				const int32 FirstIndex = OutValidationContext.Num();
				ActionMemory->IsDataValid(Event, ActionIndex, OutValidationContext);
				ValidationPrivate::StampFindings(OutValidationContext, FirstIndex, EventTag, ActionIndex);
			}
		}

		if (Context.bCheckInheritance)
		{
			CollectionUtilities::RunInheritanceChecks(Definition, OutValidationContext);
		}
	}
} // namespace UE::Subsonic::Core::Validation

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR
