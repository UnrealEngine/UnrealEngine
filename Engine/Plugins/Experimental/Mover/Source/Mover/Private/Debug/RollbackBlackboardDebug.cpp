// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Debug/RollbackBlackboardDebug.h"

#if !UE_BUILD_SHIPPING

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Misc/OutputDevice.h"
#include "MoveLibrary/RollbackBlackboard.h"
#include "MoverLog.h"
#include "MoverSimulation.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

#if WITH_GAMEPLAY_DEBUGGER
#include "EngineUtils.h"
#include "GameplayDebuggerCategoryReplicator.h"
#endif

namespace UE::Mover::RollbackBlackboardDebug
{
	namespace Private
	{
		static const TCHAR* GetDumpUsageText()
		{
			return TEXT("Usage: Mover.RollbackBlackboard.Dump [Target] [EntryName|*] [AllSlots] [manifest] [allslots] [target=<Target>] [entry=<EntryName>]\n")
				TEXT("  Targets: omitted (Gameplay Debugger target, else local player pawn), local, gdt, all/*, or actor/object name/label/path.\n")
				TEXT("  Examples:\n")
				TEXT("    Mover.RollbackBlackboard.Dump\n")
				TEXT("    Mover.RollbackBlackboard.Dump BP_MoverPawn_C_0\n")
				TEXT("    Mover.RollbackBlackboard.Dump BP_MoverPawn_C_0 DashCooldown allslots\n")
				TEXT("    Mover.RollbackBlackboard.Dump local manifest\n")
				TEXT("    Mover.RollbackBlackboard.Dump gdt entry=GroundNormal allslots");
		}

		static const TCHAR* DescribeNetRole(ENetRole NetRole)
		{
			switch (NetRole)
			{
			case ROLE_Authority:
				return TEXT("Authority");
			case ROLE_AutonomousProxy:
				return TEXT("AutonomousProxy");
			case ROLE_SimulatedProxy:
				return TEXT("SimulatedProxy");
			default:
				return TEXT("None");
			}
		}

		static bool TryParseBoolToken(FStringView Token, bool& bOutValue)
		{
			if (Token.Equals(TEXT("1"), ESearchCase::IgnoreCase)
				|| Token.Equals(TEXT("true"), ESearchCase::IgnoreCase)
				|| Token.Equals(TEXT("yes"), ESearchCase::IgnoreCase)
				|| Token.Equals(TEXT("on"), ESearchCase::IgnoreCase))
			{
				bOutValue = true;
				return true;
			}

			if (Token.Equals(TEXT("0"), ESearchCase::IgnoreCase)
				|| Token.Equals(TEXT("false"), ESearchCase::IgnoreCase)
				|| Token.Equals(TEXT("no"), ESearchCase::IgnoreCase)
				|| Token.Equals(TEXT("off"), ESearchCase::IgnoreCase))
			{
				bOutValue = false;
				return true;
			}

			return false;
		}

		static void ApplyTargetToken(FStringView TargetToken, FDumpRequest& OutRequest)
		{
			if (TargetToken.Equals(TEXT("local"), ESearchCase::IgnoreCase))
			{
				OutRequest.TargetSelector = ETargetSelector::LocalPlayer;
				OutRequest.TargetFilter.Reset();
			}
			else if (TargetToken.Equals(TEXT("gdt"), ESearchCase::IgnoreCase))
			{
				OutRequest.TargetSelector = ETargetSelector::GameplayDebugger;
				OutRequest.TargetFilter.Reset();
			}
			else if (TargetToken.Equals(TEXT("*"), ESearchCase::IgnoreCase)
				|| TargetToken.Equals(TEXT("all"), ESearchCase::IgnoreCase))
			{
				OutRequest.TargetSelector = ETargetSelector::All;
				OutRequest.TargetFilter.Reset();
			}
			else
			{
				OutRequest.TargetSelector = ETargetSelector::NameOrPath;
				OutRequest.TargetFilter = FString(TargetToken);
			}
		}

