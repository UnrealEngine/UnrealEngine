// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Models/Tag.h"
#include "Logic/Validators/ValidatorDefinition.h"
#include "UObject/Class.h"
#include "Configuration/Configuration.h"
#include "SubmitToolParameters.generated.h"

USTRUCT()
struct FDocumentationLink
{
	GENERATED_BODY()

	UPROPERTY()
	FString Text;
	
	UPROPERTY()
	FString Tooltip;

	UPROPERTY()
	FString Link;
};

USTRUCT()
struct FGeneralParameters 
{
	GENERATED_BODY()

	UPROPERTY()
	FString NewChangelistMessage = TEXT("Submit Tool generated changelist from default");

	UPROPERTY()
	TArray<FString> ForbiddenDescriptions = 
	{
		TEXT("Submit Tool generated changelist from default"),
		TEXT("<saved by perforce>")
	};

	UPROPERTY()
	FString CacheFile = TEXT("$(localappdata)/SubmitTool/SubmitToolCache.cache");

	UPROPERTY()
	uint8 InvalidateCacheHours = 36;
	
	UPROPERTY()
	TArray<FDocumentationLink> HelpLinks;
	
	UPROPERTY()
	uint8 EarlySubmitHour24 = 6;

	UPROPERTY()
	uint8 LateSubmitHour24 = 16;

	UPROPERTY()
	FString OutOfHoursSubmitMessage = TEXT("**** It's $(DateTime) local time, be mindful of submitting late and going away, please remain alert and available for a reasonable period of time (2-3 hours) in case your changes cause issues ****");

	UPROPERTY()
	TArray<FString> GroupsToExclude;
	
	UPROPERTY()
	TMap<FString, FString> PathOverrides;
	
	UPROPERTY()
	TMap<FString, FString> PathOverridesInSourceBuild;
	
	UPROPERTY()
	TArray<FString> AutomaticChangelistTags;

	UPROPERTY()
	TArray<FString> SyncOnStartupPaths;

	UPROPERTY()
	TMap<FString, FString> PrintOnStartupPaths;

	UPROPERTY()
	FString DescriptionGenProcess;

	UPROPERTY()
	FString DescriptionGenTooltip;

	UPROPERTY()
	FString DescriptionGenArgs;

	UPROPERTY()
	FString DescriptionGenParsing;

	UPROPERTY()
	FString DescriptionGenDocumentationUrl;

	UPROPERTY()
	FString RobomergeTrackUrl;
};

USTRUCT()
struct FJiraParameters
{
	GENERATED_BODY()

	UPROPERTY()
	bool bDisableJira = false;

	UPROPERTY()
	FString OAuthClientId;

	UPROPERTY()
	FString OAuthClientSecret;

	UPROPERTY()
	FString CloudID;

	UPROPERTY()
	FString ServerAddress;
	
	UPROPERTY()
	int64 ServiceDeskID;
	
	UPROPERTY()
	int64 RequestFormID;
	
	UPROPERTY()
	FString ServiceDeskToken;

	UPROPERTY()
	FString SwarmUrlField;

	UPROPERTY()
	FString RequestorField;

	UPROPERTY()
	FString PreflightField;

	UPROPERTY()
	FString JiraField;
	
	UPROPERTY()
	FString StreamField;
};

USTRUCT()
struct FPreflightAdditionalTask
{
	GENERATED_BODY()

	UPROPERTY()
	FString RegexPath;

	UPROPERTY()
	FString TaskId;
};

USTRUCT()
struct FPreflightQueryParam
{
	GENERATED_BODY()

	UPROPERTY()
	FString RegexPath;

	UPROPERTY()
	FString Key;

	UPROPERTY()
	FString Value;
};

USTRUCT()
struct FPreflightTemplateDefinition
{
	GENERATED_BODY()

	UPROPERTY()
	FString RegexPath;

	UPROPERTY()
	FString Template;

