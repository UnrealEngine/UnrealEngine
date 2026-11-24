// Copyright Epic Games, Inc. All Rights Reserved.

// Contract tests: LoreCore events and Lore Web API answers recorded from a real workspace are replayed
// through the code that maps them, so a change of the Lore SDK or of the web API that breaks the
// mapping fails here without a workspace or a network.
//
// The fixtures in LoreContractFixtures.h are written by the hidden "[.LoreContractRecord]" case of
// this file, run against a Lore workspace. It only runs read-only queries (status, revision info,
// branch info, branch metadata get, change request list and get). See the LoreE2E notes (CI.md) for the steps.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "LoreContractFixtures.h"
#include "Algo/Count.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HttpManager.h"
#include "HttpModule.h"
#include "Lore/CrowdReviewService.h"
#include "Lore/LoreChangelistService.h"
#include "Lore/LoreOfficialBranch.h"
#include "Lore/LoreRuntime.h"
#include "Lore/LoreWebApi.h"
#include "Lore/SubmitToolLore.h"
#include "LoreCoreAPI.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Parameters/SubmitToolParameters.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace LoreContractTestHelpers
{
	const TCHAR* const TagStatusRevision = TEXT("repository_status_revision");
	const TCHAR* const TagStatusFile = TEXT("repository_status_file");
	const TCHAR* const TagRevisionInfo = TEXT("revision_info");
	const TCHAR* const TagRevisionInfoDelta = TEXT("revision_info_delta");
	const TCHAR* const TagMetadata = TEXT("metadata");
	const TCHAR* const TagBranchInfo = TEXT("branch_info");
	const TCHAR* const TagError = TEXT("error");

	TSharedPtr<FJsonObject> ParseObject(const FString& InText)
	{
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(InText);
		return FJsonSerializer::Deserialize(Reader, Object) ? Object : nullptr;
	}

	FString WriteCondensed(const TSharedRef<FJsonObject>& InObject)
	{
		FString Text;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
		FJsonSerializer::Serialize(InObject, Writer);
		return Text;
	}

	// One recorded LoreCore call rebuilt as raw events. The events borrow strings this object owns, as
	// LoreCore events borrow the library's memory for the duration of a callback.
	class FReplayCall
	{
	public:
		explicit FReplayCall(const TSharedPtr<FJsonObject>& InCall)
		{
			if (!InCall.IsValid())
			{
				Problems.Add(TEXT("call is not a JSON object"));
				return;
			}
			InCall->TryGetStringField(TEXT("key"), Key);
			double Status = 0.0;
			if (!InCall->TryGetNumberField(TEXT("status"), Status) || !InCall->TryGetBoolField(TEXT("success"), bSucceeded))
			{
				Problems.Add(TEXT("call without status or success"));
			}
			StatusCode = static_cast<int32>(Status);
			InCall->TryGetStringArrayField(TEXT("errors"), Errors);

			const TArray<TSharedPtr<FJsonValue>>* RecordedEvents = nullptr;
			if (!InCall->TryGetArrayField(TEXT("events"), RecordedEvents))
			{
				Problems.Add(TEXT("call without events"));
				return;
			}
			for (const TSharedPtr<FJsonValue>& Value : *RecordedEvents)
			{
				AddEvent(Value.IsValid() ? Value->AsObject() : nullptr);
			}
		}

		void Replay(TFunctionRef<void(FLoreEventView)> InHandler) const
		{
			for (const lore_event_t& Event : Events)
			{
				InHandler(FLoreEventView(Event));
			}
		}

		int32 CountEvents(lore_event_tag_t InTag) const
		{
			return Algo::CountIf(Events, [InTag](const lore_event_t& Event) { return Event.tag == InTag; });
		}

		FString Key;
		int32 StatusCode = 0;
		bool bSucceeded = false;
		TArray<FString> Errors;
		// Fields the recording lacks or cannot be read: the payload no longer has the recorded shape.
		TArray<FString> Problems;

	private:
		void AddEvent(const TSharedPtr<FJsonObject>& InEvent)
		{
			if (!InEvent.IsValid())
			{
				Problems.Add(TEXT("event is not a JSON object"));
				return;
			}
			const FString Tag = InEvent->GetStringField(TEXT("tag"));
			lore_event_t& Event = Events.AddZeroed_GetRef();
			Current = InEvent;
			if (Tag == TagStatusRevision)
			{
				Event.tag = LORE_EVENT_REPOSITORY_STATUS_REVISION;
				lore_repository_status_revision_event_data_t& Data = Event.repository_status_revision;
				Bytes(TEXT("repository"), Data.repository.data);
				Bytes(TEXT("branch"), Data.branch.data);
				Data.branch_name = String(TEXT("branch_name"));
				Bytes(TEXT("revision"), Data.revision.data);
				Data.revision_number = Number(TEXT("revision_number"));
				Bytes(TEXT("revision_staged"), Data.revision_staged.data);
				Bytes(TEXT("revision_merged"), Data.revision_merged.data);
				Bytes(TEXT("revision_merged_parent_branch"), Data.revision_merged_parent_branch.data);
				Bytes(TEXT("revision_local"), Data.revision_local.data);
				Data.revision_local_number = Number(TEXT("revision_local_number"));
				Bytes(TEXT("revision_remote"), Data.revision_remote.data);
				Data.revision_remote_number = Number(TEXT("revision_remote_number"));
				Data.is_local_ahead = Flag(TEXT("is_local_ahead"));
				Data.is_remote_ahead = Flag(TEXT("is_remote_ahead"));
				Data.remote_available = Flag(TEXT("remote_available"));
				Data.remote_authorized = Flag(TEXT("remote_authorized"));
				Data.remote_branch_exist = Flag(TEXT("remote_branch_exist"));
			}
			else if (Tag == TagStatusFile)
			{
				Event.tag = LORE_EVENT_REPOSITORY_STATUS_FILE;
				lore_repository_status_file_event_data_t& Data = Event.repository_status_file;
				Data.path = String(TEXT("path"));
				Data.size = Number(TEXT("size"));
				Data.action = static_cast<lore_file_action_t>(Number(TEXT("action")));
				Data.type = static_cast<lore_node_type_t>(Number(TEXT("type")));
				Data.flag_staged = Flag(TEXT("flag_staged"));
				Data.flag_merged = Flag(TEXT("flag_merged"));
				Data.flag_conflict = Flag(TEXT("flag_conflict"));
				Data.flag_conflict_unresolved = Flag(TEXT("flag_conflict_unresolved"));
				Data.flag_conflict_automerged = Flag(TEXT("flag_conflict_automerged"));
				Data.flag_conflict_mine = Flag(TEXT("flag_conflict_mine"));
				Data.flag_conflict_theirs = Flag(TEXT("flag_conflict_theirs"));
				Data.flag_dirty = Flag(TEXT("flag_dirty"));
				Data.from_path = String(TEXT("from_path"));
			}
			else if (Tag == TagRevisionInfo)
			{
				Event.tag = LORE_EVENT_REVISION_INFO;
				lore_revision_info_event_data_t& Data = Event.revision_info;
				Bytes(TEXT("repository"), Data.repository.data);
				Bytes(TEXT("revision"), Data.revision.data);
				Data.revision_number = Number(TEXT("revision_number"));
				Bytes(TEXT("parent_first"), Data.parent[0].data);
				Bytes(TEXT("parent_other"), Data.parent[1].data);
			}
			else if (Tag == TagRevisionInfoDelta)
			{
				Event.tag = LORE_EVENT_REVISION_INFO_DELTA;
				lore_revision_info_delta_event_data_t& Data = Event.revision_info_delta;
				Data.path = String(TEXT("path"));
				Data.size = Number(TEXT("size"));
				Data.action = static_cast<lore_file_action_t>(Number(TEXT("action")));
				Data.flag_modify = Flag(TEXT("flag_modify"));
				Data.flag_merged = Flag(TEXT("flag_merged"));
				Data.flag_file = Flag(TEXT("flag_file"));
				Data.from_path = String(TEXT("from_path"));
			}
			else if (Tag == TagMetadata)
			{
				Event.tag = LORE_EVENT_METADATA;
				lore_metadata_event_data_t& Data = Event.metadata;
				Data.key = String(TEXT("key"));
				Data.value.tag = static_cast<lore_metadata_tag_t>(Number(TEXT("value_type")));
				if (Data.value.tag == LORE_METADATA_TYPE_STRING)
				{
					Data.value.string = String(TEXT("value"));
				}
				else
				{
					Data.value.numeric = Number(TEXT("value_numeric"));
				}
			}
			else if (Tag == TagBranchInfo)
			{
				Event.tag = LORE_EVENT_BRANCH_INFO;
				lore_branch_info_event_data_t& Data = Event.branch_info;
				Bytes(TEXT("id"), Data.id.data);
				Data.name = String(TEXT("name"));
				Data.category = String(TEXT("category"));
				Bytes(TEXT("latest"), Data.latest.data);
				Bytes(TEXT("latest_remote"), Data.latest_remote.data);
				Bytes(TEXT("parent"), Data.parent.data);
				Bytes(TEXT("branch_point"), Data.branch_point.data);
				Data.creator = String(TEXT("creator"));
				Data.created = Number(TEXT("created"));
				Data.archived = Flag(TEXT("archived"));
			}
			else if (Tag == TagError)
			{
				Event.tag = LORE_EVENT_ERROR;
				Event.error.error_type = static_cast<uint32_t>(Number(TEXT("error_type")));
				Event.error.error_inner = String(TEXT("error_inner"));
			}
			else
			{
				Problems.Add(FString::Printf(TEXT("unknown event tag '%s'"), *Tag));
				Events.Pop();
			}
		}

		lore_string_t String(const TCHAR* InField)
		{
			FString Value;
			if (!Current->TryGetStringField(InField, Value))
			{
				Problems.Add(FString::Printf(TEXT("missing string field '%s'"), InField));
			}
			if (Value.IsEmpty())
			{
				return lore_string_t{ nullptr, 0 };
			}
			const FTCHARToUTF8& Utf8 = *Strings.Add_GetRef(MakeUnique<FTCHARToUTF8>(*Value));
			return lore_string_t{ reinterpret_cast<const char*>(Utf8.Get()), static_cast<uintptr_t>(Utf8.Length()) };
		}

		uint64 Number(const TCHAR* InField)
		{
			// Numbers are recorded as text: JSON numbers lose precision above 2^53.
			FString Value;
			uint64 Parsed = 0;
			if (!Current->TryGetStringField(InField, Value) || !LexTryParseString(Parsed, *Value))
			{
				Problems.Add(FString::Printf(TEXT("missing numeric field '%s'"), InField));
			}
			return Parsed;
		}

		uint8 Flag(const TCHAR* InField)
		{
			bool bValue = false;
			if (!Current->TryGetBoolField(InField, bValue))
			{
				Problems.Add(FString::Printf(TEXT("missing flag '%s'"), InField));
			}
			return bValue ? 1 : 0;
		}

		template<SIZE_T NumBytes>
		void Bytes(const TCHAR* InField, uint8 (&OutBytes)[NumBytes])
		{
			FString Hex;
			if (!Current->TryGetStringField(InField, Hex) || Hex.Len() != static_cast<int32>(NumBytes * 2) || HexToBytes(Hex, OutBytes) != static_cast<int32>(NumBytes))
			{
				Problems.Add(FString::Printf(TEXT("field '%s' is not %d bytes of hex"), InField, static_cast<int32>(NumBytes)));
			}
		}

		TArray<lore_event_t> Events;
		TArray<TUniquePtr<FTCHARToUTF8>> Strings;
		TSharedPtr<FJsonObject> Current;
	};

	// A fixture: an object with a "calls" array, plus whatever the recorder noted about the recording.
	struct FFixture
	{
		explicit FFixture(const TCHAR* InText)
			: Root(ParseObject(InText))
		{
			const TArray<TSharedPtr<FJsonValue>>* RecordedCalls = nullptr;
			if (Root.IsValid() && Root->TryGetArrayField(TEXT("calls"), RecordedCalls))
			{
				for (const TSharedPtr<FJsonValue>& Call : *RecordedCalls)
				{
					Calls.Add(MakeUnique<FReplayCall>(Call.IsValid() ? Call->AsObject() : nullptr));
				}
			}
		}

		const FReplayCall* Find(const FString& InKey) const
		{
			const TUniquePtr<FReplayCall>* Found = Calls.FindByPredicate([&InKey](const TUniquePtr<FReplayCall>& Call) { return Call->Key == InKey; });
			return Found != nullptr ? Found->Get() : nullptr;
		}

		FString Note(const TCHAR* InField) const
		{
			FString Value;
			if (Root.IsValid())
			{
				Root->TryGetStringField(InField, Value);
			}
			return Value;
		}

		FString AllProblems() const
		{
			TArray<FString> Problems;
			if (!Root.IsValid())
			{
				Problems.Add(TEXT("fixture is not JSON"));
			}
			for (const TUniquePtr<FReplayCall>& Call : Calls)
			{
				for (const FString& Problem : Call->Problems)
				{
					Problems.Add(FString::Printf(TEXT("%s: %s"), *Call->Key, *Problem));
				}
			}
			return FString::Join(Problems, TEXT("; "));
		}

		TSharedPtr<FJsonObject> Root;
		TArray<TUniquePtr<FReplayCall>> Calls;
	};

	FLoreParameters MakeParameters()
	{
		FLoreParameters Parameters;
		Parameters.OfficialBranchPatterns = { TEXT("main") };
		return Parameters;
	}

	const FString ReplayRoot = TEXT("/contract/root");

	// ---------------------------------------------------------------------------------------------
	// Recording

	FString GetEnvOr(const TCHAR* InName, const TCHAR* InDefault)
	{
		const FString Value = FPlatformMisc::GetEnvironmentVariable(InName);
		return Value.IsEmpty() ? FString(InDefault) : Value;
	}

	struct FRecorder
	{
		FString RootDir;
		TArray<TPair<FString, FString>> Scrubs;

		FString Scrub(const FString& InValue) const
		{
			FString Value = InValue;
			for (const TPair<FString, FString>& Scrubbed : Scrubs)
			{
				Value.ReplaceInline(*Scrubbed.Key, *Scrubbed.Value, ESearchCase::CaseSensitive);
			}
			return Value;
		}

		void SetString(FJsonObject& InObject, const TCHAR* InField, const FLoreStringView InValue) const
		{
			InObject.SetStringField(InField, Scrub(InValue.ToString()));
		}

		// Lore appends "  at <source path>" lines to an error; they name the library's build machine.
		static FString DropTraceLines(const FString& InError)
		{
			TArray<FString> Lines;
			InError.ParseIntoArray(Lines, TEXT("\n"), false);
			Lines.RemoveAll([](const FString& Line) { return Line.TrimStart().StartsWith(TEXT("at ")); });
			return FString::Join(Lines, TEXT("\n"));
		}

		static void SetNumber(FJsonObject& InObject, const TCHAR* InField, uint64 InValue)
		{
			InObject.SetStringField(InField, LexToString(InValue));
		}

		template<typename IdType>
		static void SetId(FJsonObject& InObject, const TCHAR* InField, const IdType& InId)
		{
			InObject.SetStringField(InField, InId.ToString());
		}

		TSharedPtr<FJsonObject> RecordEvent(FLoreEventView InEvent) const
		{
			TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
			if (FLoreRepositoryStatusRevisionEventDataView Revision = InEvent.AsRepositoryStatusRevision())
			{
				Out->SetStringField(TEXT("tag"), TagStatusRevision);
				SetId(*Out, TEXT("repository"), Revision.GetRepository());
				SetId(*Out, TEXT("branch"), Revision.GetBranch());
				SetString(*Out, TEXT("branch_name"), Revision.GetBranchName());
				SetId(*Out, TEXT("revision"), Revision.GetRevision());
				SetNumber(*Out, TEXT("revision_number"), Revision.GetRevisionNumber());
				SetId(*Out, TEXT("revision_staged"), Revision.GetRevisionStaged());
				SetId(*Out, TEXT("revision_merged"), Revision.GetRevisionMerged());
				SetId(*Out, TEXT("revision_merged_parent_branch"), Revision.GetRevisionMergedParentBranch());
				SetId(*Out, TEXT("revision_local"), Revision.GetRevisionLocal());
				SetNumber(*Out, TEXT("revision_local_number"), Revision.GetRevisionLocalNumber());
				SetId(*Out, TEXT("revision_remote"), Revision.GetRevisionRemote());
				SetNumber(*Out, TEXT("revision_remote_number"), Revision.GetRevisionRemoteNumber());
				Out->SetBoolField(TEXT("is_local_ahead"), Revision.IsLocalAhead());
				Out->SetBoolField(TEXT("is_remote_ahead"), Revision.IsRemoteAhead());
				Out->SetBoolField(TEXT("remote_available"), Revision.IsRemoteAvailable());
				Out->SetBoolField(TEXT("remote_authorized"), Revision.IsRemoteAuthorized());
				Out->SetBoolField(TEXT("remote_branch_exist"), Revision.IsRemoteBranchExist());
			}
			else if (FLoreRepositoryStatusFileEventDataView File = InEvent.AsRepositoryStatusFile())
			{
				Out->SetStringField(TEXT("tag"), TagStatusFile);
				SetString(*Out, TEXT("path"), File.GetPath());
				SetNumber(*Out, TEXT("size"), File.GetSize());
				SetNumber(*Out, TEXT("action"), static_cast<uint64>(File.GetAction()));
				SetNumber(*Out, TEXT("type"), static_cast<uint64>(File.GetType()));
				Out->SetBoolField(TEXT("flag_staged"), File.IsStaged());
				Out->SetBoolField(TEXT("flag_merged"), File.IsMerged());
				Out->SetBoolField(TEXT("flag_conflict"), File.IsConflict());
				Out->SetBoolField(TEXT("flag_conflict_unresolved"), File.IsConflictUnresolved());
				Out->SetBoolField(TEXT("flag_conflict_automerged"), File.IsConflictAutomerged());
				Out->SetBoolField(TEXT("flag_conflict_mine"), File.IsConflictMine());
				Out->SetBoolField(TEXT("flag_conflict_theirs"), File.IsConflictTheirs());
				Out->SetBoolField(TEXT("flag_dirty"), File.IsDirty());
				SetString(*Out, TEXT("from_path"), File.GetFromPath());
			}
			else if (FLoreRevisionInfoEventDataView Info = InEvent.AsRevisionInfo())
			{
				Out->SetStringField(TEXT("tag"), TagRevisionInfo);
				SetId(*Out, TEXT("repository"), Info.GetRepository());
				SetId(*Out, TEXT("revision"), Info.GetRevision());
				SetNumber(*Out, TEXT("revision_number"), Info.GetRevisionNumber());
				SetId(*Out, TEXT("parent_first"), Info.GetParentFirst());
				SetId(*Out, TEXT("parent_other"), Info.GetParentOther());
			}
			else if (FLoreRevisionInfoDeltaEventDataView Delta = InEvent.AsRevisionInfoDelta())
			{
				Out->SetStringField(TEXT("tag"), TagRevisionInfoDelta);
				SetString(*Out, TEXT("path"), Delta.GetPath());
				SetNumber(*Out, TEXT("size"), Delta.GetSize());
				SetNumber(*Out, TEXT("action"), static_cast<uint64>(Delta.GetAction()));
				Out->SetBoolField(TEXT("flag_modify"), Delta.IsModified());
				Out->SetBoolField(TEXT("flag_merged"), Delta.IsMerged());
				Out->SetBoolField(TEXT("flag_file"), Delta.IsFile());
				SetString(*Out, TEXT("from_path"), Delta.GetFromPath());
			}
			else if (FLoreMetadataEventDataView Metadata = InEvent.AsMetadata())
			{
				Out->SetStringField(TEXT("tag"), TagMetadata);
				SetString(*Out, TEXT("key"), Metadata.GetKey());
				const FLoreMetadataView Value = Metadata.GetValue();
				SetNumber(*Out, TEXT("value_type"), static_cast<uint64>(Value.GetType()));
				if (Value.GetType() == LORE_METADATA_TYPE_STRING)
				{
					SetString(*Out, TEXT("value"), Value.GetString());
				}
				else
				{
					SetNumber(*Out, TEXT("value_numeric"), Value.GetNumeric());
				}
			}
			else if (FLoreBranchInfoEventDataView Branch = InEvent.AsBranchInfo())
			{
				Out->SetStringField(TEXT("tag"), TagBranchInfo);
				SetId(*Out, TEXT("id"), Branch.GetId());
				SetString(*Out, TEXT("name"), Branch.GetName());
				SetString(*Out, TEXT("category"), Branch.GetCategory());
				SetId(*Out, TEXT("latest"), Branch.GetLatest());
				SetId(*Out, TEXT("latest_remote"), Branch.GetLatestRemote());
				SetId(*Out, TEXT("parent"), Branch.GetParent());
				SetId(*Out, TEXT("branch_point"), Branch.GetBranchPoint());
				// The creator is a user name: kept only as its shape.
				Out->SetStringField(TEXT("creator"), Branch.GetCreator().IsEmpty() ? FString() : FString(TEXT("recorded-user")));
				SetNumber(*Out, TEXT("created"), Branch.GetCreated());
				Out->SetBoolField(TEXT("archived"), Branch.IsArchived());
			}
			else if (FLoreErrorEventDataView Error = InEvent.AsError())
			{
				Out->SetStringField(TEXT("tag"), TagError);
				SetNumber(*Out, TEXT("error_type"), Error.GetErrorType());
				SetString(*Out, TEXT("error_inner"), Error.GetErrorInner());
			}
			else
			{
				// Progress, log, complete and end events: SubmitTool's handlers do not read them.
				return nullptr;
			}
			return Out;
		}

		// Runs InCall with a handler that records every event, and returns the call as fixture JSON.
		TSharedRef<FJsonObject> Record(const FString& InKey, TFunctionRef<FLoreResult(const FLoreEventCallbackConfig&)> InCall) const
		{
			TArray<TSharedPtr<FJsonValue>> Events;
			const auto Handler = [this, &Events](FLoreEventView Event, uint64)
			{
				if (const TSharedPtr<FJsonObject> Recorded = RecordEvent(Event))
				{
					Events.Add(MakeShared<FJsonValueObject>(Recorded));
				}
			};
			// The same channels the production calls fold.
			const FLoreEventCallbackConfig Callback(Handler, 0, ELoreFoldChannels::Errors | ELoreFoldChannels::Warnings);
			const FLoreResult Result = InCall(Callback);

			TSharedRef<FJsonObject> Call = MakeShared<FJsonObject>();
			Call->SetStringField(TEXT("key"), Scrub(InKey));
			Call->SetNumberField(TEXT("status"), Result.StatusCode);
			Call->SetBoolField(TEXT("success"), Result.IsSuccess());
			TArray<TSharedPtr<FJsonValue>> Errors;
			for (const FString& Error : Result.Errors)
			{
				Errors.Add(MakeShared<FJsonValueString>(Scrub(DropTraceLines(Error))));
			}
			Call->SetArrayField(TEXT("errors"), Errors);
			Call->SetArrayField(TEXT("events"), Events);
			return Call;
		}

		// A fixture as text: one call per line so a re-recording diffs line by line.
		static FString WriteFixture(const TMap<FString, FString>& InNotes, const TArray<TSharedRef<FJsonObject>>& InCalls)
		{
			FString Text = TEXT("{\n");
			for (const TPair<FString, FString>& Note : InNotes)
			{
				TSharedRef<FJsonObject> Pair = MakeShared<FJsonObject>();
				Pair->SetStringField(Note.Key, Note.Value);
				const FString Line = WriteCondensed(Pair);
				Text += TEXT("\t") + Line.Mid(1, Line.Len() - 2) + TEXT(",\n");
			}
			Text += TEXT("\t\"calls\": [\n");
			for (int32 Index = 0; Index < InCalls.Num(); ++Index)
			{
				FString Call = WriteCondensed(InCalls[Index]);
				// The events array goes one event per line.
				Call.ReplaceInline(TEXT("},{\"tag\""), TEXT("},\n\t\t\t{\"tag\""), ESearchCase::CaseSensitive);
				Text += TEXT("\t\t") + Call + (Index + 1 < InCalls.Num() ? TEXT(",\n") : TEXT("\n"));
			}
			Text += TEXT("\t]\n}");
			return Text;
		}

		// A C++ string constant split into raw literals short enough for every compiler.
		static FString ToCppConstant(const TCHAR* InName, const FString& InText)
		{
			TArray<FString> Lines;
			InText.ParseIntoArray(Lines, TEXT("\n"), false);
			FString Out = FString::Printf(TEXT("\tinline const TCHAR* const %s =\n"), InName);
			FString Chunk;
			const auto Flush = [&Out, &Chunk]()
			{
				Out += FString::Printf(TEXT("\t\tTEXT(R\"json(%s)json\")\n"), *Chunk);
				Chunk.Reset();
			};
			for (int32 Index = 0; Index < Lines.Num(); ++Index)
			{
				if (!Chunk.IsEmpty() && Chunk.Len() + Lines[Index].Len() > 4000)
				{
					Flush();
				}
				Chunk += Lines[Index] + (Index + 1 < Lines.Num() ? TEXT("\n") : TEXT(""));
			}
			Flush();
			Out += TEXT("\t\t;\n");
			return Out;
		}

		// One Lore Web API answer, scrubbed. Blocks, ticking the HTTP manager, for at most 90 s.
		TSharedPtr<FJsonObject> CallWebApi(FLoreWebApiClient& InClient, const TCHAR* InMethod, const TSharedRef<FJsonObject>& InBody, FString& OutText, FString& OutError) const
		{
			TOptional<FLoreWebApiResult> Result;
			InClient.Call(InMethod, InBody, [&Result](const FLoreWebApiResult& InResult) { Result = InResult; });
			const double Deadline = FPlatformTime::Seconds() + 90.0;
			while (!Result.IsSet() && FPlatformTime::Seconds() < Deadline)
			{
				FHttpModule::Get().GetHttpManager().Tick(0.02f);
				FTSTicker::GetCoreTicker().Tick(0.02f);
				FPlatformProcess::Sleep(0.02f);
			}
			if (!Result.IsSet() || !Result->IsSuccess())
			{
				InClient.CancelAll();
				OutError = Result.IsSet() ? InClient.DescribeFailure(InMethod, *Result) : FString::Printf(TEXT("%s: no answer within 90 s"), InMethod);
				return nullptr;
			}
			FString Text;
			const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
			FJsonSerializer::Serialize(Result->Json.ToSharedRef(), Writer);
			OutText = Scrub(Text);
			return Result->Json;
		}
	};

	FString GetEnv(const TCHAR* InName)
	{
		return FPlatformMisc::GetEnvironmentVariable(InName);
	}

	TArray<FString> GetEnvList(const TCHAR* InName)
	{
		TArray<FString> Values;
		GetEnv(InName).ParseIntoArray(Values, TEXT(","), true);
		for (FString& Value : Values)
		{
			Value.TrimStartAndEndInline();
		}
		return Values;
	}
}

