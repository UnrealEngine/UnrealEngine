// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Lore/LoreAttributes.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Logging/SubmitToolLog.h"
#include "Models/Tag.h"
#include "Models/TagDefinition.h"
#include "Version/AppVersion.h"

namespace LoreAttributesPrivate
{
	bool IsNameChar(TCHAR InChar)
	{
		return (InChar >= TEXT('a') && InChar <= TEXT('z')) || (InChar >= TEXT('0') && InChar <= TEXT('9')) || InChar == TEXT('.') || InChar == TEXT('_') || InChar == TEXT('-');
	}

	bool IsValueChar(TCHAR InChar)
	{
		return (InChar >= TEXT('A') && InChar <= TEXT('Z')) || (InChar >= TEXT('a') && InChar <= TEXT('z')) || (InChar >= TEXT('0') && InChar <= TEXT('9'))
			|| InChar == TEXT('.') || InChar == TEXT('_') || InChar == TEXT(':') || InChar == TEXT('/') || InChar == TEXT('=') || InChar == TEXT('-');
	}

	// Each run of characters failing InIsAllowed becomes one '-'; '-' trimmed at both ends; cut to InMaxLength.
	FString Collapse(const FString& InText, TFunctionRef<bool(TCHAR)> InIsAllowed, int32 InMaxLength)
	{
		FString Result;
		Result.Reserve(InText.Len());
		bool bInRun = false;
		for (const TCHAR Char : InText)
		{
			if (InIsAllowed(Char))
			{
				Result.AppendChar(Char);
				bInRun = false;
			}
			else if (!bInRun)
			{
				Result.AppendChar(TEXT('-'));
				bInRun = true;
			}
		}
		Result.TrimCharInline(TEXT('-'), nullptr);
		if (Result.Len() > InMaxLength)
		{
			Result.LeftInline(InMaxLength);
			Result.TrimCharInline(TEXT('-'), nullptr);
		}
		return Result;
	}

	TSharedPtr<ILoreWebApiTransport> TransportOverride;
	FLoreWebApiAccessResolver AccessResolverOverride;

	// One tag found in the description, before mapping.
	struct FFoundTag
	{
		int32 Position = 0;
		FString TagId;
		TArray<FString> Values;
		bool bValuelessIsTrue = false;
	};
}

FString FLoreAttributeMapper::MakeName(const FString& InPrefix, const FString& InTagId)
{
	FString TagId = InTagId.TrimStartAndEnd();
	TagId.RemoveFromStart(TEXT("#"));
	return LoreAttributesPrivate::Collapse((InPrefix + TagId).ToLower(), LoreAttributesPrivate::IsNameChar, MaxNameLength);
}

FString FLoreAttributeMapper::SanitizeValue(const FString& InValue)
{
	FString Value = InValue.TrimStartAndEnd();
	while (Value.StartsWith(TEXT("@"), ESearchCase::CaseSensitive))
	{
		Value.RightChopInline(1);
	}
	return LoreAttributesPrivate::Collapse(Value, LoreAttributesPrivate::IsValueChar, MaxValueLength);
}