	// When set, a changelist matching RegexPath is only accepted if one of its tagged preflights ran Template.
	// Checked in addition to, not instead of, the first-match-wins selection done for the start preflight URL.
	UPROPERTY()
	bool bIsRequired = false;

	// DEPRECATED: prefer QueryParams. Retained for backward compatibility — remove in a future release.
	UPROPERTY()
	TArray<FPreflightAdditionalTask> AdditionalTasks;

	UPROPERTY()
	TArray<FPreflightQueryParam> QueryParams;
};

USTRUCT()
struct FPreflightStepRequirement
{
	GENERATED_BODY()

	UPROPERTY()
	FString RegexPath;

	UPROPERTY()
	TArray<FString> Steps;

	UPROPERTY()
	bool bRequireSuccess = true;
};

USTRUCT()
struct FTelemetryParameters
{
	GENERATED_BODY()

	UPROPERTY()
	FString Url;
	UPROPERTY()
	FString Instance;
	UPROPERTY()
	FString RegexStreamAllowlist;
};

UENUM()
enum class EFieldType
{
	Bool = 0,
	Text = 1,
	MultiText = 2,
	Combo = 3,
	PerforceUser = 4,

	UILabel = 99,
	UISpace = 100
};

UENUM()
enum class EJiraFieldType
{
	Object = 0,
	Array = 1,
	String = 2
};

USTRUCT()
struct FJiraIntegrationField
{
	GENERATED_BODY()

	UPROPERTY()
	FString Id;
	UPROPERTY()
	FString Name;
	UPROPERTY()
	FString LabelDisplay;
	UPROPERTY()
	TArray<FString> JiraValues;
	UPROPERTY()
	EFieldType Type;
	UPROPERTY()
	EJiraFieldType JiraType;
	UPROPERTY()
	FString Default;
	UPROPERTY()
	TArray<FString> DependsOn;
	UPROPERTY()
	FString DependsOnValue;
	UPROPERTY()
	TArray<FString> ValidationGroups;
	UPROPERTY()
	bool bRequiredValue;
	UPROPERTY()
	FString Tooltip;
};

USTRUCT()
struct FIntegrationParameters
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FJiraIntegrationField> Fields;
	UPROPERTY()
	TArray<FString> OneOfValidationGroups;
};

USTRUCT()
struct FCopyLogParameters
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FString> LogsToCollect;
};

USTRUCT()
struct FP4LockdownParameters
{
	GENERATED_BODY()

	UPROPERTY()
	TMap<FString, FString> ConfigPaths;
	
	UPROPERTY()
	TArray<FString> AdditionalHardlockedPaths;
	
	UPROPERTY()
	TMap<FString, FString> DynamicConfigPaths;	
};

// One [SubmitTool.Lore] OfficialBranchDepotRoots entry: the depot root files of an official branch
// matching Pattern are reported under.
USTRUCT()
struct FLoreDepotRootMapping
{
	GENERATED_BODY()

	// Wildcard (FString::MatchesWildcard) over the official branch name.
	UPROPERTY()
	FString Pattern;

	// Depot root, e.g. "//Depot/{Branch}/"; {Branch} is replaced with the official branch name.
	UPROPERTY()
	FString DepotRoot;
};

// [SubmitTool.Lore]: read only when -root-dir is a Lore workspace. Host, organization and repository
// values come from config so no deployment's names are compiled in.
USTRUCT()
struct FLoreParameters
{
	GENERATED_BODY()

	// Branch a change request targets. Empty targets the current branch's immediate parent, the branch
	// a PR merges into.
	UPROPERTY()
	FString ReviewBaseBranch;

	// Wildcard patterns naming official branches, used when no branch of the parent chain carries the
	// p4-stream branch metadata. Only ancestors of the current branch are matched.
	UPROPERTY()
	TArray<FString> OfficialBranchPatterns;

	// Depot roots of official branches found without p4-stream metadata; the first matching pattern wins.
	UPROPERTY()
	TArray<FLoreDepotRootMapping> OfficialBranchDepotRoots;

