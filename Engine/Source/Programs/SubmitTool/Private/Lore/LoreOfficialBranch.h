// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FLoreEventView;
struct FLoreDepotRootMapping;
struct FLoreParameters;

// Which rule picked the official branch.
enum class ELoreOfficialBranchSource : uint8
{
	// Not resolved: no official branch, no derived depot root.
	None,
	// The first branch of the chain carrying a valid p4-stream branch metadata value.
	Metadata,
	// The first ancestor matching [SubmitTool.Lore] OfficialBranchPatterns.
	Pattern,
	// The parent of the current branch, when neither rule found one.
	FirstParent,
};

const TCHAR* LexToString(ELoreOfficialBranchSource InSource);

// One branch of the parent chain, as the resolver sees it.
struct FLoreBranchNode
{
	// Key the parent references; the name when the source has no ids.
	FString Id;
	FString Name;
	// Id (or name) of the parent branch; empty for a root branch.
	FString ParentId;
	// Raw p4-stream branch metadata value; empty when the branch has none.
	FString P4Stream;
	// Raw p4-depot-path branch metadata value; empty when the branch has none.
	FString P4DepotPath;
	// Ancestor branch ids Lore records for this branch (its stack), nearest first; empty when unknown.
	TArray<FString> StackIds;
};

// How the branches the resolver picked from were read.
enum class ELoreBranchChainSource : uint8
{
	// Parent by parent, up to a root, a loop or the hop limit.
	Parents,
	// A parent could not be read, so the walk went on with the current branch's stack, skipping the
	// branches that could not be read.
	Stack,
	// A parent could not be read and no stack covered it: only the branches read before it were used.
	Partial,
};

const TCHAR* LexToString(ELoreBranchChainSource InSource);

// The official (non-user) branch the current branch descends from, and the depot root it maps to.
struct FLoreOfficialBranch
{
	// Branch the walk started from.
	FString CurrentBranchId;
	FString CurrentBranch;
	// Official branch name; empty when Source is None.
	FString Branch;
	// The p4-stream value, or the derived depot root, without a trailing "/".
	FString Stream;
	// Depot root with a trailing "/"; empty when none is known.
	FString DepotRoot;
	// Where DepotRoot came from: the p4-depot-path or p4-stream metadata key, "config", or empty.
	FString DepotRootSource;
	// Name of the current branch's immediate parent; empty for a root branch or when unread.
	FString ParentBranch;
	ELoreOfficialBranchSource Source = ELoreOfficialBranchSource::None;
	ELoreBranchChainSource ChainSource = ELoreBranchChainSource::Parents;
	// Raw p4-stream and p4-depot-path metadata of the current branch, as read by the walk.
	FString CurrentP4Stream;
	FString CurrentP4DepotPath;
	// Branch names walked, current branch first.
	TArray<FString> Chain;
	TArray<FString> Warnings;
	// Why resolution failed; empty otherwise.
	FString Error;
	// Set once a resolution ran, whatever its outcome.
	bool bAttempted = false;
	// Set when a metadata read of the walk failed, so the result is read again instead of reused.
	bool bMetadataReadFailed = false;
	// Set when a caller stopped waiting for a resolution that was still running; nothing else is set then.
	bool bPending = false;
};

// Resolves the official branch over a branch graph. The walk is a pure function of the lookup so it can
// be tested without a workspace; Query is the LoreCore adapter.
class FLoreOfficialBranchResolver
{
public:
	static constexpr int32 MaxHops = 32;
	static const TCHAR* GetStreamMetadataKey() { return TEXT("p4-stream"); }
	// Perforce can map a stream to a different depot root (virtual and task streams), and validators
	// match depot paths, so the root prefers this key over p4-stream.
	static const TCHAR* GetDepotPathMetadataKey() { return TEXT("p4-depot-path"); }

	// Answers the branch with id or name InKey, or the current branch for an empty key. False with
	// OutError when it cannot be read.
	using FLookup = TFunctionRef<bool(const FString& InKey, FLoreBranchNode& OutNode, FString& OutError)>;

