// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "CompileProtocol.h"
#include "ASDFiles/SODBFile.h"
#include "Commands/ASDToolCommands.h"   // LogASDTool
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"

namespace ASDTool
{
static constexpr int32 CompileProtocolVersion = 1;

static bool IsCanonicalKey(const FString& Key)
{
	if (Key.IsEmpty() || (Key.Len() & 1) != 0)
	{
		return false;
	}
	for (TCHAR C : Key)
	{
		if (!((C >= TEXT('0') && C <= TEXT('9')) || (C >= TEXT('A') && C <= TEXT('F'))))
		{
			return false;
		}
	}
	return true;
}

static bool ReadEnvelope(const FString& Json, TSharedPtr<FJsonObject>& OutObject, FString& OutError)
{
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), OutObject) || !OutObject.IsValid())
	{
		OutError = TEXT("Invalid compile protocol JSON object");
		return false;
	}
	double Version = 0;
	if (!OutObject->HasTypedField<EJson::Number>(TEXT("schemaVersion"))
		|| !OutObject->TryGetNumberField(TEXT("schemaVersion"), Version) || Version != CompileProtocolVersion)
	{
		OutError = TEXT("Unsupported or missing compile protocol schemaVersion");
		return false;
	}
	return true;
}

static bool ReadIdentity(const FJsonObject& Object, FString& OutRequestId, FString& OutBatchId, FString& OutError)
{
	if (!Object.HasTypedField<EJson::String>(TEXT("requestId"))
		|| !Object.TryGetStringField(TEXT("requestId"), OutRequestId) || OutRequestId.IsEmpty()
		|| !Object.HasTypedField<EJson::String>(TEXT("batchId"))
		|| !Object.TryGetStringField(TEXT("batchId"), OutBatchId) || OutBatchId.IsEmpty())
	{
		OutError = TEXT("Compile protocol requires nonempty requestId and batchId");
		return false;
	}
	return true;
}

static bool ReadCount(const FJsonObject& Object, const TCHAR* Name, int32& OutValue)
{
	double Value = 0;
	if (!Object.HasTypedField<EJson::Number>(Name)
		|| !Object.TryGetNumberField(Name, Value) || !FMath::IsFinite(Value)
		|| Value < 0 || Value > MAX_int32 || Value != static_cast<double>(static_cast<int32>(Value)))
	{
		return false;
	}
	OutValue = static_cast<int32>(Value);
	return true;
}

static TSharedRef<FJsonObject> MakeEnvelope(const FString& RequestId, const FString& BatchId)
{
	TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
	Object->SetNumberField(TEXT("schemaVersion"), CompileProtocolVersion);
	Object->SetStringField(TEXT("requestId"), RequestId);
	Object->SetStringField(TEXT("batchId"), BatchId);
	return Object;
}

static bool ValidateAccounting(const FCompileReport& Report, FString& OutError)
{
	if (Report.NumRequested < 0 || Report.NumSucceeded < 0 || Report.NumFailed < 0 || Report.NumSkippedUnsupported < 0)
	{
		OutError = TEXT("Negative compile report count");
		return false;
	}
	const int64 Processed = static_cast<int64>(Report.NumSucceeded) + Report.NumFailed + Report.NumSkippedUnsupported;
	if (Processed > Report.NumRequested || (!Report.bFatal && Processed != Report.NumRequested))
	{
		OutError = TEXT("Compile report accounting does not match requested work");
		return false;
	}
	TSet<FString> Seen;
	int32 Failed = 0;
	int32 Unsupported = 0;
	for (const FCompileOutcomeRecord& Record : Report.Outcomes)
	{
		if (!IsCanonicalKey(Record.GroupKey) || Seen.Contains(Record.GroupKey) || Record.Outcome == ECompileOutcome::Succeeded)
		{
			OutError = TEXT("Invalid or duplicate compile outcome GroupKey");
			return false;
		}
		Seen.Add(Record.GroupKey);
		if (Record.Outcome == ECompileOutcome::SkippedUnsupported)
		{
			++Unsupported;
		}
		else
		{
			++Failed;
		}
	}
	if (Failed != Report.NumFailed || Unsupported != Report.NumSkippedUnsupported)
	{
		OutError = TEXT("Compile report outcome counts do not match records");
		return false;
	}
	if (Report.bFatal && (Report.FatalStage.IsEmpty() || Report.Error.IsEmpty()))
	{
		OutError = TEXT("Fatal compile report requires stage and error");
		return false;
	}
	return true;
}
FString GroupKeyToString(TConstArrayView<uint8> Key)
{
	static constexpr TCHAR Hex[] = TEXT("0123456789ABCDEF");
	FString Result;
	Result.Reserve(Key.Num() * 2);
	for (uint8 Byte : Key)
	{
		Result.AppendChar(Hex[Byte >> 4]);
		Result.AppendChar(Hex[Byte & 15]);
	}
	return Result;
}