GROUP_TEST_CASE("LoreContract", "SubmitTool::Lore::Contract::A new file joins the change only once staged", "[SubmitTool][Lore][LoreContract]")
{
	CHECK_EQUALS(TEXT("untracked new file"), FLoreChangelistService::IsPendingFile(LORE_FILE_ACTION_ADD, true, false, false), false);
	CHECK_EQUALS(TEXT("staged new file"), FLoreChangelistService::IsPendingFile(LORE_FILE_ACTION_ADD, true, true, false), true);
	CHECK_EQUALS(TEXT("dirty edit, not staged"), FLoreChangelistService::IsPendingFile(LORE_FILE_ACTION_KEEP, true, false, false), true);
	CHECK_EQUALS(TEXT("clean tracked file"), FLoreChangelistService::IsPendingFile(LORE_FILE_ACTION_KEEP, false, false, false), false);
	CHECK_EQUALS(TEXT("delete, not staged"), FLoreChangelistService::IsPendingFile(LORE_FILE_ACTION_DELETE, true, false, false), true);
	CHECK_EQUALS(TEXT("move"), FLoreChangelistService::IsPendingFile(LORE_FILE_ACTION_MOVE, false, true, false), true);
}

GROUP_TEST_CASE("LoreContract", "SubmitTool::Lore::Contract::bStageUntrackedFiles takes an untracked new file", "[SubmitTool][Lore][LoreContract]")
{
	CHECK_EQUALS(TEXT("untracked new file"), FLoreChangelistService::IsPendingFile(LORE_FILE_ACTION_ADD, true, false, true), true);
	CHECK_EQUALS(TEXT("untracked new file, not marked dirty"), FLoreChangelistService::IsPendingFile(LORE_FILE_ACTION_ADD, false, false, true), true);
	CHECK_EQUALS(TEXT("clean tracked file"), FLoreChangelistService::IsPendingFile(LORE_FILE_ACTION_KEEP, false, false, true), false);
	CHECK_EQUALS(TEXT("default is off"), FLoreParameters().bStageUntrackedFiles, false);
}

