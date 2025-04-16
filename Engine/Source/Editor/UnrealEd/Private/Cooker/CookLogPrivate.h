// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/AnsiString.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CookOnTheSide/CookLog.h"
#include "Logging/LogMacros.h"
#include "Logging/LogVerbosity.h"
#include "Misc/OutputDevice.h"
#include "Misc/TVariant.h"
#include "Serialization/CompactBinary.h"
#include "UObject/NameTypes.h"
#include "Templates/Function.h"

class UCookOnTheFlyServer;
namespace UE { class FLogTemplate; }
namespace UE { class FLogRecord; }

DECLARE_LOG_CATEGORY_EXTERN(LogCookList, Log, All);

namespace UE::Cook
{

/** Stores the data passed into FOutputDevice::Serialize, for replication to the CookDirector. */
struct FReplicatedLogData
{
	struct FUnstructuredLogData
	{
		FString Message;
		FName Category;
		ELogVerbosity::Type Verbosity;
	};
	TVariant<FUnstructuredLogData, FCbObject> LogDataVariant;
};
FCbWriter& operator<<(FCbWriter& Writer, const FReplicatedLogData& LogData);
bool LoadFromCompactBinary(FCbFieldView Field, FReplicatedLogData& OutLogData);

/**
 * The Cooker's listener to log messages. It passes the logs onto CookWorkerClient for reporting to CookDirector in
 * MPCook, and it stores the log messages on the active package for storage in incremental cooks.
 */
class FLogHandler : public FOutputDevice
{
public:
	FLogHandler(UCookOnTheFlyServer& InCOTFS);
	~FLogHandler();

	void ReplayLogsFromIncrementallySkipped(TConstArrayView<FReplicatedLogData> LogMessages);
	void ReplayLogFromCookWorker(FReplicatedLogData&& LogData, int32 CookWorkerProfileId);
	void ConditionalPruneReplay();
	void FlushIncrementalCookLogs();

	// FOutputDevice
	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override;
	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category,
		const double Time) override;
	virtual void SerializeRecord(const FLogRecord& Record) override;
	virtual void Flush() override;
	virtual bool CanBeUsedOnAnyThread() const override;
	virtual bool CanBeUsedOnMultipleThreads() const override;

private:
	struct FQueuedLog
	{
		FName ActivePackage;
		FReplicatedLogData LogData;
	};

	void Marshal(FReplicatedLogData& OutData, FStringView Message, ELogVerbosity::Type Verbosity,
		const FName& Category);
	void Marshal(FReplicatedLogData& OutData, const FLogRecord& LogRecord);
	void UnMarshalAndLog(const FReplicatedLogData& LogData,
		TFunctionRef<bool(FName, const FString&)> MessagePassesFilter,
		TFunctionRef<bool(const FString&, FString&)> TryTransformMessage);
	bool UnMarshal(FCbFieldView Field, FLogRecord& OutLogRecord,
		TFunctionRef<bool(FName, const FString&)> MessagePassesFilter,
		TFunctionRef<bool(const FString&, FString&)> TryTransformMessage);

	void ReportActiveLog(FReplicatedLogData&& LogData, FStringView FormatMessage, ELogVerbosity::Type Verbosity);
	void RecordLogForIncrementalCook(FReplicatedLogData&& LogData, ELogVerbosity::Type Verbosity);
	void RecordLogForIncrementalCookGameThreadPortion(FName PackageName, FReplicatedLogData&& LogData);

	void PruneReplay();

private:
	UCookOnTheFlyServer& COTFS;
	bool bRegistered = false;

	FCriticalSection QueuedLogsForIncrementalCookLock;
	TArray<FQueuedLog> QueuedLogsForIncrementalCook;

	FCriticalSection TableLock;
	TArray<FString> StringTable;
	TArray<FAnsiString> AnsiStringTable;
	TArray<FLogTemplate*> TemplateTable;
};


constexpr FStringView HeartbeatCategoryText(TEXTVIEW("CookWorkerHeartbeat:"));

} // namespace UE::Cook

// Inline Implementations

namespace UE::Cook
{

inline bool FLogHandler::CanBeUsedOnAnyThread() const
{
	return true;
}

inline bool FLogHandler::CanBeUsedOnMultipleThreads() const
{
	return true;
}

} // namespace UE::Cook