		static bool DoesInstanceMatchFilter(const FBlackboardInstanceInfo& Info, const FString& Filter)
		{
			if (Filter.IsEmpty())
			{
				return true;
			}

			return Info.TargetName.Contains(Filter, ESearchCase::IgnoreCase)
				|| (!Info.TargetLabel.IsEmpty() && Info.TargetLabel.Contains(Filter, ESearchCase::IgnoreCase))
				|| Info.BlackboardName.Contains(Filter, ESearchCase::IgnoreCase)
				|| (!Info.SimulationClassName.IsEmpty() && Info.SimulationClassName.Contains(Filter, ESearchCase::IgnoreCase))
				|| Info.FullPath.Contains(Filter, ESearchCase::IgnoreCase);
		}

		static bool DoesInstanceMatchQueryExact(const FBlackboardInstanceInfo& Info, FStringView Query)
		{
			return Query.Equals(Info.TargetName, ESearchCase::IgnoreCase)
				|| (!Info.TargetLabel.IsEmpty() && Query.Equals(Info.TargetLabel, ESearchCase::IgnoreCase))
				|| Query.Equals(Info.BlackboardName, ESearchCase::IgnoreCase)
				|| Query.Equals(Info.FullPath, ESearchCase::IgnoreCase);
		}

		static bool DoesInstanceMatchQuerySubstring(const FBlackboardInstanceInfo& Info, const FString& Query)
		{
			return Info.TargetName.Contains(Query, ESearchCase::IgnoreCase)
				|| (!Info.TargetLabel.IsEmpty() && Info.TargetLabel.Contains(Query, ESearchCase::IgnoreCase))
				|| Info.BlackboardName.Contains(Query, ESearchCase::IgnoreCase)
				|| Info.FullPath.Contains(Query, ESearchCase::IgnoreCase);
		}

		static bool DoMatchesShareSingleOwner(TConstArrayView<FBlackboardInstanceInfo> Matches)
		{
			if (Matches.Num() <= 1)
			{
				return true;
			}

			const UObject* SharedOwner = Matches[0].OwnerObject;
			// Standalone blackboards own themselves, so two distinct standalone blackboards never share an owner.
			if (!SharedOwner || SharedOwner == Matches[0].Blackboard)
			{
				return false;
			}

			for (int32 Index = 1; Index < Matches.Num(); ++Index)
			{
				if (Matches[Index].OwnerObject != SharedOwner)
				{
					return false;
				}
			}

			return true;
		}

		static FBlackboardInstanceInfo BuildInstanceInfo(const URollbackBlackboard* Blackboard)
		{
			FBlackboardInstanceInfo Info;
			Info.Blackboard = Blackboard;
			Info.OwnerActor = Blackboard->GetTypedOuter<AActor>();
			Info.OwnerSimulation = Blackboard->GetTypedOuter<UMoverSimulation>();
			Info.BlackboardName = Blackboard->GetName();
			Info.FullPath = Blackboard->GetPathName();

			if (Info.OwnerSimulation)
			{
				Info.SimulationClassName = Info.OwnerSimulation->GetClass()->GetName();
			}

			if (Info.OwnerActor)
			{
				Info.OwnerObject = Info.OwnerActor;
				Info.TargetName = Info.OwnerActor->GetName();

				const FStringView LabelView = Info.OwnerActor->GetActorLabelView();
				if (!LabelView.IsEmpty() && !LabelView.Equals(Info.TargetName, ESearchCase::CaseSensitive))
				{
					Info.TargetLabel = FString(LabelView);
				}
			}
			else
			{
				const UObject* HostObject = Info.OwnerSimulation ? Info.OwnerSimulation->GetOuter() : Blackboard->GetOuter();
				if (HostObject && !HostObject->IsA<UPackage>())
				{
					Info.OwnerObject = HostObject;
					Info.TargetName = HostObject->GetName();
				}
				else
				{
					Info.OwnerObject = Blackboard;
					Info.TargetName = Info.BlackboardName;
				}
			}

			Info.EntryCount = Blackboard->GetEntryCount();

			return Info;
		}