GROUP_TEST_CASE("LoreContract", "SubmitTool::Lore::Contract::Recorded status maps to the pending files and the sync state", "[SubmitTool][Lore][LoreContract]")
{
	using namespace LoreContractTestHelpers;
	const FFixture Fixture(LoreContractFixtures::Status);
	CHECK_EQUALS(TEXT("fixture readable"), Fixture.AllProblems(), FString());
	REQUIRE(Fixture.Calls.Num() == 2);

	const FString EditPath = Fixture.Note(TEXT("edit"));
	const FString AddPath = Fixture.Note(TEXT("add"));
	const FString DeletePath = Fixture.Note(TEXT("delete"));
	{
		// A scan of three paths: one edited, one new and one deleted on disk, none marked dirty.
		const FReplayCall* Scanned = Fixture.Find(TEXT("scanned"));
		REQUIRE(Scanned != nullptr);
		CHECK_EQUALS(TEXT("scanned status succeeded"), Scanned->bSucceeded, true);
		FLoreWorkingState State;
		Scanned->Replay([&State](FLoreEventView Event) { FLoreChangelistService::ApplyStatusEvent(Event, ReplayRoot, MakeParameters(), State); });
		CHECK_EQUALS(TEXT("branch read"), State.BranchName.IsEmpty(), false);
		CHECK_EQUALS(TEXT("base revision is a hash"), State.BaseRevision.Len(), 64);
		// The new file is not staged, so it is not part of the change.
		CHECK_EQUALS(TEXT("two files"), State.Files.Num(), 2);
		const FString AddLocalPath = FPaths::Combine(ReplayRoot, AddPath);
		CHECK_EQUALS(TEXT("unstaged new file not listed"), State.Files.ContainsByPredicate([&AddLocalPath](const FSCFileRef& InFile) { return InFile->GetFilename() == AddLocalPath; }), false);
		const TPair<FString, ESCFileState> Expected[] = { { EditPath, ESCFileState::Edit }, { DeletePath, ESCFileState::Delete } };
		for (const TPair<FString, ESCFileState>& Pair : Expected)
		{
			const FString LocalPath = FPaths::Combine(ReplayRoot, Pair.Key);
			const FSCFileRef* File = State.Files.FindByPredicate([&LocalPath](const FSCFileRef& InFile) { return InFile->GetFilename() == LocalPath; });
			CHECK_EQUALS(*FString::Printf(TEXT("%s listed"), *Pair.Key), File != nullptr, true);
			if (File != nullptr)
			{
				CHECK_EQUALS(*FString::Printf(TEXT("%s state"), *Pair.Key), static_cast<int32>((*File)->GetState()), static_cast<int32>(Pair.Value));
			}
		}
	}
	{
		// The workspace was in sync with the remote when recorded.
		const FReplayCall* Unscoped = Fixture.Find(TEXT("unscoped"));
		REQUIRE(Unscoped != nullptr);
		FLoreWorkingState State;
		Unscoped->Replay([&State](FLoreEventView Event) { FLoreChangelistService::ApplyStatusEvent(Event, ReplayRoot, MakeParameters(), State); });
		CHECK_EQUALS(TEXT("no pending files"), State.Files.Num(), 0);
		CHECK_EQUALS(TEXT("remote answered"), State.Sync.bRemoteAnswered, true);
		CHECK_EQUALS(TEXT("remote has the branch"), State.Sync.bRemoteBranchExists, true);
		CHECK_EQUALS(TEXT("local head read"), State.Sync.LocalHeadRevision.Len(), 64);
		CHECK_EQUALS_SENSITIVE(TEXT("remote head equals local head"), State.Sync.RemoteHeadRevision, State.Sync.LocalHeadRevision);
		CHECK_EQUALS(TEXT("not ahead"), State.Sync.bLocalAhead || State.Sync.bRemoteAhead, false);
		CHECK_EQUALS(TEXT("push gate passes"), FLoreChangelistService::EvaluateUnpushedRevisions(State.Sync), FString());
	}
}

