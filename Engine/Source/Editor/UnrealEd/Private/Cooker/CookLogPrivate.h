// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"
#include "Containers/AnsiString.h"
#include "Containers/UnrealString.h"
#include "CookOnTheSide/CookLog.h"
#include "Logging/LogMacros.h"
#include "Logging/LogVerbosity.h"
#include "Misc/TVariant.h"
#include "Serialization/CompactBinary.h"
#include "UObject/NameTypes.h"
#include "Templates/Function.h"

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

class FLogRecordSerializationContext
{
public:
	~FLogRecordSerializationContext()
	{
		Flush();
	}

	static void Serialize(FReplicatedLogData& OutData, const TCHAR* V, ELogVerbosity::Type Verbosity,
		const FName& Category);
	static void Serialize(FReplicatedLogData& OutData, const TCHAR* V, ELogVerbosity::Type Verbosity,
		const FName& Category, const double Time);
	static void Serialize(FReplicatedLogData& OutData, const FLogRecord& LogRecord);
	void DeserializeAndLog(const FReplicatedLogData& LogData,
		TFunctionRef<bool(FName, const FString&)> MessagePassesFilter,
		TFunctionRef<bool(const FString&, FString&)> TryTransformMessage);

	void ConditionalFlush();
	void Flush();
private:
	static FCbWriter& Serialize(FCbWriter& Writer, const FLogRecord& LogRecord);
	bool Deserialize(FCbFieldView Field, FLogRecord& OutLogRecord,
		TFunctionRef<bool(FName, const FString&)> MessagePassesFilter,
		TFunctionRef<bool(const FString&, FString&)> TryTransformMessage);

	TArray<FString> StringTable;
	TArray<FAnsiString> AnsiStringTable;
	TArray<FLogTemplate*> TemplateTable;
};

} // namespace UE::Cook