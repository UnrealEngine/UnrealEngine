// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Lore/LoreOfficialBranch.h"

#include "Logging/SubmitToolLog.h"
#include "Lore/SubmitToolLore.h"
#include "LoreCoreAPI.h"
#include "Parameters/SubmitToolParameters.h"

const TCHAR* LexToString(ELoreOfficialBranchSource InSource)
{
	switch (InSource)
	{
	case ELoreOfficialBranchSource::Metadata:
		return TEXT("metadata");
	case ELoreOfficialBranchSource::Pattern:
		return TEXT("pattern");
	case ELoreOfficialBranchSource::FirstParent:
		return TEXT("first_parent");
	default:
		return TEXT("none");
	}
}

const TCHAR* LexToString(ELoreBranchChainSource InSource)
{
	switch (InSource)
	{
	case ELoreBranchChainSource::Stack:
		return TEXT("stack");
	case ELoreBranchChainSource::Partial:
		return TEXT("partial");
	default:
		return TEXT("parents");
	}
}

FLoreOfficialBranch FLoreOfficialBranchResolver::Resolve(const FString& InStartKey, FLookup InLookup, const FLoreParameters& InParameters)
{
	FLoreOfficialBranch Output;
	Output.bAttempted = true;

	TArray<FLoreBranchNode> Nodes;
	TSet<FString> Visited;
	// Stack ids still to try once a parent could not be read; set only after such a failure.
	TArray<FString> StackRemainder;
	FString Key = InStartKey;
	bool bFirst = true;
	while (bFirst || !Key.IsEmpty())
	{
		if (Nodes.Num() >= MaxHops)
		{
			Output.Warnings.Add(FString::Printf(TEXT("the parent chain is longer than %d branches; only those were read"), MaxHops));
			break;
		}

		FLoreBranchNode Node;
		FString LookupError;
		if (!InLookup(Key, Node, LookupError))
		{
			if (Nodes.IsEmpty())
			{
				Output.Error = FString::Printf(TEXT("could not read branch '%s': %s"), Key.IsEmpty() ? TEXT("(current)") : *Key, *LookupError);
				return Output;
			}

			Output.Warnings.Add(FString::Printf(TEXT("could not read branch '%s': %s"), *Key, *LookupError));
			if (Output.ChainSource == ELoreBranchChainSource::Parents)
			{
				// The stack lists the ancestors nearest first, so the walk resumes after the unreadable one.
				const int32 StackIndex = Nodes[0].StackIds.IndexOfByKey(Key);
				if (StackIndex != INDEX_NONE)
				{
					StackRemainder.Append(Nodes[0].StackIds.GetData() + StackIndex + 1, Nodes[0].StackIds.Num() - StackIndex - 1);
					Output.ChainSource = ELoreBranchChainSource::Stack;
				}
				else
				{
					Output.ChainSource = ELoreBranchChainSource::Partial;
				}
			}
			if (StackRemainder.IsEmpty())
			{
				break;
			}
			Key = StackRemainder[0];
			StackRemainder.RemoveAt(0);
			continue;
		}

		const FString NodeKey = Node.Id.IsEmpty() ? Node.Name : Node.Id;
		bool bAlreadyVisited = false;
		Visited.Add(NodeKey, &bAlreadyVisited);
		if (bAlreadyVisited)
		{
			Output.Warnings.Add(FString::Printf(TEXT("the parent chain loops back to branch '%s'; the walk stops there"), *Node.Name));
			break;
		}

		Output.Chain.Add(Node.Name);
		if (Output.ChainSource == ELoreBranchChainSource::Stack)
		{
			// Once on the stack, its order decides the next branch; it already lists every ancestor.
			Key = StackRemainder.IsEmpty() ? FString() : StackRemainder[0];
			if (!StackRemainder.IsEmpty())
			{
				StackRemainder.RemoveAt(0);
			}
		}
		else
		{
			Key = Node.ParentId;
		}
		Nodes.Add(MoveTemp(Node));
		bFirst = false;
	}

	if (Nodes.IsEmpty())
	{
		Output.Error = TEXT("no current branch");
		return Output;
	}
	Output.CurrentBranchId = Nodes[0].Id;
	Output.CurrentBranch = Nodes[0].Name;
	Output.CurrentP4Stream = Nodes[0].P4Stream;
	Output.CurrentP4DepotPath = Nodes[0].P4DepotPath;
	if (Nodes.Num() > 1)
	{
		Output.ParentBranch = Nodes[1].Name;
	}

	const auto UseMappedRoot = [&Output, &InParameters]()
	{
		Output.DepotRoot = MapDepotRoot(Output.Branch, InParameters.OfficialBranchDepotRoots);
		Output.Stream = ToStreamRoot(Output.DepotRoot);
		Output.DepotRootSource = Output.DepotRoot.IsEmpty() ? FString() : FString(TEXT("config"));
		if (Output.DepotRoot.IsEmpty())
		{
			Output.Warnings.Add(FString::Printf(TEXT("no [SubmitTool.Lore] OfficialBranchDepotRoots entry matches '%s'; files keep their local paths"), *Output.Branch));
		}
	};

	// Nearest wins: an official branch closer to the current branch is the one its changes merge into,
	// whatever a branch further up carries.
	for (int32 Index = 0; Index < Nodes.Num(); ++Index)
	{
		const FLoreBranchNode& Node = Nodes[Index];
		if (!Node.P4Stream.IsEmpty())
		{
			FString Stream;
			if (NormalizeStreamPath(Node.P4Stream, Stream))
			{
				Output.Branch = Node.Name;
				Output.Stream = Stream;
				Output.DepotRoot = Stream + TEXT("/");
				Output.DepotRootSource = GetStreamMetadataKey();
				if (!Node.P4DepotPath.IsEmpty())
				{
					FString DepotPath;
					if (NormalizeDepotPath(Node.P4DepotPath, DepotPath))
					{
						Output.DepotRoot = DepotPath + TEXT("/");
						Output.DepotRootSource = GetDepotPathMetadataKey();
					}
					else
					{
						Output.Warnings.Add(FString::Printf(TEXT("branch '%s' has %s metadata '%s', which is not a //depot/path; the depot root comes from %s"), *Node.Name, GetDepotPathMetadataKey(), *Node.P4DepotPath, GetStreamMetadataKey()));
					}
				}
				Output.Source = ELoreOfficialBranchSource::Metadata;
				return Output;
			}
			Output.Warnings.Add(FString::Printf(TEXT("branch '%s' has %s metadata '%s', which is not a //depot/stream path; ignored"), *Node.Name, GetStreamMetadataKey(), *Node.P4Stream));
		}

		if (Index == 0)
		{
			continue;
		}
		for (const FString& Pattern : InParameters.OfficialBranchPatterns)
		{
			if (!Pattern.IsEmpty() && Node.Name.MatchesWildcard(Pattern, ESearchCase::CaseSensitive))
			{
				Output.Branch = Node.Name;
				Output.Source = ELoreOfficialBranchSource::Pattern;
				UseMappedRoot();
				return Output;
			}
		}
	}

	if (Nodes.Num() > 1)
	{
		Output.Branch = Nodes[1].Name;
		Output.Source = ELoreOfficialBranchSource::FirstParent;
		Output.Warnings.Add(FString::Printf(TEXT("no branch of the chain has %s metadata or matches OfficialBranchPatterns; using the first parent '%s'"), GetStreamMetadataKey(), *Output.Branch));
		UseMappedRoot();
		return Output;
	}

	Output.Warnings.Add(FString::Printf(TEXT("branch '%s' has no parent and no %s metadata; no official branch"), *Output.CurrentBranch, GetStreamMetadataKey()));
	return Output;
}