GROUP_TEST_CASE("LoreContract", "SubmitTool::Lore::Contract::Recorded revision info maps to the files and message of the revision", "[SubmitTool][Lore][LoreContract]")
{
	using namespace LoreContractTestHelpers;
	const FFixture Fixture(LoreContractFixtures::RevisionInfo);
	CHECK_EQUALS(TEXT("fixture readable"), Fixture.AllProblems(), FString());
	const FReplayCall* Found = Fixture.Find(TEXT("revision"));
	REQUIRE(Found != nullptr);
	CHECK_EQUALS(TEXT("revision info succeeded"), Found->bSucceeded, true);

	FLoreWorkingState State;
	TArray<FString> RelativePaths;
	Found->Replay([&State, &RelativePaths](FLoreEventView Event) { FLoreChangelistService::ApplyRevisionInfoEvent(Event, ReplayRoot, MakeParameters(), State, RelativePaths); });

	CHECK_EQUALS_SENSITIVE(TEXT("revision hash"), State.BaseRevision, Fixture.Note(TEXT("revision_hash")));
	int32 ExpectedFiles = 0;
	LexFromString(ExpectedFiles, *Fixture.Note(TEXT("diff_file_count")));
	CHECK_EQUALS(TEXT("files of the revision, as lore diff counts them"), State.Files.Num(), ExpectedFiles);
	CHECK_EQUALS(TEXT("one relative path per file"), RelativePaths.Num(), State.Files.Num());
	CHECK_EQUALS(TEXT("delta has directories the mapping drops"), Found->CountEvents(LORE_EVENT_REVISION_INFO_DELTA) >= State.Files.Num(), true);
	for (int32 Index = 0; Index < FMath::Min(RelativePaths.Num(), State.Files.Num()); ++Index)
	{
		CHECK_EQUALS_SENSITIVE(TEXT("local path under the root"), State.Files[Index]->GetFilename(), FPaths::Combine(ReplayRoot, RelativePaths[Index]));
	}
	FString Title;
	FString Body;
	FCrowdReviewService::SplitDescription(State.Description, Title, Body);
	CHECK_EQUALS_SENSITIVE(TEXT("message title"), Title, Fixture.Note(TEXT("title")));
	CHECK_EQUALS(TEXT("message is a commit message"), FLoreChangelistService::EvaluateCommitMessage(State.Description), FString());
	CHECK_EQUALS(TEXT("CL format trailer"), State.Description.Contains(TEXT("#rb none")), true);
}

