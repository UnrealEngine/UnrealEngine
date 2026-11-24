// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Logic/Services/Interfaces/ISubmitToolService.h"
#include "Lore/LoreWebApi.h"
#include "Parameters/SubmitToolParameters.h"

class FJsonObject;
struct FTagDefinition;

// One attribute as SetAttributes takes it: a name and its values.
struct FLoreAttribute
{
	FString Name;
	TArray<FString> Values;
};

// The attributes a commit message maps to, and what the mapping had to change to fit the server's rules.
struct FLoreAttributeMapping
{
	TArray<FLoreAttribute> Attributes;
	// Values rewritten, cut or dropped, and tags dropped (no usable name, a name already taken, over the limit).
	int32 Alterations = 0;
	TArray<FString> Notes;
};

// Maps the tags of a commit message to attributes. Holds no state.
class FLoreAttributeMapper
{
public:
	static constexpr int32 MaxNameLength = 128;
	static constexpr int32 MaxValueLength = 256;
	static constexpr int32 MaxValues = 32;
	static constexpr int32 MaxAttributes = 64;
	inline static const TCHAR* SubmitToolName = TEXT("submittool");
	inline static const TCHAR* PassedPrefix = TEXT("passed:");
	inline static const TCHAR* BooleanValue = TEXT("true");

	// InPrefix and InTagId without its '#', lower case; each run of characters outside [a-z0-9._-]
	// becomes one '-', '-' is trimmed at both ends, cut to MaxNameLength. Empty when nothing is left.
	static FString MakeName(const FString& InPrefix, const FString& InTagId);
	// Leading '@' dropped; each run of characters outside [A-Za-z0-9._:/=-] becomes one '-', '-' is
	// trimmed at both ends, cut to MaxValueLength. Empty when nothing is left.
	static FString SanitizeValue(const FString& InValue);
	// Every tag of InDescription, in order. The enabled InTags parse as the tag service parses them; any
	// other line starting with '#' and a letter is a tag whose values are split on ',' and spaces. A tag
	// without values is BooleanValue when it is Boolean or unregistered, and left out otherwise.
	// A #submittool line of any value maps to submittool = passed:<InSubmitToolVersion>. The first tag of a name wins.
	// InExcludedTags hold tag ids or names, compared without InNamePrefix.
	static FLoreAttributeMapping BuildAttributes(const FString& InDescription, const TArray<FTagDefinition>& InTags, const FString& InSubmitToolVersion, const FString& InNamePrefix, const TArray<FString>& InExcludedTags);

	static TSharedRef<FJsonObject> MakeRevisionSubject(const FString& InRepositoryId, const FString& InRevisionId);
	static TSharedRef<FJsonObject> MakeChangeRequestSubject(const FString& InChangeRequestId);
	static TSharedRef<FJsonObject> BuildSetRequest(const TSharedRef<FJsonObject>& InSubject, const TArray<FLoreAttribute>& InAttributes);
	static TSharedRef<FJsonObject> BuildListRequest(const TSharedRef<FJsonObject>& InSubject);
	// {"attributes": [...]} of a Set or List answer; an absent list is an empty one.
	static bool ParseAttributes(const TSharedPtr<FJsonObject>& InResponse, TArray<FLoreAttribute>& OutAttributes);
	// 64 lowercase hex digits, not all zeros: the revision id a subject takes.
	static bool IsRevisionId(const FString& InValue);
};

// One subject of a write; Id is empty when it was not asked for.
struct FLoreAttributeWrite
{
	FString Id;
	bool bWritten = false;
	FString Error;

	bool IsRequested() const { return !Id.IsEmpty(); }
};

// What the last Write did, for the log and the headless result.
struct FLoreAttributeOutcome
{
	// False when nothing was sent: writing is off, no subject, or no tags.
	bool bAttempted = false;
	int32 NumAttributes = 0;
	int32 Alterations = 0;
	FLoreAttributeWrite Revision;
	FLoreAttributeWrite ChangeRequest;

	bool IsSuccess() const { return bAttempted && (!Revision.IsRequested() || Revision.bWritten) && (!ChangeRequest.IsRequested() || ChangeRequest.bWritten); }
};