bool FLoreOfficialBranchResolver::NormalizeStreamPath(const FString& InValue, FString& OutStream)
{
	FString Value = InValue.TrimStartAndEnd();
	while (Value.Len() > 2 && Value.EndsWith(TEXT("/")))
	{
		Value.LeftChopInline(1);
	}
	if (!Value.StartsWith(TEXT("//")))
	{
		return false;
	}

	TArray<FString> Segments;
	Value.RightChop(2).ParseIntoArray(Segments, TEXT("/"), false);
	if (Segments.Num() < 2)
	{
		return false;
	}
	for (const FString& Segment : Segments)
	{
		if (Segment.IsEmpty() || Segment.Contains(TEXT("...")) || Segment.Contains(TEXT("*")) || Segment.Contains(TEXT("\\"))
			|| Segment.Contains(TEXT(" ")) || Segment.Contains(TEXT("\t")))
		{
			return false;
		}
	}
	OutStream = MoveTemp(Value);
	return true;
}

bool FLoreOfficialBranchResolver::NormalizeDepotPath(const FString& InValue, FString& OutDepotPath)
{
	FString Value = InValue.TrimStartAndEnd();
	if (Value.EndsWith(TEXT("/...")))
	{
		Value.LeftChopInline(4);
	}
	return NormalizeStreamPath(Value, OutDepotPath);
}