GROUP_TEST_CASE("LoreContract", "SubmitTool::Lore::Contract::Recorded branch chain resolves the official branch", "[SubmitTool][Lore][LoreContract]")
{
	using namespace LoreContractTestHelpers;
	const FFixture Fixture(LoreContractFixtures::Branches);
	CHECK_EQUALS(TEXT("fixture readable"), Fixture.AllProblems(), FString());

	// The production lookup, with each LoreCore call answered from the recording.
	const auto ReadNode = [&Fixture](const FString& InKey, FLoreBranchNode& OutNode, FString& OutError)
	{
		const FReplayCall* Info = Fixture.Find(TEXT("info:") + InKey);
		if (Info == nullptr)
		{
			OutError = FString::Printf(TEXT("not recorded: info:%s"), *InKey);
			return false;
		}
		bool bFound = false;
		Info->Replay([&OutNode, &bFound](FLoreEventView Event) { bFound |= FLoreOfficialBranchResolver::ReadBranchInfoEvent(Event, OutNode); });
		if (!FLoreOfficialBranchResolver::EvaluateBranchInfoResult(Info->bSucceeded, Info->StatusCode, Info->Errors, bFound, OutNode, OutError))
		{
			return false;
		}
		const auto ReadMetadata = [&Fixture, &OutNode](const TCHAR* InMetadataKey, FString& OutValue)
		{
			if (const FReplayCall* Metadata = Fixture.Find(FString::Printf(TEXT("metadata:%s:%s"), *OutNode.Name, InMetadataKey)))
			{
				Metadata->Replay([InMetadataKey, &OutValue](FLoreEventView Event) { FLoreOfficialBranchResolver::ReadMetadataEvent(Event, InMetadataKey, OutValue); });
			}
		};
		ReadMetadata(FLoreOfficialBranchResolver::GetStreamMetadataKey(), OutNode.P4Stream);
		if (!OutNode.P4Stream.IsEmpty())
		{
			ReadMetadata(FLoreOfficialBranchResolver::GetDepotPathMetadataKey(), OutNode.P4DepotPath);
		}
		return true;
	};

	const FString Start = Fixture.Note(TEXT("start_branch"));
	REQUIRE(!Start.IsEmpty());
	const FLoreOfficialBranch Official = FLoreOfficialBranchResolver::Resolve(Start, ReadNode, MakeParameters());
	CHECK_EQUALS(TEXT("no error"), Official.Error, FString());
	CHECK_EQUALS(TEXT("from metadata"), Official.Source == ELoreOfficialBranchSource::Metadata, true);
	CHECK_EQUALS_SENSITIVE(TEXT("official branch"), Official.Branch, Fixture.Note(TEXT("official_branch")));
	CHECK_EQUALS_SENSITIVE(TEXT("stream"), Official.Stream, Fixture.Note(TEXT("official_stream")));
	CHECK_EQUALS_SENSITIVE(TEXT("depot root"), Official.DepotRoot, Fixture.Note(TEXT("official_depot_root")));
	CHECK_EQUALS_SENSITIVE(TEXT("chain"), FString::Join(Official.Chain, TEXT(" -> ")), Fixture.Note(TEXT("chain")));
	CHECK_EQUALS_SENSITIVE(TEXT("parent"), Official.ParentBranch, Official.Chain.Num() > 1 ? Official.Chain[1] : FString());
	CHECK_EQUALS(TEXT("parents are branch ids"), Official.CurrentBranchId.Len(), 32);

	{
		// A branch that does not exist: the lookup fails with Lore's own error text.
		const FReplayCall* Missing = Fixture.Find(TEXT("info:") + Fixture.Note(TEXT("missing_branch")));
		REQUIRE(Missing != nullptr);
		CHECK_EQUALS(TEXT("missing branch call failed"), Missing->bSucceeded, false);
		FLoreBranchNode Node;
		bool bFound = false;
		Missing->Replay([&Node, &bFound](FLoreEventView Event) { bFound |= FLoreOfficialBranchResolver::ReadBranchInfoEvent(Event, Node); });
		FString Error;
		CHECK_EQUALS(TEXT("missing branch not found"), FLoreOfficialBranchResolver::EvaluateBranchInfoResult(Missing->bSucceeded, Missing->StatusCode, Missing->Errors, bFound, Node, Error), false);
		CHECK_EQUALS(TEXT("error text kept"), Error.IsEmpty(), false);
		CHECK_EQUALS(TEXT("Lore's error is the reported error"), Missing->Errors.IsEmpty() || Error.Contains(Missing->Errors[0]), true);

		const FLoreOfficialBranch Unresolved = FLoreOfficialBranchResolver::Resolve(Fixture.Note(TEXT("missing_branch")), ReadNode, MakeParameters());
		CHECK_EQUALS(TEXT("nothing resolved"), Unresolved.Source == ELoreOfficialBranchSource::None, true);
		CHECK_EQUALS(TEXT("resolver error names the branch"), Unresolved.Error.Contains(Fixture.Note(TEXT("missing_branch"))), true);
	}
}