using FOnLoreAttributesWritten = TFunction<void(const FLoreAttributeOutcome&)>;

// Records the tags of a commit message as Lore Web API attributes ([SubmitTool.Lore] bWriteTagAttributes),
// with the repository access token Lore keeps for the workspace. A failure is reported, never retried
// past AttributeMaxAttempts, and never touches the commit.
class FLoreAttributeService final : public ISubmitToolService
{
public:
	FLoreAttributeService(const FSubmitToolParameters& InParameters, const FString& InRootDir);
	FLoreAttributeService(const FSubmitToolParameters& InParameters, TSharedRef<ILoreWebApiTransport> InTransport, FLoreWebApiAccessResolver InAccessResolver);
	virtual ~FLoreAttributeService() override;

	// bWriteTagAttributes, with WebApiUrl and RepositoryId set.
	bool IsEnabled() const;
	bool WritesChangeRequest() const { return IsEnabled() && Parameters.LoreParameters.bWriteTagAttributesOnChangeRequest; }

	// Sets the attributes of InDescription on InRevision, then on InChangeRequestId, each when not empty.
	// InOnComplete runs exactly once on the game thread (at once when nothing is sent), also after
	// CancelOperations, never after destruction. A Write while another runs cancels the first.
	void Write(const FString& InRevision, const FString& InChangeRequestId, const FString& InDescription, FOnLoreAttributesWritten InOnComplete);
	// Stops the requests and retries; a running Write completes with the unwritten subjects failed.
	void CancelOperations();
	bool IsRequestRunning() const { return bool(PendingComplete); }
	const FLoreAttributeOutcome& GetLastOutcome() const { return LastOutcome; }

	enum class ERetry : uint8
	{
		None,
		Now,
		AfterDelay,
	};
	// Whether a failed SetAttributes is worth sending again, and after how long: a busy server after its
	// RetryInfo delay (clamped), a concurrent change at once, no answer or an unavailable server after
	// DefaultRetryDelaySeconds. Anything else would fail the same way again.
	static ERetry ClassifyFailure(const FLoreWebApiResult& InResult, float& OutDelaySeconds);
	// Upper bound of one Write: the token lookup and every attempt for each subject, each with its own
	// timeout (120 s when none is set), the delays between attempts, and a margin.
	static double GetMaxDurationSeconds(float InRequestTimeoutSeconds, int32 InMaxAttempts, int32 InSubjects);

	// Transport and token lookup of the services constructed from now on with a root dir; null restores
	// HTTP and the LoreCore lookup. Lets tests drive a whole model without a server.
	static void SetTransportOverride(TSharedPtr<ILoreWebApiTransport> InTransport, FLoreWebApiAccessResolver InAccessResolver);

	static constexpr float DefaultRetryDelaySeconds = 2.f;
	static constexpr float MinRetryDelaySeconds = 1.f;
	static constexpr float MaxRetryDelaySeconds = 10.f;

private:
	int32 GetMaxAttempts() const { return FMath::Max(1, Parameters.LoreParameters.AttributeMaxAttempts); }
	FLoreAttributeWrite& GetWrite(int32 InSubject) { return InSubject == 0 ? LastOutcome.Revision : LastOutcome.ChangeRequest; }
	// Writes the first requested subject from InSubject on (0 revision, 1 change request), or finishes.
	void WriteFrom(int32 InSubject);
	void Attempt(int32 InSubject, int32 InAttempt);
	void Finish();

	const FSubmitToolParameters& Parameters;
	FLoreWebApiClient Client;
	FLoreWebApiAccessResolver AccessResolver;
	// Each Write gets a generation; answers for an older one are dropped.
	uint32 Generation = 0;
	TArray<FLoreAttribute> Attributes;
	FOnLoreAttributesWritten PendingComplete;
	FTSTicker::FDelegateHandle RetryHandle;
	FLoreAttributeOutcome LastOutcome;
	TSharedRef<bool> AliveToken = MakeShared<bool>(true);
};

Expose_TNameOf(FLoreAttributeService);