bool SerializeCompileRequest(const FCompileRequest& Request, TArray<uint8>& OutUtf8, FString& OutError)
{
	OutUtf8.Reset();
	TSharedRef<FJsonObject> Object = MakeEnvelope(Request.RequestId, Request.BatchId);
	TArray<TSharedPtr<FJsonValue>> Keys;
	TSet<FString> Seen;
	if (Request.RequestId.IsEmpty() || Request.BatchId.IsEmpty())
	{
		OutError = TEXT("Missing compile request identity");
		return false;
	}
	for (const FString& Key : Request.GroupKeys)
	{
		if (!IsCanonicalKey(Key) || Seen.Contains(Key))
		{
			OutError = TEXT("Invalid or duplicate compile request GroupKey");
			return false;
		}
		Seen.Add(Key);
		Keys.Add(MakeShared<FJsonValueString>(Key));
	}
	Object->SetArrayField(TEXT("groupKeys"), MoveTemp(Keys));
	FString Json;
	if (!FJsonSerializer::Serialize(Object, TJsonWriterFactory<>::Create(&Json)))
	{
		OutError = TEXT("Could not serialize compile request");
		return false;
	}
	FTCHARToUTF8 Utf8(*Json);
	OutUtf8.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	return true;
}

bool ParseCompileRequest(const FString& Json, FCompileRequest& OutRequest, FString& OutError)
{
	OutRequest = {};
	TSharedPtr<FJsonObject> Object;
	if (!ReadEnvelope(Json, Object, OutError) || !ReadIdentity(*Object, OutRequest.RequestId, OutRequest.BatchId, OutError))
	{
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Keys = nullptr;
	if (!Object->TryGetArrayField(TEXT("groupKeys"), Keys))
	{
		OutError = TEXT("Compile selection requires groupKeys array (empty means no work)");
		return false;
	}
	TSet<FString> Seen;
	for (const TSharedPtr<FJsonValue>& Value : *Keys)
	{
		FString Key;
		if (!Value.IsValid() || Value->Type != EJson::String
			|| !Value->TryGetString(Key) || !IsCanonicalKey(Key) || Seen.Contains(Key))
		{
			OutError = TEXT("Invalid or duplicate compile selection GroupKey");
			return false;
		}
		Seen.Add(Key);
		OutRequest.GroupKeys.Add(MoveTemp(Key));
	}
	return true;
}

bool ResolveCompileSelection(const TArray<FSODBEntry>& Entries, const FCompileRequest* Request,
	TArray<int32>& OutIndices, FString& OutError)
{
	OutIndices.Reset();
	TMap<FString, int32> KeyToIndex;
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		const FString Key = GroupKeyToString(Entries[Index].Key);
		if (!IsCanonicalKey(Key) || KeyToIndex.Contains(Key))
		{
			OutError = TEXT("SODB contains missing or duplicate GroupKey identities");
			return false;
		}
		KeyToIndex.Add(Key, Index);
		if (!Request)
		{
			OutIndices.Add(Index);
		}
	}
	if (Request)
	{
		TSet<FString> Seen;
		for (const FString& Key : Request->GroupKeys)
		{
			const int32* Index = KeyToIndex.Find(Key);
			if (!Index || Seen.Contains(Key))
			{
				OutError = TEXT("Compile selection contains duplicate or absent SODB GroupKey");
				OutIndices.Reset();
				return false;
			}
			Seen.Add(Key);
			OutIndices.Add(*Index);
		}
	}
	return true;
}

void FCompileReport::AddOutcome(TConstArrayView<uint8> Key, int32 Hr, ECompileOutcome Outcome)
{
	if (Outcome == ECompileOutcome::Succeeded)
	{
		++NumSucceeded;
		return;
	}
	if (Outcome == ECompileOutcome::SkippedUnsupported)
	{
		++NumSkippedUnsupported;
	}
	else
	{
		++NumFailed;
	}
	Outcomes.Add({GroupKeyToString(Key), Hr, Outcome});
}