	// Base URL of the Lore Web API RPC endpoint (methods are appended as <package>.<Service>/<Method>).
	// Empty disables change requests.
	UPROPERTY()
	FString WebApiUrl;

	// A web API request with no answer after this many seconds counts as failed. 0 or less uses the
	// HTTP module's default.
	UPROPERTY()
	float RequestTimeoutSeconds = 30.f;

	// Change request web page. Placeholders: {Host} {Organization} {Repository} {Id}.
	UPROPERTY()
	FString ReviewUrlTemplate;

	// Page where a person can open the change request by hand when creating it failed.
	// Placeholders: {Host} {Organization} {Repository} {Base} {Compare}.
	UPROPERTY()
	FString ReviewCreateUrlTemplate;

	UPROPERTY()
	FString WebHost;

	UPROPERTY()
	FString Organization;

	UPROPERTY()
	FString Repository;

	// Repository id, which web API requests take; names change on rename, the id does not.
	UPROPERTY()
	FString RepositoryId;

	// Login of a user picker roster entry, made from its display name: {first} and {last} are its first
	// and last words, lower case. Kept only when FindUser answers the same user. Empty: no roster logins,
	// so users are added by typing their login.
	UPROPERTY()
	FString UserLoginPattern;

	// Pages of the 100 most recently updated change requests whose authors and reviewers make the user
	// picker roster. 0 reads none.
	UPROPERTY()
	int32 UserRosterPages = 5;

	// Walk the working tree for the changelist instead of reading the dirty flags only. A full walk of
	// a large workspace is slow, so StatusPaths can restrict it.
	UPROPERTY()
	bool bScanWorkingTree = false;

	// Walk the working tree and take the untracked files it finds as adds, staged by the commit. Off, a
	// new file joins the change only once the user stages it. Whatever the ignore files miss (build
	// outputs) becomes an add, so this needs complete ignore files.
	UPROPERTY()
	bool bStageUntrackedFiles = false;

	// Repository-relative paths the scan and the status are limited to. Empty means the whole workspace.
	UPROPERTY()
	TArray<FString> StatusPaths;

	// More changed or untracked files than this fail the status: build outputs a missing ignore file let
	// through would otherwise all become adds. 0 means no limit.
	UPROPERTY()
	int32 MaxPendingFiles = 5000;

	// Prepended to each repository-relative path (forward slashes) to form the depot path files are
	// reported with, so depot-anchored validator patterns keep matching. When set it replaces the depot
	// root derived from the official branch; empty uses that root, or the local path when there is none.
	UPROPERTY()
	FString DepotPathPrefix;

	// Create or update the change request of the branch after a successful push. Only the starting
	// value: -create-review / -no-create-review and the user's last GUI choice take precedence.
	UPROPERTY()
	bool bCreateReviewOnSubmit = false;

	// Refuse submit, and end a headless -validate with a session error, when no depot root is known for
	// the current branch and DepotPathPrefix is empty: depot-anchored validator patterns would not match.
	UPROPERTY()
	bool bRequireOfficialDepotRoot = false;

	// When the branch already has an active change request, overwrite its title and description with
	// the submitted ones. Off: the change request is reused as it is.
	UPROPERTY()
	bool bUpdateReviewOnResubmit = false;

	// Branch Lore DownloadFiles reads depot paths from instead of their OfficialBranchDepotRoots branch.
	// Read from the Lore layers and -ini-file only.
	UPROPERTY()
	FString StartupConfigBranchOverride;

	// Value of $(LoreChangeArgs) in validator arguments when the working changes are validated.
	UPROPERTY()
	FString PendingChangeArguments;

	// Value of $(LoreChangeArgs) when an existing revision is validated; {Revision} is replaced by its hash.
	UPROPERTY()
	FString RevisionChangeArguments;