		static void AppendIndentedBlock(FString& OutText, FStringView Block, FStringView Indent)
		{
			if (Block.IsEmpty())
			{
				return;
			}

			int32 StartIndex = 0;
			while (StartIndex < Block.Len())
			{
				int32 NewLineIndex = INDEX_NONE;
				const FStringView Remaining = Block.Mid(StartIndex);
				if (!Remaining.FindChar(TEXT('\n'), NewLineIndex))
				{
					OutText += TEXT("\n");
					OutText.Append(Indent);
					OutText.Append(Remaining);
					break;
				}

				OutText += TEXT("\n");
				OutText.Append(Indent);
				OutText.Append(Remaining.Left(NewLineIndex));
				StartIndex += NewLineIndex + 1;
			}
		}

		static FStringView TrimSurroundingQuotes(FStringView Value)
		{
			if (Value.Len() >= 2 && Value[0] == TEXT('"') && Value[Value.Len() - 1] == TEXT('"'))
			{
				return Value.Mid(1, Value.Len() - 2);
			}

			return Value;
		}

		static bool TryParseEntryName(FStringView ValueView, FName& OutEntryName, FString& OutError)
		{
			if (ValueView.Equals(TEXT("*"), ESearchCase::CaseSensitive))
			{
				OutEntryName = NAME_None;
				return true;
			}

			if (ValueView.Len() >= NAME_SIZE)
			{
				OutError = FString::Printf(TEXT("Entry name exceeds maximum FName length (%d characters)."), NAME_SIZE - 1);
				return false;
			}

			OutEntryName = FName(ValueView.Len(), ValueView.GetData());
			return true;
		}

		static FString FormatAvailableEntryNames(TConstArrayView<URollbackBlackboard::FEntryDebugInfo> SortedEntries)
		{
			FString Names;
			for (int32 Index = 0; Index < SortedEntries.Num(); ++Index)
			{
				if (Index > 0)
				{
					Names += TEXT(", ");
				}
				Names += SortedEntries[Index].EntryName.ToString();
			}
			return Names;
		}

		static void CollectInstancesForActor(TConstArrayView<FBlackboardInstanceInfo> Candidates, const AActor* TargetActor, TArray<FBlackboardInstanceInfo>& OutMatches)
		{
			OutMatches.Reset();
			if (!TargetActor)
			{
				return;
			}

			for (const FBlackboardInstanceInfo& Candidate : Candidates)
			{
				if (Candidate.OwnerActor == TargetActor)
				{
					OutMatches.Add(Candidate);
				}
			}
		}

		static const APlayerController* FindFirstLocalPlayerController(const UWorld* World)
		{
			if (!World)
			{
				return nullptr;
			}

			for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
			{
				if (const APlayerController* PC = It->Get(); IsValid(PC) && PC->IsLocalController())
				{
					return PC;
				}
			}

			return nullptr;
		}

#if WITH_GAMEPLAY_DEBUGGER
		static const AActor* FindGameplayDebuggerTargetActor(const UWorld* World)
		{
			if (!World)
			{
				return nullptr;
			}

			const APlayerController* LocalPC = FindFirstLocalPlayerController(World);

			// Iterate existing replicators directly rather than AGameplayDebuggerPlayerManager::GetCurrent,
			// which would spawn a manager actor in worlds where the Gameplay Debugger is not active.
			for (TActorIterator<AGameplayDebuggerCategoryReplicator> It(const_cast<UWorld*>(World)); It; ++It)
			{
				const AGameplayDebuggerCategoryReplicator* Replicator = *It;
				if (!IsValid(Replicator) || !Replicator->IsEnabled())
				{
					continue;
				}

				const AActor* DebugActor = Replicator->GetDebugActor();
				if (!IsValid(DebugActor))
				{
					continue;
				}

				if (LocalPC)
				{
					// When a local player exists (including on a listen server), never hijack a remote player's
					// debugger target; let Default fall back to the local pawn instead.
					if (Replicator->GetReplicationOwner() == LocalPC)
					{
						return DebugActor;
					}
					continue;
				}

				// Dedicated server / world with no local player controller: accept the first active replicator.
				return DebugActor;
			}

			return nullptr;
		}
#endif