void FCompileReport::AddMissingObjectCode(TConstArrayView<FString> MissingKeys, const TCHAR* BackendLabel,
	const FString& AdapterFamily, uint64 ABI)
{
	if (MissingKeys.IsEmpty())
	{
		return;
	}

	constexpr int32 NoObjectCodeHResult = static_cast<int32>(HRESULT_FROM_WIN32(ERROR_NO_DATA));
	for (const FString& Key : MissingKeys)
	{
		Outcomes.Add({Key, NoObjectCodeHResult, ECompileOutcome::CompilerFailure});
	}
	NumFailed += MissingKeys.Num();

	constexpr int32 MaxLoggedKeys = 16;
	UE_LOGF(LogASDTool, Warning, "  [Compile:%ls] %d key(s) reported as compiled have no object code [%ls, ABI %llu]; recorded as compiler failures (hr=0x%08X) and omitted from the PSDB.",
		BackendLabel, MissingKeys.Num(), *AdapterFamily, (unsigned long long)ABI, (uint32)NoObjectCodeHResult);
	for (int32 KeyIndex = 0; KeyIndex < FMath::Min(MissingKeys.Num(), MaxLoggedKeys); ++KeyIndex)
	{
		UE_LOGF(LogASDTool, Warning, "    no object code: %ls", *MissingKeys[KeyIndex]);
	}
	if (MissingKeys.Num() > MaxLoggedKeys)
	{
		UE_LOGF(LogASDTool, Warning, "    ... and %d more", MissingKeys.Num() - MaxLoggedKeys);
	}
}