FLoreAttributeMapping FLoreAttributeMapper::BuildAttributes(const FString& InDescription, const TArray<FTagDefinition>& InTags, const FString& InSubmitToolVersion, const FString& InNamePrefix, const TArray<FString>& InExcludedTags)
{
	using namespace LoreAttributesPrivate;
	const FString Description = InDescription.Replace(TEXT("\r\n"), TEXT("\n")).Replace(TEXT("\r"), TEXT("\n"));

	TArray<FFoundTag> Found;
	TArray<TPair<int32, int32>> RegisteredSpans;
	for (const FTagDefinition& Definition : InTags)
	{
		if (Definition.bIsDisabled || Definition.TagId.IsEmpty())
		{
			continue;
		}
		FTag Tag(Definition);
		if (!Tag.ParseTag(Description))
		{
			continue;
		}
		const int32 Start = static_cast<int32>(Tag.StartPos);
		RegisteredSpans.Emplace(Start, Start + static_cast<int32>(Tag.LastSize));
		FFoundTag& Entry = Found.AddDefaulted_GetRef();
		// The match can start at the newline before the tag.
		Entry.Position = Description.IsValidIndex(Start) && Description[Start] == TEXT('\n') ? Start + 1 : Start;
		Entry.TagId = Definition.TagId;
		Entry.Values = Tag.GetValues();
		Entry.bValuelessIsTrue = Definition.InputType.Equals(TEXT("Boolean"), ESearchCase::IgnoreCase);
	}

	int32 LineStart = 0;
	while (LineStart <= Description.Len())
	{
		int32 LineEnd = Description.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromStart, LineStart);
		if (LineEnd == INDEX_NONE)
		{
			LineEnd = Description.Len();
		}
		int32 HashPos = LineStart;
		while (HashPos < LineEnd && FChar::IsWhitespace(Description[HashPos]))
		{
			++HashPos;
		}
		const bool bIsTagLine = HashPos + 1 < LineEnd && Description[HashPos] == TEXT('#') && FChar::IsAlpha(Description[HashPos + 1]);
		const bool bRegistered = RegisteredSpans.ContainsByPredicate([HashPos](const TPair<int32, int32>& Span) { return HashPos >= Span.Key && HashPos < Span.Value; });
		if (bIsTagLine && !bRegistered)
		{
			const FString Line = Description.Mid(HashPos, LineEnd - HashPos).TrimEnd();
			int32 KeyEnd = 0;
			while (KeyEnd < Line.Len() && !FChar::IsWhitespace(Line[KeyEnd]))
			{
				++KeyEnd;
			}
			FFoundTag& Entry = Found.AddDefaulted_GetRef();
			Entry.Position = HashPos;
			Entry.TagId = Line.Left(KeyEnd);
			const TCHAR* Delimiters[] = { TEXT(","), TEXT(" "), TEXT("\t") };
			Line.Mid(KeyEnd).ParseIntoArray(Entry.Values, Delimiters, UE_ARRAY_COUNT(Delimiters), true);
			Entry.bValuelessIsTrue = true;
		}
		LineStart = LineEnd + 1;
	}
	Found.StableSort([](const FFoundTag& A, const FFoundTag& B) { return A.Position < B.Position; });

	TSet<FString> Excluded;
	for (const FString& Tag : InExcludedTags)
	{
		Excluded.Add(MakeName(FString(), Tag));
	}

	FLoreAttributeMapping Mapping;
	for (const FFoundTag& Entry : Found)
	{
		const FString BareName = MakeName(FString(), Entry.TagId);
		if (Excluded.Contains(BareName))
		{
			continue;
		}
		const FString Name = MakeName(InNamePrefix, Entry.TagId);
		if (Name.IsEmpty())
		{
			++Mapping.Alterations;
			Mapping.Notes.Add(FString::Printf(TEXT("%s has no usable attribute name; left out"), *Entry.TagId));
			continue;
		}
		if (Mapping.Attributes.ContainsByPredicate([&Name](const FLoreAttribute& Attribute) { return Attribute.Name.Equals(Name, ESearchCase::CaseSensitive); }))
		{
			++Mapping.Alterations;
			Mapping.Notes.Add(FString::Printf(TEXT("%s maps to '%s', which an earlier tag already set; left out"), *Entry.TagId, *Name));
			continue;
		}

		FLoreAttribute Attribute;
		Attribute.Name = Name;
		// The model keeps an existing #submittool line of any version, so the line's value can be stale;
		// attributes are written only after this version's validation passed.
		const bool bSubmitToolPassed = BareName.Equals(SubmitToolName, ESearchCase::CaseSensitive) && !InSubmitToolVersion.IsEmpty();
		if (bSubmitToolPassed)
		{
			Attribute.Values.Add(SanitizeValue(PassedPrefix + InSubmitToolVersion));
		}
		else
		{
			for (const FString& RawValue : Entry.Values)
			{
				const FString Value = SanitizeValue(RawValue);
				// FString::operator== ignores case; the server tells values apart by case.
				const bool bDuplicate = Attribute.Values.ContainsByPredicate([&Value](const FString& Existing) { return Existing.Equals(Value, ESearchCase::CaseSensitive); });
				if (Value.IsEmpty() || bDuplicate || Attribute.Values.Num() >= MaxValues)
				{
					++Mapping.Alterations;
					Mapping.Notes.Add(FString::Printf(TEXT("%s: value '%s' left out"), *Entry.TagId, *RawValue));
					continue;
				}
				if (!Value.Equals(RawValue, ESearchCase::CaseSensitive))
				{
					++Mapping.Alterations;
					Mapping.Notes.Add(FString::Printf(TEXT("%s: value '%s' recorded as '%s'"), *Entry.TagId, *RawValue, *Value));
				}
				Attribute.Values.Add(Value);
			}
			if (Entry.Values.IsEmpty() && Entry.bValuelessIsTrue)
			{
				Attribute.Values.Add(BooleanValue);
			}
		}
		if (Attribute.Values.IsEmpty())
		{
			continue;
		}
		if (Mapping.Attributes.Num() >= MaxAttributes)
		{
			++Mapping.Alterations;
			Mapping.Notes.Add(FString::Printf(TEXT("%s left out: a subject holds at most %d attributes"), *Entry.TagId, MaxAttributes));
			continue;
		}
		Mapping.Attributes.Add(MoveTemp(Attribute));
	}
	return Mapping;
}