		static void EmitMessage(FOutputDevice& OutputDevice, const FString& Message)
		{
			OutputDevice.Log(UE_LOG_CATEGORY_TO_FNAME(LogMover), ELogVerbosity::Display, Message);
		}
	}

	void GatherBlackboards(const UWorld* World, TArray<FBlackboardInstanceInfo>& OutInstances, FStringView OptionalFilter)
	{
		OutInstances.Reset();

		FString FilterStr(OptionalFilter);
		FilterStr.TrimStartAndEndInline();

		for (TObjectIterator<URollbackBlackboard> It; It; ++It)
		{
			const URollbackBlackboard* Blackboard = *It;
			// IsTemplate walks the outer chain so default subobjects on CDOs and archetypes are excluded,
			// while live CreateDefaultSubobject instances on active simulations are kept.
			if (!IsValid(Blackboard) || Blackboard->IsTemplate())
			{
				continue;
			}

			if (World != nullptr && Blackboard->GetWorld() != World)
			{
				continue;
			}

			FBlackboardInstanceInfo Info = Private::BuildInstanceInfo(Blackboard);
			if (!Private::DoesInstanceMatchFilter(Info, FilterStr))
			{
				continue;
			}

			OutInstances.Add(MoveTemp(Info));
		}

		OutInstances.Sort([](const FBlackboardInstanceInfo& A, const FBlackboardInstanceInfo& B)
		{
			const int32 NameCompare = A.TargetName.Compare(B.TargetName, ESearchCase::IgnoreCase);
			if (NameCompare != 0)
			{
				return NameCompare < 0;
			}

			return A.FullPath.Compare(B.FullPath, ESearchCase::IgnoreCase) < 0;
		});
	}