	// Value of $(LoreChangeArgs) when a change request only run validates a range of revisions; {BaseRevision}
	// is replaced by the hash the range starts after and {Revision} by the head's.
	UPROPERTY()
	FString RangeChangeArguments;

	// After a commit of validated files (pushed or not), and after a push of a revision validated with
	// -revision, record that revision in the branch metadata (last-validated-revision).
	UPROPERTY()
	bool bRecordLastValidatedRevision = false;

	// With no pending files and nothing to push, create or update the branch's change request without a
	// commit. The revisions after last-validated-revision (else after the branch point) are validated first;
	// none when the head is the last validated revision.
	UPROPERTY()
	bool bReviewOnlyWithoutChanges = false;

	// After a commit (pushed or not), record every tag of the commit message as a Lore Web API attribute
	// on the revision SubmitTool committed or validated. The tags stay in the message. Needs WebApiUrl and RepositoryId.
	UPROPERTY()
	bool bWriteTagAttributes = false;

	// Also record them on the change request the submit created or reused. The submittool attribute goes on
	// it only when the branch head is the validated revision, and is removed from it otherwise.
	UPROPERTY()
	bool bWriteTagAttributesOnChangeRequest = false;

	// Tags not recorded as attributes, by tag id ("#tests") or attribute name ("tests"). Empty records every tag.
	UPROPERTY()
	TArray<FString> ExcludedAttributeTags;

	// Prepended to every attribute name.
	UPROPERTY()
	FString AttributeNamePrefix;

	// Requests per attribute subject, retries of a busy or briefly unavailable server included.
	UPROPERTY()
	int32 AttributeMaxAttempts = 3;
};

USTRUCT()
struct FOAuthTokenParams
{
	GENERATED_BODY()

	UPROPERTY()
	FString OAuthTokenTool;

	UPROPERTY()
	FString OAuthArgs;

	UPROPERTY()
	FString OAuthFile;

	// Name of an environment variable holding a token. Used instead of running OAuthTokenTool when set.
	UPROPERTY()
	FString OAuthTokenEnvVar;

	// Name of an environment variable holding the path of a file that contains a token.
	UPROPERTY()
	FString OAuthTokenFileEnvVar;
};

USTRUCT()
struct FIncompatibleFilesGroup
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FString> FileGroups;

	UPROPERTY()
	bool bIsError = false;

	UPROPERTY()
	FString Title = TEXT("Files from different groups");

	UPROPERTY()
	FString MessageFormat = TEXT("You are submitting files in the same CL in these locations:\n{Groups}");

	const FString GetMessage() const
	{
		TArray<FString> SubstFileGroups;
		for(const FString& Group : FileGroups)
		{
			SubstFileGroups.Add(FConfiguration::Substitute(Group));
		}

		FStringFormatNamedArguments Args = {
			{
				TEXT("Groups"),
				FString::Join(SubstFileGroups, TEXT("\n"))
			}
		};

		return FString::Format(*MessageFormat, Args);
	};
};

USTRUCT()
struct FIncompatibleFilesParams
{
	GENERATED_BODY()
	
	UPROPERTY()
	TArray<FIncompatibleFilesGroup> IncompatibleFileGroups;
};


USTRUCT()
struct FHordeParameters
{
	GENERATED_BODY()

	UPROPERTY()
	FString HordeServerAddress;
	UPROPERTY()
	FString StartPreflightURLFormat;
	UPROPERTY()
	FString FindPreflightURLFormat;
	UPROPERTY()
	FString FindSinglePreflightURLFormat;
	UPROPERTY()
	float FetchPreflightEachSeconds = 180;
	UPROPERTY()
	float FetchPreflightEachSecondsWhenInProgress = 90;
	UPROPERTY()
	FString DefaultPreflightTemplate;

	// Empty turns the suggestion route off, and templates come from Definitions alone.
	UPROPERTY()
	FString PresubmitHubSuggestURLFormat;