bool WriteCompileReport(const FString& Path, const FCompileReport& Report)
{
	TSharedRef<FJsonObject> Object = MakeEnvelope(Report.RequestId, Report.BatchId);
	Object->SetNumberField(TEXT("requested"), Report.NumRequested);
	Object->SetNumberField(TEXT("succeeded"), Report.NumSucceeded);
	Object->SetNumberField(TEXT("failed"), Report.NumFailed);
	Object->SetNumberField(TEXT("unsupported"), Report.NumSkippedUnsupported);
	Object->SetBoolField(TEXT("fatal"), Report.bFatal);
	Object->SetStringField(TEXT("fatalStage"), Report.FatalStage);
	Object->SetStringField(TEXT("error"), Report.Error);
	TArray<TSharedPtr<FJsonValue>> Outcomes;
	for (const FCompileOutcomeRecord& Record : Report.Outcomes)
	{
		TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("groupKey"), Record.GroupKey);
		Item->SetNumberField(TEXT("hresult"), Record.HResult);
		Item->SetStringField(TEXT("outcome"), CompileOutcomeToString(Record.Outcome));
		Outcomes.Add(MakeShared<FJsonValueObject>(Item));
	}
	Object->SetArrayField(TEXT("outcomes"), MoveTemp(Outcomes));
	FString Json;
	return FJsonSerializer::Serialize(Object, TJsonWriterFactory<>::Create(&Json))
		&& FFileHelper::SaveStringToFile(Json, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

static bool ParseCompileReportJson(const FString& Json, FCompileReport& OutReport, FString& OutError)
{
	OutReport = {};
	TSharedPtr<FJsonObject> Object;
	if (!ReadEnvelope(Json, Object, OutError) || !ReadIdentity(*Object, OutReport.RequestId, OutReport.BatchId, OutError))
	{
		return false;
	}
	if (!ReadCount(*Object, TEXT("requested"), OutReport.NumRequested)
		|| !ReadCount(*Object, TEXT("succeeded"), OutReport.NumSucceeded)
		|| !ReadCount(*Object, TEXT("failed"), OutReport.NumFailed)
		|| !ReadCount(*Object, TEXT("unsupported"), OutReport.NumSkippedUnsupported)
		|| !Object->HasTypedField<EJson::Boolean>(TEXT("fatal"))
		|| !Object->TryGetBoolField(TEXT("fatal"), OutReport.bFatal)
		|| !Object->HasTypedField<EJson::String>(TEXT("fatalStage"))
		|| !Object->TryGetStringField(TEXT("fatalStage"), OutReport.FatalStage)
		|| !Object->HasTypedField<EJson::String>(TEXT("error"))
		|| !Object->TryGetStringField(TEXT("error"), OutReport.Error))
	{
		OutError = TEXT("Invalid compile report status fields");
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Outcomes = nullptr;
	if (!Object->TryGetArrayField(TEXT("outcomes"), Outcomes))
	{
		OutError = TEXT("Compile report requires outcomes array");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Outcomes)
	{
		const TSharedPtr<FJsonObject>* Item = nullptr;
		FCompileOutcomeRecord Record;
		FString Outcome;
		double Hr = 0;
		if (!Value.IsValid() || !Value->TryGetObject(Item) || !Item->IsValid()
			|| !(*Item)->HasTypedField<EJson::String>(TEXT("groupKey"))
			|| !(*Item)->TryGetStringField(TEXT("groupKey"), Record.GroupKey)
			|| !(*Item)->HasTypedField<EJson::String>(TEXT("outcome"))
			|| !(*Item)->TryGetStringField(TEXT("outcome"), Outcome)
			|| !(*Item)->HasTypedField<EJson::Number>(TEXT("hresult"))
			|| !(*Item)->TryGetNumberField(TEXT("hresult"), Hr)
			|| !FMath::IsFinite(Hr) || Hr < MIN_int32 || Hr > MAX_int32
			|| Hr != static_cast<double>(static_cast<int32>(Hr))
			|| (Outcome != TEXT("unsupported") && Outcome != TEXT("malformed") && Outcome != TEXT("compiler_failure")))
		{
			OutError = TEXT("Invalid compile outcome record");
			return false;
		}
		Record.HResult = static_cast<int32>(Hr);
		if (!TryParseCompileOutcome(Outcome, Record.Outcome))
		{
			OutError = FString::Printf(TEXT("Unknown compile outcome token '%s'"), *Outcome);
			return false;
		}
		OutReport.Outcomes.Add(MoveTemp(Record));
	}
	return ValidateAccounting(OutReport, OutError);
}

bool ParseCompileReport(TConstArrayView<uint8> Utf8, FCompileReport& OutReport, FString& OutError)
{
	FUTF8ToTCHAR Converter(reinterpret_cast<const ANSICHAR*>(Utf8.GetData()), Utf8.Num());
	return ParseCompileReportJson(FString::ConstructFromPtrSize(Converter.Get(), Converter.Length()), OutReport, OutError);
}

bool ReadCompileReport(const FString& Path, FCompileReport& OutReport, FString& OutError)
{
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *Path))
	{
		OutReport = {};
		OutError = FString::Printf(TEXT("Required compile report is missing: %s"), *Path);
		return false;
	}
	return ParseCompileReportJson(Json, OutReport, OutError);
}

bool ValidateCompileReportData(const FCompileReport& Report, const FString& ExpectedRequestId,
	const FString& ExpectedBatchId, TConstArrayView<FString> ExpectedKeys, FString& OutError)
{
	if (Report.RequestId != ExpectedRequestId || Report.BatchId != ExpectedBatchId
		|| Report.NumRequested != ExpectedKeys.Num())
	{
		OutError = TEXT("Compile report identity or requested count mismatch");
		return false;
	}
	if (!ValidateAccounting(Report, OutError))
	{
		return false;
	}
	TSet<FString> Membership;
	for (const FString& Key : ExpectedKeys)
	{
		if (!IsCanonicalKey(Key) || Membership.Contains(Key))
		{
			OutError = TEXT("Invalid or duplicate expected GroupKey");
			return false;
		}
		Membership.Add(Key);
	}
	for (const FCompileOutcomeRecord& Record : Report.Outcomes)
	{
		if (!Membership.Contains(Record.GroupKey))
		{
			OutError = TEXT("Compile outcome GroupKey is not a member of the request");
			return false;
		}
	}
	return true;
}

bool ValidateCompileReport(const FCompileReport& Report, const FString& ExpectedRequestId,
	const FString& ExpectedBatchId, TConstArrayView<FString> ExpectedKeys, FString& OutError)
{
	if (!ValidateCompileReportData(Report, ExpectedRequestId, ExpectedBatchId, ExpectedKeys, OutError))
	{
		return false;
	}
	if (Report.bFatal)
	{
		OutError = Report.FatalStage + TEXT(": ") + Report.Error;
		return false;
	}
	return true;
}
} // namespace ASDTool