TSharedRef<FJsonObject> FLoreAttributeMapper::MakeRevisionSubject(const FString& InRepositoryId, const FString& InRevisionId)
{
	TSharedRef<FJsonObject> Revision = MakeShared<FJsonObject>();
	Revision->SetStringField(TEXT("repositoryId"), InRepositoryId);
	Revision->SetStringField(TEXT("revisionId"), InRevisionId);
	TSharedRef<FJsonObject> Subject = MakeShared<FJsonObject>();
	Subject->SetObjectField(TEXT("revision"), Revision);
	return Subject;
}

TSharedRef<FJsonObject> FLoreAttributeMapper::MakeChangeRequestSubject(const FString& InChangeRequestId)
{
	TSharedRef<FJsonObject> ChangeRequest = MakeShared<FJsonObject>();
	ChangeRequest->SetStringField(TEXT("changeRequestId"), InChangeRequestId);
	TSharedRef<FJsonObject> Subject = MakeShared<FJsonObject>();
	Subject->SetObjectField(TEXT("changeRequest"), ChangeRequest);
	return Subject;
}

TSharedRef<FJsonObject> FLoreAttributeMapper::BuildSetRequest(const TSharedRef<FJsonObject>& InSubject, const TArray<FLoreAttribute>& InAttributes)
{
	TArray<TSharedPtr<FJsonValue>> AttributeValues;
	for (const FLoreAttribute& Attribute : InAttributes)
	{
		TArray<TSharedPtr<FJsonValue>> Values;
		for (const FString& Value : Attribute.Values)
		{
			Values.Add(MakeShared<FJsonValueString>(Value));
		}
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("name"), Attribute.Name);
		Object->SetArrayField(TEXT("values"), Values);
		AttributeValues.Add(MakeShared<FJsonValueObject>(Object));
	}
	TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetObjectField(TEXT("subject"), InSubject);
	Request->SetArrayField(TEXT("attributes"), AttributeValues);
	return Request;
}

bool FLoreAttributeMapper::SetSubmitToolAttribute(TArray<FLoreAttribute>& InOutAttributes, bool bInPassed, const FString& InSubmitToolVersion, const FString& InNamePrefix, const TArray<FString>& InExcludedTags)
{
	if (InExcludedTags.ContainsByPredicate([](const FString& InTag) { return MakeName(FString(), InTag).Equals(SubmitToolName, ESearchCase::CaseSensitive); }))
	{
		return false;
	}
	const FString Name = MakeName(InNamePrefix, SubmitToolName);
	InOutAttributes.RemoveAll([&Name](const FLoreAttribute& InAttribute) { return InAttribute.Name.Equals(Name, ESearchCase::CaseSensitive); });
	if (bInPassed)
	{
		// The validation marker matters more than any one tag.
		if (InOutAttributes.Num() >= MaxAttributes)
		{
			InOutAttributes.SetNum(MaxAttributes - 1);
		}
		InOutAttributes.Add({ Name, { SanitizeValue(PassedPrefix + InSubmitToolVersion) } });
	}
	return true;
}