GROUP_TEST_CASE("LoreContract", "SubmitTool::Lore::Contract::Recorded failed revision lookup gives no revision", "[SubmitTool][Lore][LoreContract]")
{
	using namespace LoreContractTestHelpers;
	const FFixture Fixture(LoreContractFixtures::RevisionInfo);
	const FReplayCall* Missing = Fixture.Find(TEXT("missing"));
	REQUIRE(Missing != nullptr);
	CHECK_EQUALS(TEXT("failed"), Missing->bSucceeded, false);
	CHECK_EQUALS(TEXT("Lore reported an error"), Missing->Errors.IsEmpty(), false);
	FLoreWorkingState State;
	TArray<FString> RelativePaths;
	Missing->Replay([&State, &RelativePaths](FLoreEventView Event) { FLoreChangelistService::ApplyRevisionInfoEvent(Event, ReplayRoot, MakeParameters(), State, RelativePaths); });
	CHECK_EQUALS(TEXT("no revision"), State.BaseRevision, FString());
	CHECK_EQUALS(TEXT("no files"), State.Files.Num(), 0);
}

GROUP_TEST_CASE("LoreContract", "SubmitTool::Lore::Contract::Recorded change request answers parse", "[SubmitTool][Lore][LoreContract]")
{
	using namespace LoreContractTestHelpers;
	const FFixture Notes(LoreContractFixtures::ReviewNotes);
	const FString Base = Notes.Note(TEXT("base"));
	const FString Compare = Notes.Note(TEXT("compare"));
	const FString BaseId = Notes.Note(TEXT("base_id"));
	const FString CompareId = Notes.Note(TEXT("compare_id"));
	int32 Sequence = 0;
	LexFromString(Sequence, *Notes.Note(TEXT("sequence")));
	REQUIRE(Sequence > 0);

	TArray<FCrowdChangeRequest> Listed;
	CHECK_EQUALS(TEXT("list answer parses"), FCrowdReviewService::ParseListResponse(ParseObject(LoreContractFixtures::ReviewList), Listed), true);
	const FCrowdChangeRequest* Active = FCrowdReviewService::FindActiveChangeRequest(Listed, BaseId, CompareId);
	CHECK_EQUALS(TEXT("active change request for the pair"), Active != nullptr, true);
	if (Active != nullptr)
	{
		CHECK_EQUALS(TEXT("sequence"), Active->Sequence, Sequence);
		CHECK_EQUALS_SENSITIVE(TEXT("base"), Active->BaseBranch, Base);
		CHECK_EQUALS_SENSITIVE(TEXT("compare"), Active->CompareBranch, Compare);
		CHECK_EQUALS(TEXT("title read"), Active->Title.IsEmpty(), false);
		CHECK_EQUALS(TEXT("id read"), Active->Id.IsEmpty(), false);
	}

	const TSharedPtr<FJsonObject> Get = ParseObject(LoreContractFixtures::ReviewInfo);
	const TSharedPtr<FJsonObject>* Object = nullptr;
	FCrowdChangeRequest Info;
	CHECK_EQUALS(TEXT("get answer parses as a change request"), Get.IsValid() && Get->TryGetObjectField(TEXT("changeRequest"), Object) && FCrowdReviewService::ParseChangeRequest(*Object, Info), true);
	CHECK_EQUALS(TEXT("info sequence"), Info.Sequence, Sequence);
	CHECK_EQUALS_SENSITIVE(TEXT("info base"), Info.BaseBranch, Base);
	CHECK_EQUALS_SENSITIVE(TEXT("info compare id"), Info.CompareBranchId, CompareId);
	CHECK_EQUALS(TEXT("info active"), Info.IsActive(), true);
	CHECK_EQUALS(TEXT("same change request"), Active != nullptr && Active->Id == Info.Id, true);
}

