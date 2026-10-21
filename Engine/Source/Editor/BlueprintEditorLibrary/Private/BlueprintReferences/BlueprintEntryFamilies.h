// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "BlueprintReferences/BlueprintReferenceNaming.h"
#include "HAL/Platform.h"

class UClass;
class UEdGraphNode;

namespace UE::BlueprintReferences::Private
{
	/** A node class and the prefix its reference identity starts with, as the class default object declares them. */
	struct FEntryFamilyCandidate
	{
		const UClass* NodeClass = nullptr;
		FString Prefix;
	};

	/** Why candidates cannot be families: the classes involved and a message that names the prefix. */
	struct FEntryFamilyProblem
	{
		TArray<const UClass*> Classes;
		FString Message;
	};

	/**
	 * A prefix that ends in '|' ("Key|") is followed by a value; one without ('InputTouch') is the whole reference. The word before the
	 * final '|' holds no '|', '.', '/' or whitespace and is not a reference verb, an owner word or one of the library's own prefixes. A class
	 * claims one prefix and no two classes claim the same word; when one claimant derives from the other only the derived class is at fault,
	 * since it inherited the prefix. A class may be neither a built-in entry or anchor class nor a base of one; only candidates are ever listed
	 * as classes to exclude, the library's own classes appear in the message alone.
	 */
	TArray<FEntryFamilyProblem> ValidateEntryFamilies(TConstArrayView<FEntryFamilyCandidate> Candidates);

	/** A family that passed validation. */
	struct FEntryFamily
	{
		const UClass* NodeClass = nullptr;
		FString Prefix;

		bool HasValue() const
		{
			return Prefix.EndsWith(PartSeparator, ESearchCase::CaseSensitive);
		}
	};

	/** The class default objects of every concrete native node class that implements IK2Node_EventNodeInterface and declares a family. */
	TArray<FEntryFamilyCandidate> DiscoverEntryFamilyCandidates();

	/** The valid families. Classes with a problem are excluded: their nodes read back empty and their prefix is unknown. */
	TConstArrayView<FEntryFamily> EntryFamilies();

	/** The valid family whose node class is exactly Class. */
	const FEntryFamily* FindEntryFamilyForClass(const UClass* Class);

	/** The valid family Body names: its prefix followed by a value, or, for a family without a value, the prefix alone. */
	const FEntryFamily* FindEntryFamilyForBody(const FString& Body);

	/** Whether Class declared a family that validation excluded. */
	bool IsExcludedFamilyClass(const UClass* Class);

	/** The problems the current families were built with; a walk happens only when the state is dirty. */
	TArray<FEntryFamilyProblem> EntryFamilyProblems();

	/**
	 * Marks the families stale without touching any class: the next query walks the loaded classes once, and the same walk gives the families
	 * and their problems. Safe when a module is unloading, since no class default object is asked.
	 */
	void MarkEntryFamiliesDirty();

	/** How many class walks have built the state; for tests. */
	int32 EntryFamilyWalkCount();

	/** Logs a warning for each current problem not yet logged, rebuilding the state first if it is dirty. Only the module calls this; queries never log. */
	void LogCurrentEntryFamilyProblems();

	/** Logs a warning per problem that has not been logged before. */
	void LogEntryFamilyProblems(TConstArrayView<FEntryFamilyProblem> Problems);

	/** How many distinct problems have been logged; for tests. */
	int32 LoggedEntryFamilyProblemCount();

	/** Forgets which problems were logged; for tests. */
	void ResetLoggedEntryFamilyProblems();

	/** Replaces discovery with Candidates for its lifetime, so tests can validate and exclude families without fixture classes. */
	struct FScopedEntryFamilyCandidates
	{
		explicit FScopedEntryFamilyCandidates(TArray<FEntryFamilyCandidate> Candidates);
		~FScopedEntryFamilyCandidates();
	};
}