TSharedRef<FJsonObject> FLoreAttributeMapper::BuildRemoveRequest(const TSharedRef<FJsonObject>& InSubject, const TArray<FString>& InNames)
{
	TArray<TSharedPtr<FJsonValue>> Names;
	for (const FString& Name : InNames)
	{
		Names.Add(MakeShared<FJsonValueString>(Name));
	}
	TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetObjectField(TEXT("subject"), InSubject);
	Request->SetArrayField(TEXT("names"), Names);
	return Request;
}

TSharedRef<FJsonObject> FLoreAttributeMapper::BuildListRequest(const TSharedRef<FJsonObject>& InSubject)
{
	TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetObjectField(TEXT("subject"), InSubject);
	return Request;
}

bool FLoreAttributeMapper::ParseAttributes(const TSharedPtr<FJsonObject>& InResponse, TArray<FLoreAttribute>& OutAttributes)
{
	OutAttributes.Reset();
	if (!InResponse.IsValid())
	{
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!InResponse->TryGetArrayField(TEXT("attributes"), Items))
	{
		return true;
	}
	for (const TSharedPtr<FJsonValue>& Item : *Items)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!Item.IsValid() || !Item->TryGetObject(Object))
		{
			return false;
		}
		FLoreAttribute& Attribute = OutAttributes.AddDefaulted_GetRef();
		(*Object)->TryGetStringField(TEXT("name"), Attribute.Name);
		(*Object)->TryGetStringArrayField(TEXT("values"), Attribute.Values);
	}
	return true;
}

bool FLoreAttributeMapper::IsRevisionId(const FString& InValue)
{
	if (InValue.Len() != 64)
	{
		return false;
	}
	bool bAllZero = true;
	for (const TCHAR Char : InValue)
	{
		const bool bHex = (Char >= TEXT('0') && Char <= TEXT('9')) || (Char >= TEXT('a') && Char <= TEXT('f'));
		if (!bHex)
		{
			return false;
		}
		bAllZero &= Char == TEXT('0');
	}
	return !bAllZero;
}

FLoreAttributeService::FLoreAttributeService(const FSubmitToolParameters& InParameters, const FString& InRootDir)
	: FLoreAttributeService(InParameters,
		LoreAttributesPrivate::TransportOverride.IsValid() ? LoreAttributesPrivate::TransportOverride.ToSharedRef() : StaticCastSharedRef<ILoreWebApiTransport>(MakeShared<FLoreWebApiHttpTransport>()),
		LoreAttributesPrivate::TransportOverride.IsValid() ? LoreAttributesPrivate::AccessResolverOverride : FLoreWebApiAccessQuery::MakeResolver(InRootDir, InParameters.LoreParameters.RequestTimeoutSeconds))
{
}

void FLoreAttributeService::SetTransportOverride(TSharedPtr<ILoreWebApiTransport> InTransport, FLoreWebApiAccessResolver InAccessResolver)
{
	LoreAttributesPrivate::TransportOverride = MoveTemp(InTransport);
	LoreAttributesPrivate::AccessResolverOverride = MoveTemp(InAccessResolver);
}

FLoreAttributeService::FLoreAttributeService(const FSubmitToolParameters& InParameters, TSharedRef<ILoreWebApiTransport> InTransport, FLoreWebApiAccessResolver InAccessResolver)
	: Parameters(InParameters)
	, Client(InTransport, InParameters.LoreParameters.WebApiUrl, InParameters.LoreParameters.RequestTimeoutSeconds)
	, AccessResolver(MoveTemp(InAccessResolver))
{
}