	bool ParseDumpArgs(const TArray<FString>& Args, FDumpRequest& OutRequest, FString& OutError)
	{
		OutRequest = FDumpRequest();
		OutError.Reset();

		bool bTargetExplicitlySet = false;
		bool bEntryExplicitlySet = false;
		bool bAllSlotsExplicitlySet = false;
		TArray<FString> PositionalArgs;

		for (const FString& RawArg : Args)
		{
			FString Token = RawArg;
			Token.TrimStartAndEndInline();
			if (Token.IsEmpty())
			{
				continue;
			}

			if (Token.Equals(TEXT("allslots"), ESearchCase::IgnoreCase))
			{
				OutRequest.bIncludeAllSlots = true;
				bAllSlotsExplicitlySet = true;
				continue;
			}

			if (Token.Equals(TEXT("manifest"), ESearchCase::IgnoreCase))
			{
				OutRequest.bManifestOnly = true;
				continue;
			}

			int32 EqualsIndex = INDEX_NONE;
			if (Token.FindChar(TEXT('='), EqualsIndex))
			{
				const FStringView KeyView = FStringView(Token).Left(EqualsIndex);
				const FStringView ValueView = Private::TrimSurroundingQuotes(FStringView(Token).Mid(EqualsIndex + 1));

				if (KeyView.Equals(TEXT("target"), ESearchCase::IgnoreCase))
				{
					if (ValueView.IsEmpty())
					{
						OutError = TEXT("Missing value for 'target='.");
						return false;
					}

					Private::ApplyTargetToken(ValueView, OutRequest);
					bTargetExplicitlySet = true;
				}
				else if (KeyView.Equals(TEXT("entry"), ESearchCase::IgnoreCase))
				{
					if (ValueView.IsEmpty())
					{
						OutError = TEXT("Missing value for 'entry='.");
						return false;
					}

					if (!Private::TryParseEntryName(ValueView, OutRequest.EntryName, OutError))
					{
						return false;
					}
					bEntryExplicitlySet = true;
				}
				else if (KeyView.Equals(TEXT("allslots"), ESearchCase::IgnoreCase))
				{
					bool bParsedValue = false;
					if (!Private::TryParseBoolToken(ValueView, bParsedValue))
					{
						OutError = FString::Printf(TEXT("Invalid boolean value for 'allslots=': '%s'. Expected 0/1 or true/false."), *FString(ValueView));
						return false;
					}

					OutRequest.bIncludeAllSlots = bParsedValue;
					bAllSlotsExplicitlySet = true;
				}
				else if (KeyView.Equals(TEXT("manifest"), ESearchCase::IgnoreCase))
				{
					bool bParsedValue = false;
					if (!Private::TryParseBoolToken(ValueView, bParsedValue))
					{
						OutError = FString::Printf(TEXT("Invalid boolean value for 'manifest=': '%s'. Expected 0/1 or true/false."), *FString(ValueView));
						return false;
					}

					OutRequest.bManifestOnly = bParsedValue;
				}
				else
				{
					OutError = FString::Printf(TEXT("Unknown option '%s'."), *Token);
					return false;
				}

				continue;
			}

			PositionalArgs.Add(MoveTemp(Token));
		}

		for (const FString& PositionalArg : PositionalArgs)
		{
			if (!bTargetExplicitlySet)
			{
				Private::ApplyTargetToken(PositionalArg, OutRequest);
				bTargetExplicitlySet = true;
			}
			else if (!bEntryExplicitlySet)
			{
				if (!Private::TryParseEntryName(PositionalArg, OutRequest.EntryName, OutError))
				{
					return false;
				}
				bEntryExplicitlySet = true;
			}
			else if (!bAllSlotsExplicitlySet)
			{
				bool bParsedValue = false;
				if (!Private::TryParseBoolToken(PositionalArg, bParsedValue))
				{
					OutError = FString::Printf(TEXT("Invalid AllSlots argument '%s'. Expected 0/1 or true/false."), *PositionalArg);
					return false;
				}

				OutRequest.bIncludeAllSlots = bParsedValue;
				bAllSlotsExplicitlySet = true;
			}
			else
			{
				OutError = FString::Printf(TEXT("Too many arguments: unexpected '%s'."), *PositionalArg);
				return false;
			}
		}

		if (OutRequest.bManifestOnly && OutRequest.bIncludeAllSlots)
		{
			OutError = TEXT("Options 'manifest' and 'allslots' cannot be combined.");
			return false;
		}

		return true;
	}

	ETargetMatchResult MatchBlackboardsByName(TConstArrayView<FBlackboardInstanceInfo> Candidates, FStringView Query, TArray<FBlackboardInstanceInfo>& OutMatches)
	{
		OutMatches.Reset();

		FString TrimmedQuery(Query);
		TrimmedQuery.TrimStartAndEndInline();
		if (TrimmedQuery.IsEmpty())
		{
			return ETargetMatchResult::NotFound;
		}

		TArray<FBlackboardInstanceInfo> ExactMatches;
		for (const FBlackboardInstanceInfo& Candidate : Candidates)
		{
			if (Private::DoesInstanceMatchQueryExact(Candidate, TrimmedQuery))
			{
				ExactMatches.Add(Candidate);
			}
		}

		if (!ExactMatches.IsEmpty())
		{
			OutMatches = MoveTemp(ExactMatches);
			return Private::DoMatchesShareSingleOwner(OutMatches) ? ETargetMatchResult::Matched : ETargetMatchResult::Ambiguous;
		}

		TArray<FBlackboardInstanceInfo> SubstringMatches;
		for (const FBlackboardInstanceInfo& Candidate : Candidates)
		{
			if (Private::DoesInstanceMatchQuerySubstring(Candidate, TrimmedQuery))
			{
				SubstringMatches.Add(Candidate);
			}
		}

		if (!SubstringMatches.IsEmpty())
		{
			OutMatches = MoveTemp(SubstringMatches);
			return Private::DoMatchesShareSingleOwner(OutMatches) ? ETargetMatchResult::Matched : ETargetMatchResult::Ambiguous;
		}

		return ETargetMatchResult::NotFound;
	}

