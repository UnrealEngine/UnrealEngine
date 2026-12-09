// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "InputCoreTypes.h"
#include "JsonObjectConverter.h"
#include "PlayerInputDebuggerAnalysisTypes.h"
#include "PlayerInputDebuggerMessages.h"
#include "PlayerInputDebuggerRecords.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"

#define UE_API PLAYERINPUTDEBUGGERANALYSIS_API

/**
 * Analysis over captured event records. The records join by key and frame
 * because they carry no correlation ID yet, so results are a best guess and
 * report why a join may be wrong. See UPlayerInputDebuggerLibrary for the
 * script-facing documentation of each function.
 */
namespace UE::PlayerInputDebugger::Analysis
{
	/** Upper bound of PlayerFrameSlack; larger values are clamped. */
	inline constexpr int32 MaxPlayerFrameSlack = 60;

	/** Version written by SaveEventRecordsToJsonFile. */
	inline constexpr int32 EventRecordFileVersion = 1;

	/** A record owned elsewhere plus its position in that store. */
	struct FIndexedRecord
	{
		const FInputDebugEventRecord* Record = nullptr;
		int64 Sequence = 0;
	};

	/**
	 * Filters records numbered FirstSequence..EndSequence, where GetRecord maps
	 * an index relative to FirstSequence to its record. bRestartPastEnd treats a
	 * MinSequence past the end as a previous session's cursor and starts over.
	 */
	UE_API FPlayerInputDebuggerEventQueryResult RunEventQuery(
		const FPlayerInputDebuggerEventFilter& Filter,
		const int64 FirstSequence,
		const int64 EndSequence,
		const bool bRestartPastEnd,
		TFunctionRef<const FInputDebugEventRecord&(int32 Index)> GetRecord);

	/** RunEventQuery over Records, numbered from 0. */
	UE_API FPlayerInputDebuggerEventQueryResult FilterEventRecords(TConstArrayView<FInputDebugEventRecord> Records, const FPlayerInputDebuggerEventFilter& Filter);

	/** Compact JSON for one record, only fields relevant to its source. Sequence is INDEX_NONE when unknown. */
	UE_API TSharedRef<FJsonObject> MakeCompactRecordJson(const FInputDebugEventRecord& Record, const int64 Sequence);

	/** Condensed: this output is mostly read by agents, where whitespace is cost. */
	UE_API FString SerializeJson(const TSharedRef<FJsonObject>& Object);
	UE_API FString SerializeJson(const TArray<TSharedPtr<FJsonValue>>& Values);

	UE_API void SetStringFieldIfNotEmpty(FJsonObject& Object, const TCHAR* FieldName, const FString& Value);

	/** One-line human-readable description of a record. */
	UE_API FString DescribeEventRecord(const FInputDebugEventRecord& Record);

	UE_API FPlayerInputDebuggerEnhancedInputSnapshot MakeEnhancedInputSnapshot(TConstArrayView<FPlayerInputDebuggerActionMapping> Mappings, const int32 PlayerControllerId);

	/** Records must stay alive and unchanged for the duration of the call. */
	UE_API TArray<FPlayerInputDebuggerRoutingChain> TraceKeyRouting(TArray<FIndexedRecord> Records, const FKey& Key, const FPlayerInputDebuggerEnhancedInputSnapshot& EnhancedInput, const int32 PlayerFrameSlack);
	UE_API TArray<FPlayerInputDebuggerRoutingChain> TraceKeyRouting(TConstArrayView<FInputDebugEventRecord> Records, const FKey& Key, const FPlayerInputDebuggerEnhancedInputSnapshot& EnhancedInput, const int32 PlayerFrameSlack);

	UE_API FPlayerInputDebuggerEventSummary SummarizeEventRecords(TArray<FIndexedRecord> Records, const FPlayerInputDebuggerEnhancedInputSnapshot& EnhancedInput, const int32 PlayerFrameSlack);
	UE_API FPlayerInputDebuggerEventSummary SummarizeEventRecords(TConstArrayView<FInputDebugEventRecord> Records, const FPlayerInputDebuggerEnhancedInputSnapshot& EnhancedInput, const int32 PlayerFrameSlack);

	/** Steps are MakeCompactRecordJson objects plus their Sequence. */
	UE_API TArray<TSharedPtr<FJsonValue>> RoutingChainsToJsonValues(TConstArrayView<FPlayerInputDebuggerRoutingChain> Chains);
	UE_API FString RoutingChainsToJson(TConstArrayView<FPlayerInputDebuggerRoutingChain> Chains);
	UE_API TSharedRef<FJsonObject> EventSummaryToJsonObject(const FPlayerInputDebuggerEventSummary& Summary);
	UE_API FString EventSummaryToJson(const FPlayerInputDebuggerEventSummary& Summary);

	/** Writes Records as UStruct JSON. Returns the full path written, or false with OutError set. */
	UE_API bool SaveEventRecordsToJsonFile(const FString& FilePath, TConstArrayView<FInputDebugEventRecord> Records, FString& OutFullPath, FString& OutError);
	UE_API bool LoadEventRecordsFromJsonFile(const FString& FilePath, TArray<FInputDebugEventRecord>& OutRecords, FString& OutError);

	template <typename EnumType>
	FString EnumName(const EnumType Value)
	{
		return StaticEnum<EnumType>()->GetNameStringByValue(static_cast<int64>(Value));
	}

	/** Keeps the struct's property names (bools keep their b prefix) so report fields match the script-visible struct properties. */
	template <typename StructType>
	TSharedPtr<FJsonObject> StructToReportJson(const StructType& Value)
	{
		const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		if (!FJsonObjectConverter::UStructToJsonObject(StructType::StaticStruct(), &Value, Object, 0, 0, nullptr, EJsonObjectConversionFlags::SkipStandardizeCase))
		{
			return nullptr;
		}
		return Object;
	}

	template <typename StructType>
	void SetStructField(FJsonObject& Object, const TCHAR* FieldName, const StructType& Value)
	{
		if (const TSharedPtr<FJsonObject> StructObject = StructToReportJson(Value))
		{
			Object.SetObjectField(FieldName, StructObject);
		}
	}
}

#undef UE_API
