// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	// Leaves InOutAttributes with submittool = passed:<InSubmitToolVersion> when bInPassed (dropping the last
	// attribute when the list is full) and without submittool otherwise. False, with InOutAttributes
	// unchanged, when InExcludedTags holds submittool.
	static bool SetSubmitToolAttribute(TArray<FLoreAttribute>& InOutAttributes, bool bInPassed, const FString& InSubmitToolVersion, const FString& InNamePrefix, const TArray<FString>& InExcludedTags);

	static TSharedRef<FJsonObject> MakeRevisionSubject(const FString& InRepositoryId, const FString& InRevisionId);
	static TSharedRef<FJsonObject> MakeChangeRequestSubject(const FString& InChangeRequestId);
	static TSharedRef<FJsonObject> BuildSetRequest(const TSharedRef<FJsonObject>& InSubject, const TArray<FLoreAttribute>& InAttributes);
	static TSharedRef<FJsonObject> BuildRemoveRequest(const TSharedRef<FJsonObject>& InSubject, const TArray<FString>& InNames);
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
	// The change request carries submittool only with bInChangeRequestValidated (its head is the validated
	// revision); without it submittool is removed from the change request after the set.
	// bInChangeRequestMarkerOnly: the change request gets no attributes, only that removal.
	// InOnComplete runs exactly once on the game thread (at once when nothing is sent), also after
	// CancelOperations, never after destruction. A Write while another runs cancels the first.
	void Write(const FString& InRevision, const FString& InChangeRequestId, const FString& InDescription, bool bInChangeRequestValidated, bool bInChangeRequestMarkerOnly, FOnLoreAttributesWritten InOnComplete);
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
	// Upper bound of one Write: the token lookup and every attempt for each of InSteps requests (a set per
	// subject, a removal), each with its own timeout (120 s when none is set), the delays between attempts, and a margin.
	static double GetMaxDurationSeconds(float InRequestTimeoutSeconds, int32 InMaxAttempts, int32 InSteps);

	// Transport and token lookup of the services constructed from now on with a root dir; null restores
	// HTTP and the LoreCore lookup. Lets tests drive a whole model without a server.
	static void SetTransportOverride(TSharedPtr<ILoreWebApiTransport> InTransport, FLoreWebApiAccessResolver InAccessResolver);

	static constexpr float DefaultRetryDelaySeconds = 2.f;
	static constexpr float MinRetryDelaySeconds = 1.f;
	static constexpr float MaxRetryDelaySeconds = 10.f;

private:
	int32 GetMaxAttempts() const { return FMath::Max(1, Parameters.LoreParameters.AttributeMaxAttempts); }
	// Steps of a Write, in order: set on the revision, set on the change request, remove from the change request.
	enum EStep : int32
	{
		RevisionSet,
		ChangeRequestSet,
		ChangeRequestRemove,
		NumSteps,
	};
	FLoreAttributeWrite& GetWrite(int32 InStep) { return InStep == RevisionSet ? LastOutcome.Revision : LastOutcome.ChangeRequest; }
	bool HasWork(int32 InStep) const;
	// Runs the first step from InStep on that has work and whose subject has not failed, or finishes.
	void WriteFrom(int32 InStep);
	void Attempt(int32 InStep, int32 InAttempt);
	void Finish();

	const FSubmitToolParameters& Parameters;
	FLoreWebApiClient Client;
	FLoreWebApiAccessResolver AccessResolver;
	// Each Write gets a generation; answers for an older one are dropped.
	uint32 Generation = 0;
	TArray<FLoreAttribute> Attributes;
	TArray<FLoreAttribute> ChangeRequestAttributes;
	TArray<FString> ChangeRequestRemovals;
	FOnLoreAttributesWritten PendingComplete;
	FTSTicker::FDelegateHandle RetryHandle;
	FLoreAttributeOutcome LastOutcome;
	TSharedRef<bool> AliveToken = MakeShared<bool>(true);
};

Expose_TNameOf(FLoreAttributeService);