FLoreAttributeService::~FLoreAttributeService()
{
	FTSTicker::RemoveTicker(RetryHandle);
}

bool FLoreAttributeService::IsEnabled() const
{
	const FLoreParameters& Lore = Parameters.LoreParameters;
	return Lore.bWriteTagAttributes && Client.IsConfigured() && !Lore.RepositoryId.IsEmpty();
}

void FLoreAttributeService::Write(const FString& InRevision, const FString& InChangeRequestId, const FString& InDescription, bool bInChangeRequestValidated, bool bInChangeRequestMarkerOnly, FOnLoreAttributesWritten InOnComplete)
{
	CancelOperations();
	const uint32 WriteGeneration = ++Generation;
	LastOutcome = FLoreAttributeOutcome();
	Attributes.Reset();
	ChangeRequestAttributes.Reset();
	ChangeRequestRemovals.Reset();

	const FString Revision = InRevision.TrimStartAndEnd().ToLower();
	const FString ChangeRequestId = InChangeRequestId.TrimStartAndEnd();
	if (!IsEnabled() || (Revision.IsEmpty() && ChangeRequestId.IsEmpty()))
	{
		if (InOnComplete)
		{
			InOnComplete(LastOutcome);
		}
		return;
	}

	const FLoreParameters& Lore = Parameters.LoreParameters;
	FLoreAttributeMapping Mapping = FLoreAttributeMapper::BuildAttributes(InDescription, Parameters.AvailableTags, FAppVersion::GetVersion(), Lore.AttributeNamePrefix, Lore.ExcludedAttributeTags);
	for (const FString& Note : Mapping.Notes)
	{
		UE_LOGF(LogSubmitToolDebug, Log, "Lore: tag attributes: %ls", *Note);
	}
	if (!ChangeRequestId.IsEmpty())
	{
		// The description's #submittool line says nothing about the head of the change request.
		TArray<FLoreAttribute> Marked = Mapping.Attributes;
		if (FLoreAttributeMapper::SetSubmitToolAttribute(Marked, bInChangeRequestValidated, FAppVersion::GetVersion(), Lore.AttributeNamePrefix, Lore.ExcludedAttributeTags) && !bInChangeRequestValidated)
		{
			ChangeRequestRemovals.Add(FLoreAttributeMapper::MakeName(Lore.AttributeNamePrefix, FLoreAttributeMapper::SubmitToolName));
		}
		if (!bInChangeRequestMarkerOnly)
		{
			ChangeRequestAttributes = MoveTemp(Marked);
		}
	}
	if (Mapping.Attributes.IsEmpty() && ChangeRequestAttributes.IsEmpty() && ChangeRequestRemovals.IsEmpty())
	{
		UE_LOGF(LogSubmitToolDebug, Log, "Lore: the commit message has no tags to record as attributes.");
		LastOutcome.Alterations = Mapping.Alterations;
		if (InOnComplete)
		{
			InOnComplete(LastOutcome);
		}
		return;
	}

	Attributes = MoveTemp(Mapping.Attributes);
	LastOutcome.bAttempted = true;
	LastOutcome.NumAttributes = FMath::Max(Attributes.Num(), ChangeRequestAttributes.Num());
	LastOutcome.Alterations = Mapping.Alterations;
	LastOutcome.Revision.Id = Attributes.IsEmpty() ? FString() : Revision;
	LastOutcome.ChangeRequest.Id = ChangeRequestAttributes.IsEmpty() && ChangeRequestRemovals.IsEmpty() ? FString() : ChangeRequestId;
	if (!Revision.IsEmpty() && !FLoreAttributeMapper::IsRevisionId(Revision))
	{
		LastOutcome.Revision.Error = FString::Printf(TEXT("'%s' is not a full revision id"), *Revision);
	}
	PendingComplete = MoveTemp(InOnComplete);

	if (!AccessResolver)
	{
		LastOutcome.Revision.Error = LastOutcome.ChangeRequest.Error = TEXT("no access resolver");
		Finish();
		return;
	}
	AccessResolver(TArray<FString>(), [this, Alive = TWeakPtr<bool>(AliveToken), WriteGeneration](const FLoreWebApiAccess& InAccess)
	{
		if (!Alive.IsValid() || WriteGeneration != Generation)
		{
			return;
		}
		if (!InAccess.IsValid())
		{
			for (int32 Subject = 0; Subject < 2; ++Subject)
			{
				FLoreAttributeWrite& Write = GetWrite(Subject);
				if (Write.IsRequested() && Write.Error.IsEmpty())
				{
					Write.Error = InAccess.Error;
				}
			}
			Finish();
			return;
		}
		Client.SetToken(InAccess.Token);
		WriteFrom(0);
	});
}