GROUP_TEST_CASE("LoreContract", "SubmitTool::Lore::Contract::Record LoreCore and web API payloads", "[.LoreContractRecord]")
{
	// Hidden: runs only when named. Reads the SUBMITTOOL_LORE_CONTRACT_* environment variables, runs
	// read-only queries on that workspace and writes LoreContractFixtures.h.
	using namespace LoreContractTestHelpers;
	FRecorder Recorder;
	Recorder.RootDir = GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_ROOT"));
	const FString OutPath = GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_OUT"));
	if (Recorder.RootDir.IsEmpty() || OutPath.IsEmpty())
	{
		FAIL_CHECK("Set SUBMITTOOL_LORE_CONTRACT_ROOT and SUBMITTOOL_LORE_CONTRACT_OUT (see the LoreE2E notes, CI.md).");
		return;
	}
	// "from=>to" pairs, longest first so a name is replaced before any shorter name it contains.
	for (const FString& Pair : GetEnvList(TEXT("SUBMITTOOL_LORE_CONTRACT_SCRUB")))
	{
		FString From;
		FString To;
		if (Pair.Split(TEXT("=>"), &From, &To))
		{
			Recorder.Scrubs.Emplace(From, To);
		}
	}
	Recorder.Scrubs.Sort([](const TPair<FString, FString>& A, const TPair<FString, FString>& B) { return A.Key.Len() > B.Key.Len(); });
	FModuleManager::Get().LoadModuleChecked(TEXT("LoreCore"));
	const FLoreGlobalArgs Globals = FSubmitToolLore::MakeGlobalArgs(Recorder.RootDir);

	TArray<FString> Constants;
	{
		// The status calls of QueryScannedPaths and QueryUnscopedState.
		const FString Edit = GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_EDIT"));
		const FString Add = GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_ADD"));
		const FString Delete = GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_DELETE"));
		TArray<TSharedRef<FJsonObject>> Calls;
		Calls.Add(Recorder.Record(TEXT("unscoped"), [&](const FLoreEventCallbackConfig& Callback)
		{
			FLoreRepositoryStatusArgs Args;
			Args.SetStaged(true).SetScan(false);
			return LoreCore::LoreRepositoryStatus(Globals, Args, Callback);
		}));
		// After the unscoped call: the scan marks the files it finds changed as dirty in the workspace,
		// so restore them and run "lore dirty" and "lore status --check-dirty" on them afterwards.
		Calls.Add(Recorder.Record(TEXT("scanned"), [&](const FLoreEventCallbackConfig& Callback)
		{
			FLoreRepositoryStatusArgs Args;
			Args.SetStaged(true).SetScan(true);
			Args.SetPaths(TArray<FString>{ Edit, Add, Delete });
			return LoreCore::LoreRepositoryStatus(Globals, Args, Callback);
		}));
		Constants.Add(FRecorder::ToCppConstant(TEXT("Status"), FRecorder::WriteFixture({ { TEXT("edit"), Edit }, { TEXT("add"), Add }, { TEXT("delete"), Delete } }, Calls)));
	}
	{
		// The revision info call of QueryRevisionState, for a revision and for a hash no revision has.
		const FString Revision = GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_REVISION"));
		TArray<TSharedRef<FJsonObject>> Calls;
		const auto RecordRevision = [&](const TCHAR* InKey, const FString& InRevision)
		{
			Calls.Add(Recorder.Record(InKey, [&](const FLoreEventCallbackConfig& Callback)
			{
				FLoreRevisionInfoArgs Args;
				Args.SetRevision(InRevision).SetDelta(true).SetMetadata(false);
				return LoreCore::LoreRevisionInfo(Globals, Args, Callback);
			}));
		};
		RecordRevision(TEXT("revision"), Revision);
		RecordRevision(TEXT("missing"), FString::ChrN(64, TEXT('e')));
		Constants.Add(FRecorder::ToCppConstant(TEXT("RevisionInfo"), FRecorder::WriteFixture({
			{ TEXT("revision_hash"), GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_REVISION_HASH")) },
			{ TEXT("diff_file_count"), GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_DIFF_FILE_COUNT")) },
			{ TEXT("title"), Recorder.Scrub(GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_TITLE"))) } }, Calls)));
	}
	{
		// The branch info and metadata get calls of FLoreOfficialBranchResolver::Query, keyed by name and by id.
		const TArray<FString> Branches = GetEnvList(TEXT("SUBMITTOOL_LORE_CONTRACT_BRANCHES"));
		const FString MissingBranch = TEXT("contract/no-such-branch");
		TArray<TSharedRef<FJsonObject>> Calls;
		for (const FString& Branch : Branches)
		{
			FString Id;
			TSharedRef<FJsonObject> Info = Recorder.Record(TEXT("info:") + Branch, [&](const FLoreEventCallbackConfig& Callback)
			{
				FLoreBranchInfoArgs Args;
				Args.SetBranch(Branch);
				return LoreCore::LoreBranchInfo(Globals, Args, Callback);
			});
			const TArray<TSharedPtr<FJsonValue>>& Events = Info->GetArrayField(TEXT("events"));
			for (const TSharedPtr<FJsonValue>& Event : Events)
			{
				Event->AsObject()->TryGetStringField(TEXT("id"), Id);
			}
			Calls.Add(Info);
			if (!Id.IsEmpty())
			{
				TSharedRef<FJsonObject> ById = MakeShared<FJsonObject>(*Info);
				ById->SetStringField(TEXT("key"), TEXT("info:") + Id);
				Calls.Add(ById);
			}
			for (const TCHAR* Key : { FLoreOfficialBranchResolver::GetStreamMetadataKey(), FLoreOfficialBranchResolver::GetDepotPathMetadataKey() })
			{
				Calls.Add(Recorder.Record(FString::Printf(TEXT("metadata:%s:%s"), *Branch, Key), [&](const FLoreEventCallbackConfig& Callback)
				{
					FLoreBranchMetadataGetArgs Args;
					Args.SetBranch(Branch).SetKey(Key);
					return LoreCore::LoreBranchMetadataGet(Globals, Args, Callback);
				}));
			}
		}
		Calls.Add(Recorder.Record(TEXT("info:") + MissingBranch, [&](const FLoreEventCallbackConfig& Callback)
		{
			FLoreBranchInfoArgs Args;
			Args.SetBranch(MissingBranch);
			return LoreCore::LoreBranchInfo(Globals, Args, Callback);
		}));
		TArray<FString> Chain;
		for (const FString& Branch : Branches)
		{
			Chain.Add(Recorder.Scrub(Branch));
		}
		Constants.Add(FRecorder::ToCppConstant(TEXT("Branches"), FRecorder::WriteFixture({
			{ TEXT("start_branch"), Chain.IsEmpty() ? FString() : Chain[0] },
			{ TEXT("chain"), FString::Join(Chain, TEXT(" -> ")) },
			{ TEXT("missing_branch"), MissingBranch },
			{ TEXT("official_branch"), Chain.IsEmpty() ? FString() : Chain.Last() },
			{ TEXT("official_stream"), Recorder.Scrub(GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_OFFICIAL_STREAM"))) },
			{ TEXT("official_depot_root"), Recorder.Scrub(GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_OFFICIAL_DEPOT_ROOT"))) } }, Calls)));
	}
	{
		// The Lore Web API reads of FCrowdReviewService: the active change requests of the branch pair,
		// and the change request itself as GetChangeRequest answers it (the shape create and edit answer).
		const FString Sequence = GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_CR"));
		const FString Compare = GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_CR_COMPARE"));
		const FString Base = GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_CR_BASE"));
		const FString RepositoryId = GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_REPOSITORY_ID"));
		// The access query runs only while the runtime is up, as in the app.
		FString RuntimeError;
		FLoreRuntime::Initialize(RuntimeError);
		const FLoreWebApiAccess Access = FLoreWebApiAccessQuery::Query(Recorder.RootDir, { Compare, Base });
		const FString* CompareId = Access.BranchIds.Find(Compare);
		const FString* BaseId = Access.BranchIds.Find(Base);
		CHECK_EQUALS(*FString::Printf(TEXT("access and branch ids (%s)"), *Access.Error), Access.IsValid() && CompareId != nullptr && BaseId != nullptr, true);

		FLoreWebApiClient Client(MakeShared<FLoreWebApiHttpTransport>(), GetEnv(TEXT("SUBMITTOOL_LORE_CONTRACT_WEB_API")), 60.f);
		Client.SetToken(Access.Token);
		FString Error;
		FString List;
		FString Info;
		TArray<FCrowdChangeRequest> Listed;
		const TSharedPtr<FJsonObject> ListJson = Access.IsValid() && CompareId != nullptr && BaseId != nullptr
			? Recorder.CallWebApi(Client, FLoreWebApiClient::ListChangeRequests, FCrowdReviewService::BuildListRequest(RepositoryId, *BaseId, *CompareId), List, Error)
			: nullptr;
		FCrowdReviewService::ParseListResponse(ListJson, Listed);
		const FCrowdChangeRequest* Recorded = Listed.FindByPredicate([&Sequence](const FCrowdChangeRequest& InChangeRequest) { return FString::FromInt(InChangeRequest.Sequence) == Sequence; });
		if (Recorded != nullptr)
		{
			TSharedRef<FJsonObject> Get = MakeShared<FJsonObject>();
			Get->SetStringField(TEXT("id"), Recorded->Id);
			Recorder.CallWebApi(Client, TEXT("lore_web.changerequest.v1.ChangeRequestService/GetChangeRequest"), Get, Info, Error);
		}
		CHECK_EQUALS(*FString::Printf(TEXT("web API answered (%s)"), *Error), Error.IsEmpty(), true);
		CHECK_EQUALS(TEXT("change request listed"), Recorded != nullptr, true);
		Constants.Add(FRecorder::ToCppConstant(TEXT("ReviewList"), List));
		Constants.Add(FRecorder::ToCppConstant(TEXT("ReviewInfo"), Info));
		TArray<TSharedRef<FJsonObject>> NoCalls;
		Constants.Add(FRecorder::ToCppConstant(TEXT("ReviewNotes"), FRecorder::WriteFixture({
			{ TEXT("sequence"), Sequence },
			{ TEXT("base"), Recorder.Scrub(Base) },
			{ TEXT("compare"), Recorder.Scrub(Compare) },
			{ TEXT("base_id"), BaseId != nullptr ? Recorder.Scrub(*BaseId) : FString() },
			{ TEXT("compare_id"), CompareId != nullptr ? Recorder.Scrub(*CompareId) : FString() } }, NoCalls)));
	}

	FString Header = TEXT("// Copyright Epic Games, Inc. All Rights Reserved.\n\n#pragma once\n\n");
	Header += TEXT("// Written by the \"[.LoreContractRecord]\" case of LoreContractTest.cpp; re-record rather than edit.\n");
	Header += FString::Printf(TEXT("// Recorded with Lore SDK %s. Names, users and depot paths are replaced by neutral values.\n\n"), TEXT(LORE_INTERFACE_VERSION));
	Header += TEXT("#if WITH_LOW_LEVEL_TESTS\n\n#include \"CoreMinimal.h\"\n\nnamespace LoreContractFixtures\n{\n");
	Header += FString::Join(Constants, TEXT("\n"));
	Header += TEXT("}\n\n#endif // WITH_LOW_LEVEL_TESTS\n");
	CHECK_EQUALS(TEXT("fixture header written"), FFileHelper::SaveStringToFile(Header, *OutPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM), true);
}

#endif // WITH_LOW_LEVEL_TESTS