	// Walks from InStartKey up the parents (at most MaxHops branches, stopping on a cycle) and picks the
	// official branch: the nearest branch of the chain that has valid p4-stream metadata or, for an
	// ancestor, matches OfficialBranchPatterns; else the first parent. When a parent cannot be read the
	// walk goes on with the current branch's stack, else it decides over the branches read so far
	// (ChainSource says which). With metadata the depot root comes from the official branch's
	// p4-depot-path when valid, else from its p4-stream; with a pattern from OfficialBranchDepotRoots.
	static FLoreOfficialBranch Resolve(const FString& InStartKey, FLookup InLookup, const FLoreParameters& InParameters);

	// "//Depot/Stream" from a p4-stream value with or without trailing "/"; false when the value is not
	// a //depot/stream path.
	static bool NormalizeStreamPath(const FString& InValue, FString& OutStream);

	// "//Depot/Path" from a p4-depot-path value, also accepting a trailing "/..."; false when invalid.
	static bool NormalizeDepotPath(const FString& InValue, FString& OutDepotPath);

	// Depot root of the first mapping whose pattern matches InBranch, {Branch} substituted and ending
	// with "/"; empty when none matches.
	static FString MapDepotRoot(const FString& InBranch, const TArray<FLoreDepotRootMapping>& InMappings);

	// The reverse of MapDepotRoot: the branch whose depot root InDepotPath is under and the repository path
	// below that root. A literal root names its branch through a pattern without wildcards; a {Branch}
	// root takes the branch from the path and requires it to match the pattern. False when no mapping
	// gives a branch that MapDepotRoot maps back to a prefix of InDepotPath.
	static bool MapDepotPathToBranch(const FString& InDepotPath, const TArray<FLoreDepotRootMapping>& InMappings, FString& OutBranch, FString& OutRepositoryPath);

	// The prefix file depot paths are built with: an explicit DepotPathPrefix, else the official
	// branch's depot root, else empty (local paths).
	static FString SelectDepotPathPrefix(const FLoreParameters& InParameters, const FLoreOfficialBranch& InOfficial);

	// $(StreamRoot): InDepotPathPrefix without trailing "/".
	static FString ToStreamRoot(const FString& InDepotPathPrefix);

	// The change request base: an explicit ReviewBaseBranch, else the current branch's immediate parent,
	// which is the branch a PR merges into. Config keying stays on the official branch.
	static FString SelectReviewBase(const FString& InExplicitBase, const FString& InParentBranch);

	// One log line: the rule that decided, the branch, the depot root and the chain walked.
	static FString Describe(const FLoreOfficialBranch& InOfficial);

	// Maps one branch info event onto OutNode (id, name, parent); true when it was a branch info event.
	static bool ReadBranchInfoEvent(FLoreEventView InEvent, FLoreBranchNode& OutNode);
	// Sets OutValue to the string value of a metadata event for InKey; other events leave it as is.
	static void ReadMetadataEvent(FLoreEventView InEvent, const TCHAR* InKey, FString& OutValue);
	// Whether a finished branch info call read a branch; OutError says why not from the call's status and errors.
	static bool EvaluateBranchInfoResult(bool bInSucceeded, int32 InStatusCode, const TArray<FString>& InErrors, bool bInFound, const FLoreBranchNode& InNode, FString& OutError);
	// The warning for a branch metadata read that failed, or empty when it succeeded: a missing key
	// succeeds with no metadata event. Either way the key counts as not present.
	static FString DescribeMetadataReadFailure(bool bInSucceeded, int32 InStatusCode, const TArray<FString>& InErrors, const FString& InBranch, const TCHAR* InKey);

	// Resolves for the workspace at InRootDir with LoreCore. Blocks; runs branch info and branch
	// metadata operations on the workspace. When InCached was resolved for the same current branch only
	// that branch is read and InCached is returned.
	static FLoreOfficialBranch Query(const FString& InRootDir, const FLoreParameters& InParameters, const FLoreOfficialBranch* InCached);
};