FString FLoreOfficialBranchResolver::MapDepotRoot(const FString& InBranch, const TArray<FLoreDepotRootMapping>& InMappings)
{
	if (InBranch.IsEmpty())
	{
		return FString();
	}
	for (const FLoreDepotRootMapping& Mapping : InMappings)
	{
		if (Mapping.Pattern.IsEmpty() || Mapping.DepotRoot.IsEmpty() || !InBranch.MatchesWildcard(Mapping.Pattern, ESearchCase::CaseSensitive))
		{
			continue;
		}
		FString Root = Mapping.DepotRoot.Replace(TEXT("{Branch}"), *InBranch, ESearchCase::CaseSensitive).Replace(TEXT("\\"), TEXT("/"));
		if (!Root.EndsWith(TEXT("/")))
		{
			Root += TEXT("/");
		}
		return Root;
	}
	return FString();
}

bool FLoreOfficialBranchResolver::MapDepotPathToBranch(const FString& InDepotPath, const TArray<FLoreDepotRootMapping>& InMappings, FString& OutBranch, FString& OutRepositoryPath)
{
	static const FString BranchToken = TEXT("{Branch}");
	for (const FLoreDepotRootMapping& Mapping : InMappings)
	{
		if (Mapping.Pattern.IsEmpty() || Mapping.DepotRoot.IsEmpty())
		{
			continue;
		}

		FString Branch;
		const FString Root = Mapping.DepotRoot.Replace(TEXT("\\"), TEXT("/"));
		const int32 TokenIndex = Root.Find(BranchToken, ESearchCase::CaseSensitive);
		if (TokenIndex == INDEX_NONE)
		{
			// A wildcard pattern with a literal root does not say which branch a path belongs to.
			if (Mapping.Pattern.Contains(TEXT("*")) || Mapping.Pattern.Contains(TEXT("?")))
			{
				continue;
			}
			Branch = Mapping.Pattern;
		}
		else
		{
			const FString Prefix = Root.Left(TokenIndex);
			FString Suffix = Root.Mid(TokenIndex + BranchToken.Len());
			if (!Suffix.EndsWith(TEXT("/")))
			{
				Suffix += TEXT("/");
			}
			if (!InDepotPath.StartsWith(Prefix, ESearchCase::CaseSensitive))
			{
				continue;
			}
			const FString Rest = InDepotPath.Mid(Prefix.Len());
			const int32 SuffixIndex = Rest.Find(Suffix, ESearchCase::CaseSensitive);
			if (SuffixIndex <= 0)
			{
				continue;
			}
			Branch = Rest.Left(SuffixIndex);
			if (!Branch.MatchesWildcard(Mapping.Pattern, ESearchCase::CaseSensitive))
			{
				continue;
			}
		}

		// The forward mapping decides: an earlier mapping that claims the same branch with another root wins.
		const FString BranchRoot = MapDepotRoot(Branch, InMappings);
		if (BranchRoot.IsEmpty() || InDepotPath.Len() <= BranchRoot.Len() || !InDepotPath.StartsWith(BranchRoot, ESearchCase::CaseSensitive))
		{
			continue;
		}
		OutBranch = MoveTemp(Branch);
		OutRepositoryPath = InDepotPath.Mid(BranchRoot.Len());
		return true;
	}
	return false;
}

FString FLoreOfficialBranchResolver::SelectDepotPathPrefix(const FLoreParameters& InParameters, const FLoreOfficialBranch& InOfficial)
{
	return InParameters.DepotPathPrefix.IsEmpty() ? InOfficial.DepotRoot : InParameters.DepotPathPrefix;
}