bool FLoreAttributeService::HasWork(int32 InStep) const
{
	switch (InStep)
	{
	case RevisionSet:         return !LastOutcome.Revision.Id.IsEmpty() && !Attributes.IsEmpty();
	case ChangeRequestSet:    return !LastOutcome.ChangeRequest.Id.IsEmpty() && !ChangeRequestAttributes.IsEmpty();
	case ChangeRequestRemove: return !LastOutcome.ChangeRequest.Id.IsEmpty() && !ChangeRequestRemovals.IsEmpty();
	default:                  return false;
	}
}

void FLoreAttributeService::WriteFrom(int32 InStep)
{
	for (int32 Step = InStep; Step < NumSteps; ++Step)
	{
		// The removal runs after a failed set too: a stale submittool is worse than missing tags.
		if (HasWork(Step) && (Step == ChangeRequestRemove || GetWrite(Step).Error.IsEmpty()))
		{
			Attempt(Step, 1);
			return;
		}
	}
	Finish();
}

void FLoreAttributeService::Attempt(int32 InStep, int32 InAttempt)
{
	const uint32 WriteGeneration = Generation;
	const TSharedRef<FJsonObject> SubjectJson = InStep == RevisionSet
		? FLoreAttributeMapper::MakeRevisionSubject(Parameters.LoreParameters.RepositoryId, LastOutcome.Revision.Id)
		: FLoreAttributeMapper::MakeChangeRequestSubject(LastOutcome.ChangeRequest.Id);
	const TCHAR* Method = InStep == ChangeRequestRemove ? FLoreWebApiClient::RemoveAttributes : FLoreWebApiClient::SetAttributes;
	const TSharedRef<FJsonObject> Request = InStep == ChangeRequestRemove
		? FLoreAttributeMapper::BuildRemoveRequest(SubjectJson, ChangeRequestRemovals)
		: FLoreAttributeMapper::BuildSetRequest(SubjectJson, InStep == RevisionSet ? Attributes : ChangeRequestAttributes);
	// The client is a member, so an answer it delivers means this service is alive.
	Client.Call(Method, Request, [this, WriteGeneration, InStep, InAttempt, Method](const FLoreWebApiResult& InResult)
	{
		if (WriteGeneration != Generation)
		{
			return;
		}
		FLoreAttributeWrite& Write = GetWrite(InStep);
		if (InResult.IsSuccess())
		{
			// The change request counts as written once its last step has run, and its set did not fail.
			Write.bWritten = InStep == RevisionSet || (InStep == ChangeRequestSet ? !HasWork(ChangeRequestRemove) : Write.Error.IsEmpty());
			WriteFrom(InStep + 1);
			return;
		}

		float DelaySeconds = 0.f;
		const ERetry Retry = ClassifyFailure(InResult, DelaySeconds);
		if (Retry != ERetry::None && InAttempt < GetMaxAttempts())
		{
			UE_LOGF(LogSubmitToolDebug, Log, "Lore: tag attributes: attempt %d failed (%ls); retrying in %.1f s.", InAttempt, *Client.DescribeFailure(Method, InResult), DelaySeconds);
			if (Retry == ERetry::Now)
			{
				Attempt(InStep, InAttempt + 1);
				return;
			}
			RetryHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, Alive = TWeakPtr<bool>(AliveToken), WriteGeneration, InStep, InAttempt](float)
			{
				if (Alive.IsValid() && WriteGeneration == Generation)
				{
					RetryHandle.Reset();
					Attempt(InStep, InAttempt + 1);
				}
				return false;
			}), DelaySeconds);
			return;
		}
		Write.bWritten = false;
		const FString Failure = Client.DescribeFailure(Method, InResult);
		Write.Error = Write.Error.IsEmpty() ? Failure : Write.Error + TEXT(" | ") + Failure;
		WriteFrom(InStep + 1);
	});
}