	FString FormatInstanceSummary(const FBlackboardInstanceInfo& Info)
	{
		FString Summary = Info.TargetName;
		if (!Info.TargetLabel.IsEmpty())
		{
			Summary += FString::Printf(TEXT(" (\"%s\")"), *Info.TargetLabel);
		}

		if (Info.OwnerActor)
		{
			Summary += FString::Printf(TEXT(" | Role=%s"), Private::DescribeNetRole(Info.OwnerActor->GetLocalRole()));
		}

		if (!Info.SimulationClassName.IsEmpty())
		{
			Summary += FString::Printf(TEXT(" | Sim=%s"), *Info.SimulationClassName);
		}

		Summary += FString::Printf(TEXT(" | Entries=%d | Path=%s"), Info.EntryCount, *Info.FullPath);
		return Summary;
	}

	FString FormatInstanceList(TConstArrayView<FBlackboardInstanceInfo> Instances, FStringView OptionalFilter)
	{
		FString FilterStr(OptionalFilter);
		FilterStr.TrimStartAndEndInline();

		if (Instances.IsEmpty())
		{
			if (FilterStr.IsEmpty())
			{
				return TEXT("No live rollback blackboards found.");
			}

			return FString::Printf(TEXT("No live rollback blackboards matched filter '%s'."), *FilterStr);
		}

		FString Output;
		if (FilterStr.IsEmpty())
		{
			Output = FString::Printf(TEXT("Rollback blackboards (%d):"), Instances.Num());
		}
		else
		{
			Output = FString::Printf(TEXT("Rollback blackboards matching '%s' (%d):"), *FilterStr, Instances.Num());
		}

		for (int32 Index = 0; Index < Instances.Num(); ++Index)
		{
			Output += FString::Printf(TEXT("\n  [%d] %s"), Index, *FormatInstanceSummary(Instances[Index]));
		}

		return Output;
	}

	FString FormatBlackboardDump(const FBlackboardInstanceInfo& Info, FName EntryName, bool bIncludeAllSlots, bool bManifestOnly)
	{
		if (!IsValid(Info.Blackboard))
		{
			return FString::Printf(TEXT("RollbackBlackboard '%s' is no longer valid."), *Info.TargetName);
		}

		FString Header = FString::Printf(TEXT("RollbackBlackboard: %s"), *Info.TargetName);
		if (!Info.TargetLabel.IsEmpty())
		{
			Header += FString::Printf(TEXT(" (\"%s\")"), *Info.TargetLabel);
		}
		if (Info.OwnerActor)
		{
			Header += FString::Printf(TEXT(" | Role=%s"), Private::DescribeNetRole(Info.OwnerActor->GetLocalRole()));
		}
		if (!Info.SimulationClassName.IsEmpty())
		{
			Header += FString::Printf(TEXT(" | Sim=%s"), *Info.SimulationClassName);
		}

		TArray<URollbackBlackboard::FEntryDebugInfo> Entries;
		Info.Blackboard->GetEntryDebugInfo(Entries);
		Entries.Sort([](const URollbackBlackboard::FEntryDebugInfo& A, const URollbackBlackboard::FEntryDebugInfo& B)
		{
			return FNameLexicalLess()(A.EntryName, B.EntryName);
		});

		Header += FString::Printf(TEXT(" | Entries=%d\n  Path: %s"), Entries.Num(), *Info.FullPath);

		if (bManifestOnly)
		{
			if (EntryName != NAME_None)
			{
				const URollbackBlackboard::FEntryDebugInfo* FoundEntry = Entries.FindByPredicate([EntryName](const URollbackBlackboard::FEntryDebugInfo& Entry)
				{
					return Entry.EntryName == EntryName;
				});

				if (!FoundEntry)
				{
					Header += FString::Printf(TEXT("\n  Entry '%s' was not found."), *EntryName.ToString());
					if (!Entries.IsEmpty())
					{
						Header += FString::Printf(TEXT(" Available entries: %s"), *Private::FormatAvailableEntryNames(Entries));
					}
					return Header;
				}

				Header += FString::Printf(TEXT("\n  %s"), *URollbackBlackboard::DescribeEntryManifest(*FoundEntry));
				return Header;
			}

			if (Entries.IsEmpty())
			{
				Header += TEXT("\n  (no entries)");
				return Header;
			}

			for (const URollbackBlackboard::FEntryDebugInfo& Entry : Entries)
			{
				Header += FString::Printf(TEXT("\n  %s"), *URollbackBlackboard::DescribeEntryManifest(Entry));
			}

			return Header;
		}

		if (EntryName != NAME_None)
		{
			if (!Info.Blackboard->HasEntry(EntryName))
			{
				Header += FString::Printf(TEXT("\n  Entry '%s' was not found."), *EntryName.ToString());
				if (!Entries.IsEmpty())
				{
					Header += FString::Printf(TEXT(" Available entries: %s"), *Private::FormatAvailableEntryNames(Entries));
				}
				return Header;
			}

			const FString SnapshotText = Info.Blackboard->GetEntrySnapshotDebugText(EntryName, bIncludeAllSlots);
			Private::AppendIndentedBlock(Header, SnapshotText, TEXT("  "));
			return Header;
		}

		if (Entries.IsEmpty())
		{
			Header += TEXT("\n  (no entries)");
			return Header;
		}

		for (const URollbackBlackboard::FEntryDebugInfo& Entry : Entries)
		{
			const FString SnapshotText = Info.Blackboard->GetEntrySnapshotDebugText(Entry.EntryName, bIncludeAllSlots);
			Private::AppendIndentedBlock(Header, SnapshotText, TEXT("  "));
		}

		return Header;
	}