FString FLoreOfficialBranchResolver::ToStreamRoot(const FString& InDepotPathPrefix)
{
	FString Root = InDepotPathPrefix.Replace(TEXT("\\"), TEXT("/"));
	while (Root.EndsWith(TEXT("/")))
	{
		Root.LeftChopInline(1);
	}
	return Root;
}

FString FLoreOfficialBranchResolver::SelectReviewBase(const FString& InExplicitBase, const FString& InParentBranch)
{
	return InExplicitBase.IsEmpty() ? InParentBranch : InExplicitBase;
}

FString FLoreOfficialBranchResolver::Describe(const FLoreOfficialBranch& InOfficial)
{
	if (InOfficial.Source == ELoreOfficialBranchSource::None)
	{
		return FString::Printf(TEXT("none for branch '%s' (rule: none%s%s); chain: %s"),
			*InOfficial.CurrentBranch,
			InOfficial.Error.IsEmpty() ? TEXT("") : TEXT(", "), *InOfficial.Error,
			InOfficial.Chain.IsEmpty() ? TEXT("(empty)") : *FString::Join(InOfficial.Chain, TEXT(" -> ")));
	}
	return FString::Printf(TEXT("'%s' for branch '%s' (rule: %s), stream '%s', depot root '%s'%s%s%s; chain%s: %s"),
		*InOfficial.Branch, *InOfficial.CurrentBranch, LexToString(InOfficial.Source), *InOfficial.Stream,
		InOfficial.DepotRoot.IsEmpty() ? TEXT("(none)") : *InOfficial.DepotRoot,
		InOfficial.DepotRootSource.IsEmpty() ? TEXT("") : TEXT(" (root from "), *InOfficial.DepotRootSource, InOfficial.DepotRootSource.IsEmpty() ? TEXT("") : TEXT(")"),
		InOfficial.ChainSource == ELoreBranchChainSource::Parents ? TEXT("") : *FString::Printf(TEXT(" (read from %s)"), LexToString(InOfficial.ChainSource)),
		*FString::Join(InOfficial.Chain, TEXT(" -> ")));
}

bool FLoreOfficialBranchResolver::EvaluateBranchInfoResult(bool bInSucceeded, int32 InStatusCode, const TArray<FString>& InErrors, bool bInFound, const FLoreBranchNode& InNode, FString& OutError)
{
	if (!bInSucceeded || !bInFound || InNode.Name.IsEmpty())
	{
		OutError = InErrors.IsEmpty()
			? FString::Printf(TEXT("lore branch info ended with status %d%s"), InStatusCode, bInFound ? TEXT("") : TEXT(" and no branch"))
			: FString::Join(InErrors, TEXT(" | "));
		return false;
	}
	return true;
}

FString FLoreOfficialBranchResolver::DescribeMetadataReadFailure(bool bInSucceeded, int32 InStatusCode, const TArray<FString>& InErrors, const FString& InBranch, const TCHAR* InKey)
{
	if (bInSucceeded)
	{
		return FString();
	}
	return FString::Printf(TEXT("could not read metadata '%s' of branch '%s' (%s); treating it as not set, so Lore branch protection decides"),
		InKey, *InBranch, InErrors.IsEmpty() ? *FString::Printf(TEXT("status %d"), InStatusCode) : *FString::Join(InErrors, TEXT(" | ")));
}

bool FLoreOfficialBranchResolver::ReadBranchInfoEvent(FLoreEventView InEvent, FLoreBranchNode& OutNode)
{
	if (FLoreBranchInfoEventDataView Info = InEvent.AsBranchInfo())
	{
		OutNode.Id = Info.GetId().IsZero() ? FString() : Info.GetId().ToString();
		OutNode.Name = Info.GetName().ToString();
		OutNode.ParentId = Info.GetParent().IsZero() ? FString() : Info.GetParent().ToString();
		OutNode.StackIds.Reset();
		for (const FLoreBranchPointView Point : Info.GetStack())
		{
			if (!Point.GetBranch().IsZero())
			{
				OutNode.StackIds.Add(Point.GetBranch().ToString());
			}
		}
		return true;
	}
	return false;
}

void FLoreOfficialBranchResolver::ReadMetadataEvent(FLoreEventView InEvent, const TCHAR* InKey, FString& OutValue)
{
	if (FLoreMetadataEventDataView Metadata = InEvent.AsMetadata())
	{
		if (Metadata.GetKey().ToString() == InKey)
		{
			OutValue = Metadata.GetValue().GetString().ToString();
		}
	}
}

