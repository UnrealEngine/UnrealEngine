// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/SharedString.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataCacheKeyFilter.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataCacheReplay.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataToolCommand.h"
#include "DerivedDataValue.h"
#include "DerivedDataValueId.h"
#include "HAL/FileManager.h"
#include "Logging/StructuredLog.h"
#include "Memory/CompositeBuffer.h"
#include "Memory/SharedBuffer.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

namespace UE::DerivedData::Tool
{

int32 Query(const TCHAR* Tokens, const TCHAR* Options);

FCommand MakeQueryCommand()
{
	return FCommand(TEXT("Query"))
		.SetDescription(
			"Query keys from a source cache and optionally save the records and values that are found.\n\n"
			"Keys are collected from replays and/or from -Key on the command line.\n"
			"-Filter and -FilterRate allow filtering keys from replays. Default inclusion rate is 100%.\n\n"
			"-Output saves each found record as <Bucket>/<Hash>/<ValueId>.raw and <Bucket>/<Hash>/Meta.cb,\n"
			"and each found value as <Bucket>/<Hash>.raw. With -Compressed the values are saved in their\n"
			"compressed form using the .compressed extension instead.")
		.SetUsage("-Output=<Path> [-Source=<GraphNameOrConfig>] [-Replay=<Path>]* [-Key=<Bucket>/<Hash>]* [-Compressed]")
		.AddSwitch("Output=<Path>", "Directory to save queried records and values to.")
		.AddSwitch("Source=<GraphNameOrConfig>", "Source graph name or config to query. Defaults to Default.")
		.AddSwitch("Key=<Bucket>/<Hash>", "Key to query. Supports multiple keys.")
		.AddSwitch("Replay=<Path>", "Replay to query keys from. Supports multiple replays.")
		.AddSwitch("Filter=<Bucket>[@<Rate>][+...]", "Filter cache keys to query. Rate is 0-100 percent.")
		.AddSwitch("FilterRate=<Rate>", "Filter rate (0-100) to apply to keys not matched by a bucket or key filter.")
		.AddSwitch("FilterSalt=<Salt>", "Filter salt when filtering cache keys with fractional match rates.")
		.AddSwitch("FilterKeys=<Key>[+...]", "Filter cache keys to query. Always matches these keys.")
		.AddSwitch("Compressed", "Save values in their compressed form with the .compressed extension.")
		.OnExecute(Query);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

struct FQueryParams
{
	FString SourceNameOrConfig;
	TArray<FCacheKey> Keys;
	TArray<FString> Replays;
	FCacheKeyFilter Filter;
	FString OutputPath;
	bool bCompressed = false;
};

[[nodiscard]] static bool ParseParams(const TCHAR* Tokens, const TCHAR* Options, FQueryParams& OutParams)
{
	bool bOk = true;
	FString Value;

	if (*Tokens)
	{
		UE_LOGFMT(LogDerivedDataTool, Error, "Unrecognized positional arguments: {Token}", Tokens);
		bOk = false;
	}

	FParse::Value(Options, TEXT("-Output="), OutParams.OutputPath);
	if (OutParams.OutputPath.IsEmpty())
	{
		UE_LOGFMT(LogDerivedDataTool, Error, "Missing required parameter '-Output'.");
		bOk = false;
	}

	if (const TCHAR* Remaining; FParse::Value(Options, TEXT("-Source="), OutParams.SourceNameOrConfig, /*bShouldStopOnSeparator*/ false, &Remaining))
	{
		if (FParse::Value(Remaining, TEXT("-Source="), Value))
		{
			UE_LOGFMT(LogDerivedDataTool, Error, "More than one '-Source' is not supported. Combine the desired sources into one graph.");
			bOk = false;
		}
	}
	if (OutParams.SourceNameOrConfig.IsEmpty())
	{
		OutParams.SourceNameOrConfig = TEXT("Default");
	}

	for (const TCHAR* Remaining = Options; FParse::Value(Remaining, TEXT("-Key="), Value, /*bShouldStopOnSeparator*/ false, &Remaining);)
	{
		FCacheKey Key;
		if (TryLexFromString(Key, Value))
		{
			OutParams.Keys.Add(Key);
		}
		else
		{
			UE_LOGFMT(LogDerivedDataTool, Error, "Failed to parse cache key '{Key}'.", *Value);
			bOk = false;
		}
	}

	for (const TCHAR* Remaining = Options; FParse::Value(Remaining, TEXT("-Replay="), Value, /*bShouldStopOnSeparator*/ false, &Remaining);)
	{
		if (IFileManager::Get().FileExists(*Value))
		{
			OutParams.Replays.Emplace(MoveTemp(Value));
		}
		else
		{
			UE_LOGFMT(LogDerivedDataTool, Error, "Replay file '{ReplayPath}' does not exist.", *Value);
			bOk = false;
		}
	}

	const bool bDefaultMatch = !FParse::Value(Options, TEXT("-Filter="), Value) && !FParse::Value(Options, TEXT("-FilterKeys="), Value);
	float FilterRate = bDefaultMatch ? 100.0f : 0.0f;
	uint32 FilterSalt = 0;
	FParse::Value(Options, TEXT("-FilterRate="), FilterRate);
	FParse::Value(Options, TEXT("-FilterSalt="), FilterSalt);
	OutParams.Filter = FCacheKeyFilter::Parse(Options, TEXT("-Filter="), TEXT("-FilterKeys="), FilterRate);
	OutParams.Filter.SetSalt(FilterSalt);
	UE_CLOGFMT(OutParams.Filter.RequiresSalt(), LogDerivedDataTool, Display,
		"Using salt -FilterSalt={FilterSalt} to filter cache keys.", OutParams.Filter.GetSalt());

	OutParams.bCompressed = FParse::Param(Options, TEXT("-Compressed"));

	if (OutParams.Replays.IsEmpty() && OutParams.Keys.IsEmpty())
	{
		UE_LOGFMT(LogDerivedDataTool, Error, "At least one '-Replay' or '-Key' is required.");
		bOk = false;
	}

	return bOk;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

struct FQueryKey
{
	FCacheKey Key;
	FSharedString Name;
};

class FQueryReplayReader final : public ICacheReplayReader
{
public:
	inline explicit FQueryReplayReader(const FCacheKeyFilter& InFilter)
		: Filter(InFilter)
	{
	}

	void Read(TConstArrayView<FCachePutRequest> Requests, TConstArrayView<FCachePutResponse>, EPriority) final
	{
		for (const FCachePutRequest& Request : Requests)
		{
			AddRecord(Request.Name, Request.Record.GetKey());
		}
	}

	void Read(TConstArrayView<FCacheGetRequest> Requests, TConstArrayView<FCacheGetResponse>, EPriority) final
	{
		for (const FCacheGetRequest& Request : Requests)
		{
			AddRecord(Request.Name, Request.Key);
		}
	}

	void Read(TConstArrayView<FCachePutValueRequest> Requests, TConstArrayView<FCachePutValueResponse>, EPriority) final
	{
		for (const FCachePutValueRequest& Request : Requests)
		{
			AddValue(Request.Name, Request.Key);
		}
	}

	void Read(TConstArrayView<FCacheGetValueRequest> Requests, TConstArrayView<FCacheGetValueResponse>, EPriority) final
	{
		for (const FCacheGetValueRequest& Request : Requests)
		{
			AddValue(Request.Name, Request.Key);
		}
	}

	void Read(TConstArrayView<FCacheGetChunkRequest> Requests, TConstArrayView<FCacheGetChunkResponse>, EPriority) final
	{
		for (const FCacheGetChunkRequest& Request : Requests)
		{
			if (Request.Id.IsValid())
			{
				AddRecord(Request.Name, Request.Key);
			}
			else
			{
				AddValue(Request.Name, Request.Key);
			}
		}
	}

	TArray<FQueryKey> RecordKeys;
	TArray<FQueryKey> ValueKeys;

private:
	void AddRecord(const FSharedString& Name, const FCacheKey& Key)
	{
		bool bAlreadySeen = false;
		if (Filter.IsMatch(Key))
		{
			RecordSeen.Add(Key, &bAlreadySeen);
			if (!bAlreadySeen)
			{
				RecordKeys.Add({Key, Name});
			}
		}
	}

	void AddValue(const FSharedString& Name, const FCacheKey& Key)
	{
		bool bAlreadySeen = false;
		if (Filter.IsMatch(Key))
		{
			ValueSeen.Add(Key, &bAlreadySeen);
			if (!bAlreadySeen)
			{
				ValueKeys.Add({Key, Name});
			}
		}
	}

	const FCacheKeyFilter& Filter;
	TSet<FCacheKey> RecordSeen;
	TSet<FCacheKey> ValueSeen;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

struct FQueryKeyResponse
{
	bool bFoundRecord = false;
	bool bFoundValue = false;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

[[nodiscard]] static TUniquePtr<FArchive> OpenWrite(const TCHAR* Path)
{
	TUniquePtr<FArchive> Ar(IFileManager::Get().CreateFileWriter(Path));
	UE_CLOGFMT(!Ar, LogDerivedDataTool, Error, "Failed to open '{Path}' for writing.", Path);
	return Ar;
}

static void SaveBuffer(FArchive& Ar, const FCompositeBuffer& Buffer)
{
	for (const FSharedBuffer& Segment : Buffer.GetSegments())
	{
		Ar.Serialize(const_cast<void*>(Segment.GetData()), static_cast<int64>(Segment.GetSize()));
	}
}

static void SaveValueData(FStringBuilderBase& Path, const FValue& Value, bool bCompressed)
{
	Path.Append(bCompressed ? TEXTVIEW(".compressed") : TEXTVIEW(".raw"));

	if (!Value.HasData())
	{
		return;
	}

	if (TUniquePtr<FArchive> Ar = OpenWrite(*Path))
	{
		if (bCompressed)
		{
			SaveBuffer(*Ar, Value.GetData().GetCompressed());
		}
		else
		{
			SaveBuffer(*Ar, Value.GetData().DecompressToComposite());
		}
	}
}

static void SaveRecord(FStringView OutputPath, const FCacheRecord& Record, bool bCompressed)
{
	const FCacheKey& Key = Record.GetKey();
	for (const FValueWithId& Value : Record.GetValues())
	{
		TStringBuilder<256> Path;
		FPathViews::Append(Path, OutputPath, Key.Bucket, Key.Hash, Value.GetId());
		SaveValueData(Path, Value, bCompressed);
	}

	if (const FCbObject& Meta = Record.GetMeta())
	{
		TStringBuilder<256> Path;
		FPathViews::Append(Path, OutputPath, Key.Bucket, Key.Hash, TEXTVIEW("Meta.cb"));
		if (TUniquePtr<FArchive> Ar = OpenWrite(*Path))
		{
			Meta.CopyTo(*Ar);
		}
	}
}

static void SaveValue(FStringView OutputPath, const FCacheKey& Key, const FValue& Value, bool bCompressed)
{
	TStringBuilder<256> Path;
	FPathViews::Append(Path, OutputPath, Key.Bucket, Key.Hash);
	SaveValueData(Path, Value, bCompressed);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

int32 Query(const TCHAR* Tokens, const TCHAR* Options)
{
	FQueryParams Params;
	if (!ParseParams(Tokens, Options, Params))
	{
		return 1;
	}

	UE_LOGFMT(LogDerivedDataTool, Display, "Creating source cache...");
	TUniquePtr<ICache> Cache(CreateCache(Params.SourceNameOrConfig));
	if (!Cache)
	{
		UE_LOGFMT(LogDerivedDataTool, Error, "Failed to create source cache from graph config '{Config}'.", Params.SourceNameOrConfig);
		return 1;
	}

	// Collect keys from the replays.
	FQueryReplayReader Reader(Params.Filter);
	if (!Params.Replays.IsEmpty())
	{
		UE_LOGFMT(LogDerivedDataTool, Display, "Loading {ReplayCount:L} cache replay(s)...", Params.Replays.Num());
		for (const FString& Replay : Params.Replays)
		{
			if (!ReadReplayFromFile(Reader, *Replay))
			{
				UE_LOGFMT(LogDerivedDataTool, Error, "Failed to read cache replay from '{ReplayPath}'.", Replay);
				return 1;
			}
		}
		UE_LOGFMT(LogDerivedDataTool, Display, "Found {RecordCount:L} records and {ValueCount:L} values to query.",
			Reader.RecordKeys.Num(), Reader.ValueKeys.Num());
	}

	// Request data and metadata only when an output directory was provided; otherwise only check for existence.
	const bool bSaveOutput = !Params.OutputPath.IsEmpty();
	const ECachePolicy RecordPolicy = bSaveOutput ? ECachePolicy::Query : (ECachePolicy::Query | ECachePolicy::SkipData | ECachePolicy::SkipMeta);
	const ECachePolicy ValuePolicy  = bSaveOutput ? ECachePolicy::Query : (ECachePolicy::Query | ECachePolicy::SkipData);

	// Records and values queried from replays with their name for logging.
	TArray<FCacheGetRequest> ReplayRecordRequests;
	ReplayRecordRequests.Reserve(Reader.RecordKeys.Num());
	for (const FQueryKey& RecordKey : Reader.RecordKeys)
	{
		ReplayRecordRequests.Add({RecordKey.Name, RecordKey.Key, RecordPolicy});
	}

	TArray<FCacheGetValueRequest> ReplayValueRequests;
	ReplayValueRequests.Reserve(Reader.ValueKeys.Num());
	for (const FQueryKey& ValueKey : Reader.ValueKeys)
	{
		ReplayValueRequests.Add({ValueKey.Name, ValueKey.Key, ValuePolicy});
	}

	// Command-line keys are queried as both a record and a value, with their index as UserData.
	TArray<FCacheGetRequest> KeyRecordRequests;
	TArray<FCacheGetValueRequest> KeyValueRequests;
	KeyRecordRequests.Reserve(Params.Keys.Num());
	KeyValueRequests.Reserve(Params.Keys.Num());
	for (int32 Index = 0; Index < Params.Keys.Num(); ++Index)
	{
		const FSharedString Name(WriteToString<128>(Params.Keys[Index]));
		KeyRecordRequests.Add({{}, Params.Keys[Index], RecordPolicy, uint64(Index)});
		KeyValueRequests.Add({{}, Params.Keys[Index], ValuePolicy, uint64(Index)});
	}

	TArray<FQueryKeyResponse> KeyResponses;
	KeyResponses.SetNum(Params.Keys.Num());

	std::atomic<uint32> ReplayHits = 0;
	FRequestOwner Owner(EPriority::Normal);
	{
		FRequestBarrier Barrier(Owner);

		if (!ReplayRecordRequests.IsEmpty())
		{
			Cache->Get(ReplayRecordRequests, Owner, [&Params, &ReplayHits, bSaveOutput](FCacheGetResponse&& Response)
			{
				if (Response.Status != EStatus::Ok)
				{
					UE_LOGFMT(LogDerivedDataTool, Log, "Record not found for {Key} from '{Name}'.", Response.Record.GetKey(), Response.Name);
				}
				else if (bSaveOutput)
				{
					ReplayHits.fetch_add(1, std::memory_order_relaxed);
					SaveRecord(Params.OutputPath, Response.Record, Params.bCompressed);
				}
			});
		}

		if (!ReplayValueRequests.IsEmpty())
		{
			Cache->GetValue(ReplayValueRequests, Owner, [&Params, &ReplayHits, bSaveOutput](FCacheGetValueResponse&& Response)
			{
				if (Response.Status != EStatus::Ok)
				{
					UE_LOGFMT(LogDerivedDataTool, Log, "Value not found for {Key} from '{Name}'.", Response.Key, Response.Name);
				}
				else if (bSaveOutput)
				{
					ReplayHits.fetch_add(1, std::memory_order_relaxed);
					SaveValue(Params.OutputPath, Response.Key, Response.Value, Params.bCompressed);
				}
			});
		}

		if (!KeyRecordRequests.IsEmpty())
		{
			Cache->Get(KeyRecordRequests, Owner, [&Params, &KeyResponses, bSaveOutput](FCacheGetResponse&& Response)
			{
				if (Response.Status == EStatus::Ok)
				{
					KeyResponses[int32(Response.UserData)].bFoundRecord = true;
					if (bSaveOutput)
					{
						SaveRecord(Params.OutputPath, Response.Record, Params.bCompressed);
					}
				}
			});
		}

		if (!KeyValueRequests.IsEmpty())
		{
			Cache->GetValue(KeyValueRequests, Owner, [&Params, &KeyResponses, bSaveOutput](FCacheGetValueResponse&& Response)
			{
				if (Response.Status == EStatus::Ok)
				{
					KeyResponses[int32(Response.UserData)].bFoundValue = true;
					if (bSaveOutput)
					{
						SaveValue(Params.OutputPath, Response.Key, Response.Value, Params.bCompressed);
					}
				}
			});
		}
	}
	Owner.Wait();

	uint32 KeyHits = 0;
	for (int32 Index = 0; Index < Params.Keys.Num(); ++Index)
	{
		const FQueryKeyResponse& Result = KeyResponses[Index];
		if (Result.bFoundRecord || Result.bFoundValue)
		{
			++KeyHits;
			const FStringView FoundAs =
				Result.bFoundRecord && Result.bFoundValue ? TEXTVIEW("a record and a value") :
				Result.bFoundRecord ? TEXTVIEW("a record") : TEXTVIEW("a value");
			UE_LOGFMT(LogDerivedDataTool, Display, "Found {Key} as {FoundAs}.", Params.Keys[Index], FoundAs);
		}
		else
		{
			UE_LOGFMT(LogDerivedDataTool, Display, "Failed to find {Key}.", Params.Keys[Index]);
		}
	}

	if (const int32 ReplayTotal = ReplayRecordRequests.Num() + ReplayValueRequests.Num())
	{
		UE_LOGFMT(LogDerivedDataTool, Display, "Queried {Total:L} keys from replays with {Hits:L} cache hits.",
			ReplayTotal, ReplayHits.load(std::memory_order_relaxed));
	}
	if (const int32 KeyTotal = KeyResponses.Num())
	{
		UE_LOGFMT(LogDerivedDataTool, Display, "Queried {Total:L} keys from the command line with {Hits:L} cache hits.", KeyTotal, KeyHits);
	}

	return 0;
}

} // UE::DerivedData::Tool