void FLoreAttributeService::Finish()
{
	for (int32 Subject = 0; Subject < 2; ++Subject)
	{
		const FLoreAttributeWrite& Write = GetWrite(Subject);
		if (!Write.IsRequested())
		{
			continue;
		}
		const TCHAR* What = Subject == 0 ? TEXT("revision") : TEXT("change request");
		if (Write.bWritten)
		{
			const bool bRemoved = Subject != 0 && !ChangeRequestRemovals.IsEmpty();
			UE_LOGF(LogSubmitTool, Display, "Lore: recorded %d tag attribute(s) on %ls %ls%ls.", Subject == 0 ? Attributes.Num() : ChangeRequestAttributes.Num(), What, *Write.Id,
				bRemoved ? *FString::Printf(TEXT(", removed %s (its head is not the validated revision)"), *FString::Join(ChangeRequestRemovals, TEXT(", "))) : TEXT(""));
		}
		else
		{
			UE_LOGF(LogSubmitTool, Warning, "Lore: the tags were not recorded as attributes on %ls %ls (the commit message still holds them): %ls", What, *Write.Id, *Write.Error);
		}
	}
	FOnLoreAttributesWritten OnComplete = MoveTemp(PendingComplete);
	PendingComplete = nullptr;
	if (OnComplete)
	{
		OnComplete(LastOutcome);
	}
}

void FLoreAttributeService::CancelOperations()
{
	++Generation;
	Client.CancelAll();
	FTSTicker::RemoveTicker(RetryHandle);
	RetryHandle.Reset();
	if (!PendingComplete)
	{
		return;
	}
	for (int32 Subject = 0; Subject < 2; ++Subject)
	{
		FLoreAttributeWrite& Write = GetWrite(Subject);
		if (Write.IsRequested() && !Write.bWritten && Write.Error.IsEmpty())
		{
			Write.Error = TEXT("cancelled before it completed");
		}
	}
	Finish();
}

FLoreAttributeService::ERetry FLoreAttributeService::ClassifyFailure(const FLoreWebApiResult& InResult, float& OutDelaySeconds)
{
	OutDelaySeconds = 0.f;
	if (!InResult.bConnected || InResult.HasCode(TEXT("unavailable")))
	{
		OutDelaySeconds = DefaultRetryDelaySeconds;
		return ERetry::AfterDelay;
	}
	if (InResult.HasCode(TEXT("resource_exhausted")))
	{
		const float Named = InResult.Error.RetryDelaySeconds > 0.f ? InResult.Error.RetryDelaySeconds : DefaultRetryDelaySeconds;
		OutDelaySeconds = FMath::Clamp(Named, MinRetryDelaySeconds, MaxRetryDelaySeconds);
		return ERetry::AfterDelay;
	}
	if (InResult.HasCode(TEXT("aborted")))
	{
		return ERetry::Now;
	}
	return ERetry::None;
}

double FLoreAttributeService::GetMaxDurationSeconds(float InRequestTimeoutSeconds, int32 InMaxAttempts, int32 InSubjects)
{
	const double PerRequest = InRequestTimeoutSeconds > 0.f ? InRequestTimeoutSeconds : 120.0;
	const int32 Attempts = FMath::Max(1, InMaxAttempts);
	const int32 Subjects = FMath::Max(1, InSubjects);
	return PerRequest * (1 + Attempts * Subjects) + MaxRetryDelaySeconds * (Attempts - 1) * Subjects + 10.0;
}