FLoreOfficialBranch FLoreOfficialBranchResolver::Query(const FString& InRootDir, const FLoreParameters& InParameters, const FLoreOfficialBranch* InCached)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FLoreOfficialBranchResolver::Query);

	const FLoreGlobalArgs Globals = FSubmitToolLore::MakeGlobalArgs(InRootDir);
	const auto ReadNode = [&Globals](const FString& InKey, FLoreBranchNode& OutNode, FString& OutError)
	{
		bool bFound = false;
		const auto InfoHandler = [&OutNode, &bFound](FLoreEventView Event, uint64)
		{
			bFound |= ReadBranchInfoEvent(Event, OutNode);
		};
		FLoreBranchInfoArgs InfoArgs;
		if (!InKey.IsEmpty())
		{
			InfoArgs.SetBranch(InKey);
		}
		FLoreEventCallbackConfig InfoCallback(InfoHandler, 0, ELoreFoldChannels::Errors | ELoreFoldChannels::Warnings);
		FLoreResult InfoResult = LoreCore::LoreBranchInfo(Globals, InfoArgs, InfoCallback);
		return EvaluateBranchInfoResult(InfoResult.IsSuccess(), InfoResult.StatusCode, InfoResult.Errors, bFound, OutNode, OutError);
	};

	bool bMetadataReadFailed = false;
	const auto ReadMetadata = [&Globals, &bMetadataReadFailed](const FLoreBranchNode& InNode, const TCHAR* InKey, FString& OutValue)
	{
		const auto MetadataHandler = [InKey, &OutValue](FLoreEventView Event, uint64)
		{
			ReadMetadataEvent(Event, InKey, OutValue);
		};
		FLoreBranchMetadataGetArgs MetadataArgs;
		MetadataArgs.SetBranch(InNode.Id.IsEmpty() ? InNode.Name : InNode.Id).SetKey(InKey);
		FLoreEventCallbackConfig MetadataCallback(MetadataHandler, 0, ELoreFoldChannels::Errors | ELoreFoldChannels::Warnings);
		// A failed read also counts as no metadata; only the log tells it from a missing key.
		const FLoreResult Result = LoreCore::LoreBranchMetadataGet(Globals, MetadataArgs, MetadataCallback);
		const FString Failure = DescribeMetadataReadFailure(Result.IsSuccess(), Result.StatusCode, Result.Errors, InNode.Name.IsEmpty() ? InNode.Id : InNode.Name, InKey);
		if (!Failure.IsEmpty())
		{
			bMetadataReadFailed = true;
			UE_LOGF(LogSubmitTool, Warning, "Lore: official branch: %ls", *Failure);
		}
	};
	const auto ReadStream = [&ReadMetadata](FLoreBranchNode& InOutNode)
	{
		ReadMetadata(InOutNode, GetStreamMetadataKey(), InOutNode.P4Stream);
		// Only a branch with p4-stream is official, so other branches skip the second read.
		if (!InOutNode.P4Stream.IsEmpty())
		{
			ReadMetadata(InOutNode, GetDepotPathMetadataKey(), InOutNode.P4DepotPath);
		}
	};

	// A walk that skipped an unreadable branch is retried rather than reused.
	if (InCached != nullptr && InCached->bAttempted && InCached->Error.IsEmpty() && !InCached->bMetadataReadFailed && InCached->ChainSource == ELoreBranchChainSource::Parents && !InCached->CurrentBranchId.IsEmpty())
	{
		FLoreBranchNode Current;
		FString Error;
		if (ReadNode(FString(), Current, Error) && Current.Id == InCached->CurrentBranchId)
		{
			return *InCached;
		}
	}

	FLoreOfficialBranch Resolved = Resolve(FString(), [&ReadNode, &ReadStream](const FString& InKey, FLoreBranchNode& OutNode, FString& OutError)
	{
		if (!ReadNode(InKey, OutNode, OutError))
		{
			return false;
		}
		ReadStream(OutNode);
		return true;
	}, InParameters);
	Resolved.bMetadataReadFailed = bMetadataReadFailed;
	return Resolved;
}