	UPROPERTY()
	TArray<FPreflightTemplateDefinition> Definitions;
	UPROPERTY()
	TArray<FPreflightStepRequirement> RequireStepsInPreflight;
};

USTRUCT()
struct FAutoUpdateParameters
{
	GENERATED_BODY()

	UPROPERTY()
	bool bIsAutoUpdateOn = false;
};

// Per stage: G = global + provider layers, S = stream + platform layers.
UENUM()
enum class EConfigServiceRollout : uint8
{
	Off,
	// Fetched for comparison, not loaded.
	Shadow,
	Primary
};

// [SubmitTool.ConfigService]. The defaults keep the client off; hosts come only from config.
USTRUCT()
struct FConfigServiceParameters
{
	GENERATED_BODY()

	// Read endpoint including the tool, the client appends /{channel}?... Empty disables the client.
	UPROPERTY()
	FString Url;

	// Response shape. Only Resolved is implemented.
	UPROPERTY()
	FString Mode = TEXT("Resolved");

	UPROPERTY()
	EConfigServiceRollout Rollout = EConfigServiceRollout::Off;

	// Capped at Rollout.
	UPROPERTY()
	EConfigServiceRollout StreamRollout = EConfigServiceRollout::Off;

	// One deadline for all service traffic, from the start of the init task.
	UPROPERTY()
	float TimeoutSeconds = 5.0f;

	UPROPERTY()
	int32 LastGoodMaxAgeDays = 14;

	UPROPERTY()
	int32 StreamHintMaxAgeDays = 30;

	UPROPERTY()
	int32 MaxResponseBytes = 262144;

	// Primary only: write the print result when neither the service nor a last-good entry gave anything.
	UPROPERTY()
	bool bFallbackToPrint = true;

	// devqa, preview or live; empty derives it from the DeployId.
	UPROPERTY()
	FString ChannelOverride;

	// Project config layers to drop, each with its <Name>Platform sibling.
	UPROPERTY()
	TArray<FString> ProjectConfigLayerExcludes;
};

enum class EConfigServiceSource : uint8
{
	None,
	Network,
	NotModified,
	LastGood,
	Print
};

struct FConfigServiceOutcome
{
	// This run's modes, after the print kill switch.
	EConfigServiceRollout Rollout = EConfigServiceRollout::Off;
	EConfigServiceRollout StreamRollout = EConfigServiceRollout::Off;
	EConfigServiceSource Source = EConfigServiceSource::None;
	// HTTP code, or the failure class (disabled, timeout, connect, invalid, ...).
	FString Status;
	FString Reason;
	FString Channel;
	FString Provider;
	FString Platform;
	// Stream sent in the request that was applied; empty when none was sent.
	FString Stream;
	// override, hint, ugs or none.
	FString StreamHintSource;
	bool bStreamVerified = false;
	FString ResolvedStream;
	FString StreamReason;
	FString Generation;
	FString ETag8;
	FString Layers;
	double LastGoodAgeHours = -1.0;
	int32 PhaseMs = -1;
	int32 MismatchCount = -1;
	int32 RequestCount = 0;
};

struct FSubmitToolParameters
{
	FGeneralParameters GeneralParameters;
	FTelemetryParameters Telemetry;
	TArray<FTagDefinition> AvailableTags;
	TMap<FString, FString> Validators;
	TMap<FString, FString> PresubmitOperations;
	FJiraParameters JiraParameters;
	FIntegrationParameters IntegrationParameters;
	FCopyLogParameters CopyLogParameters;
	FP4LockdownParameters P4LockdownParameters;
	FOAuthTokenParams OAuthParameters;
	FIncompatibleFilesParams IncompatibleFilesParams;
	FHordeParameters HordeParameters;
	FAutoUpdateParameters AutoUpdateParameters;
	FLoreParameters LoreParameters;
	FConfigServiceParameters ConfigServiceParameters;
	FConfigServiceOutcome ConfigServiceOutcome;
};