	void ExecuteListCommand(const TArray<FString>& Args, UWorld* World, FOutputDevice& OutputDevice)
	{
		const FString Filter = FString::Join(Args, TEXT(" "));

		TArray<FBlackboardInstanceInfo> Instances;
		GatherBlackboards(World, Instances, Filter);

		Private::EmitMessage(OutputDevice, FormatInstanceList(Instances, Filter));
	}

	void ExecuteDumpCommand(const TArray<FString>& Args, UWorld* World, FOutputDevice& OutputDevice)
	{
		if (Args.Num() == 1
			&& (Args[0].Equals(TEXT("help"), ESearchCase::IgnoreCase)
				|| Args[0] == TEXT("-h")
				|| Args[0] == TEXT("/?")))
		{
			Private::EmitMessage(OutputDevice, Private::GetDumpUsageText());
			return;
		}

		FDumpRequest Request;
		FString ParseError;
		if (!ParseDumpArgs(Args, Request, ParseError))
		{
			Private::EmitMessage(OutputDevice, FString::Printf(TEXT("Invalid arguments: %s\n%s"), *ParseError, Private::GetDumpUsageText()));
			return;
		}

		TArray<FBlackboardInstanceInfo> Candidates;
		GatherBlackboards(World, Candidates);

		TArray<FBlackboardInstanceInfo> ResolvedTargets;

		switch (Request.TargetSelector)
		{
		case ETargetSelector::Default:
		{
			if (!World)
			{
				Private::EmitMessage(OutputDevice, TEXT("No active world to resolve default target. Specify a target name, 'all', or run 'Mover.RollbackBlackboard.List'."));
				return;
			}

#if WITH_GAMEPLAY_DEBUGGER
			if (const AActor* GdtActor = Private::FindGameplayDebuggerTargetActor(World))
			{
				Private::CollectInstancesForActor(Candidates, GdtActor, ResolvedTargets);
			}
#endif

			if (ResolvedTargets.IsEmpty())
			{
				if (const APlayerController* LocalPC = Private::FindFirstLocalPlayerController(World))
				{
					Private::CollectInstancesForActor(Candidates, LocalPC->GetPawn(), ResolvedTargets);
				}
			}

			if (ResolvedTargets.IsEmpty())
			{
				Private::EmitMessage(OutputDevice, FString::Printf(
					TEXT("No rollback blackboard found for the Gameplay Debugger target or local player pawn (%d live blackboard(s) in this world). Run 'Mover.RollbackBlackboard.List' to inspect available targets."),
					Candidates.Num()));
				return;
			}
			break;
		}

		case ETargetSelector::LocalPlayer:
		{
			const APlayerController* LocalPC = Private::FindFirstLocalPlayerController(World);
			if (!LocalPC)
			{
				Private::EmitMessage(OutputDevice, TEXT("No local player controller found in this world."));
				return;
			}

			const APawn* LocalPawn = LocalPC->GetPawn();
			if (!IsValid(LocalPawn))
			{
				Private::EmitMessage(OutputDevice, TEXT("Local player controller has no controlled pawn."));
				return;
			}

			Private::CollectInstancesForActor(Candidates, LocalPawn, ResolvedTargets);
			if (ResolvedTargets.IsEmpty())
			{
				Private::EmitMessage(OutputDevice, FString::Printf(TEXT("Local player pawn '%s' has no rollback blackboard."), *LocalPawn->GetName()));
				return;
			}
			break;
		}

		case ETargetSelector::GameplayDebugger:
		{
#if WITH_GAMEPLAY_DEBUGGER
			if (!World)
			{
				Private::EmitMessage(OutputDevice, TEXT("No active world to query Gameplay Debugger target."));
				return;
			}

			const AActor* GdtActor = Private::FindGameplayDebuggerTargetActor(World);
			if (!GdtActor)
			{
				Private::EmitMessage(OutputDevice, TEXT("No active Gameplay Debugger target actor in this world."));
				return;
			}

			Private::CollectInstancesForActor(Candidates, GdtActor, ResolvedTargets);
			if (ResolvedTargets.IsEmpty())
			{
				Private::EmitMessage(OutputDevice, FString::Printf(TEXT("Gameplay Debugger target actor '%s' has no rollback blackboard."), *GdtActor->GetName()));
				return;
			}
#else
			Private::EmitMessage(OutputDevice, TEXT("Gameplay Debugger is not enabled in this build."));
			return;
#endif
			break;
		}

		case ETargetSelector::All:
		{
			if (Candidates.IsEmpty())
			{
				Private::EmitMessage(OutputDevice, TEXT("No live rollback blackboards found."));
				return;
			}

			ResolvedTargets = MoveTemp(Candidates);
			break;
		}

		case ETargetSelector::NameOrPath:
		{
			const ETargetMatchResult MatchResult = MatchBlackboardsByName(Candidates, Request.TargetFilter, ResolvedTargets);
			if (MatchResult == ETargetMatchResult::NotFound)
			{
				Private::EmitMessage(OutputDevice, FString::Printf(
					TEXT("No rollback blackboard matched '%s' (%d live blackboard(s) available). Run 'Mover.RollbackBlackboard.List' to see valid targets."),
					*Request.TargetFilter, Candidates.Num()));
				return;
			}

			if (MatchResult == ETargetMatchResult::Ambiguous)
			{
				FString AmbiguousMessage = FString::Printf(
					TEXT("Target '%s' is ambiguous (%d matches). Specify a more specific name or path:"),
					*Request.TargetFilter, ResolvedTargets.Num());
				for (int32 Index = 0; Index < ResolvedTargets.Num(); ++Index)
				{
					AmbiguousMessage += FString::Printf(TEXT("\n  [%d] %s"), Index, *FormatInstanceSummary(ResolvedTargets[Index]));
				}
				Private::EmitMessage(OutputDevice, AmbiguousMessage);
				return;
			}
			break;
		}
		}

		FString CombinedOutput;
		for (int32 Index = 0; Index < ResolvedTargets.Num(); ++Index)
		{
			if (Index > 0)
			{
				CombinedOutput += TEXT("\n\n");
			}

			CombinedOutput += FormatBlackboardDump(ResolvedTargets[Index], Request.EntryName, Request.bIncludeAllSlots, Request.bManifestOnly);
		}

		Private::EmitMessage(OutputDevice, CombinedOutput);
	}
}

#endif // !UE_BUILD_SHIPPING
