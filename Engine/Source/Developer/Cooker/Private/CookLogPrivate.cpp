// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/CookLogPrivate.h"

#include "Containers/ChunkedArray.h"
#include "CookOnTheSide/CookLog.h"
#include "Containers/Utf8String.h"
#include "Cooker/CookDependency.h"
#include "Cooker/CookPackageData.h"
#include "Cooker/CookPlatformManager.h"
#include "Cooker/CookWorkerClient.h"
#include "CoreGlobals.h"
#include "Logging/StructuredLog.h"
#include "Logging/StructuredLogFormat.h"
#include "Misc/AssertionMacros.h"
#include "Misc/DateTime.h"
#include "Misc/FeedbackContext.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/PackageAccessTracking.h"
#include "Misc/ScopeLock.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/CompactBinarySerialization.h"

DEFINE_LOG_CATEGORY(LogCookList);

namespace UE::Cook
{

FCbWriter& operator<<(FCbWriter& Writer, const FReplicatedLogData& LogData)
{
	// Serializing as an array of unnamed fields and using the quantity of fields
	// as the discriminator between structured and unstructured log data.
	Writer.BeginArray();
	if (LogData.LogDataVariant.IsType<FReplicatedLogData::FUnstructuredLogData>())
	{
		const FReplicatedLogData::FUnstructuredLogData& UnstructuredLogData = LogData.LogDataVariant.Get<FReplicatedLogData::FUnstructuredLogData>();
		Writer << UnstructuredLogData.Category;
		uint8 Verbosity = static_cast<uint8>(UnstructuredLogData.Verbosity);
		Writer << Verbosity;
		Writer << UnstructuredLogData.Message;
	}
	else if (LogData.LogDataVariant.IsType<FCbObject>())
	{
		Writer << LogData.LogDataVariant.Get<FCbObject>();
	}
	else
	{
		checkNoEntry();
	}
	Writer.EndArray();
	return Writer;
}

bool LoadFromCompactBinary(FCbFieldView Field, FReplicatedLogData& OutLogData)
{
	bool bOk = true;
	FCbArrayView ArrayView = Field.AsArrayView();
	switch (ArrayView.Num())
	{
	case 3:
	{
		OutLogData.LogDataVariant.Emplace<FReplicatedLogData::FUnstructuredLogData>();
		FReplicatedLogData::FUnstructuredLogData& UnstructuredLogData = OutLogData.LogDataVariant.Get<FReplicatedLogData::FUnstructuredLogData>();
		FCbFieldViewIterator It = ArrayView.CreateViewIterator();
		bOk = LoadFromCompactBinary(*It++, UnstructuredLogData.Category) & bOk;
		uint8 Verbosity;
		if (LoadFromCompactBinary(*It++, Verbosity))
		{
			UnstructuredLogData.Verbosity = static_cast<ELogVerbosity::Type>(Verbosity);
		}
		else
		{
			bOk = false;
			UnstructuredLogData.Verbosity = static_cast<ELogVerbosity::Type>(0);
		}
		bOk = LoadFromCompactBinary(*It++, UnstructuredLogData.Message) & bOk;
		break;
	}
	case 1:
	{
		OutLogData.LogDataVariant.Emplace<FCbObject>();
		FCbObject& StructuredLogData = OutLogData.LogDataVariant.Get<FCbObject>();
		FCbFieldViewIterator It = ArrayView.CreateViewIterator();
		if (It->IsObject())
		{
			StructuredLogData = FCbObject::Clone(It->AsObjectView());
		}
		else
		{
			bOk = false;
		}
		break;
	}
	default:
		bOk = false;
	}
	return bOk;
}

/**
 * Index of the time in the field array that FLogHandler::Marshal writes for a structured record. UnMarshal reads the
 * fields in the order Marshal writes them, and ClearTimeForStorage replaces the field at this index.
 */
constexpr int32 StructuredLogTimeFieldIndex = 2;
/** Ticks that ClearTimeForStorage writes as the time of a stored record; UnMarshal logs such a record as of now. */
constexpr int64 StructuredLogNoTimeTicks = 0;

class FLogHandler : public FOutputDevice, public ILogHandler
{
public:
	explicit FLogHandler(FCookDirector& InCooker);
	virtual ~FLogHandler();

	virtual void ReplayLogsFromIncrementallySkipped(FName PackageName,
		TConstArrayView<FReplicatedLogData> LogMessages) override;
	virtual void ReplayLogFromCookWorker(FReplicatedLogData&& LogData, int32 CookWorkerProfileId) override;
	virtual void ConditionalPruneReplay() override;
	virtual void FlushIncrementalCookLogs() override;

	// FOutputDevice
	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override;
	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category,
		const double Time) override;
	virtual void SerializeRecord(const FLogRecord& Record) override;
	virtual bool CanBeUsedOnAnyThread() const override;
	virtual bool CanBeUsedOnMultipleThreads() const override;

	static void Marshal(FReplicatedLogData& OutData, const FLogRecord& LogRecord);

private:
	struct FQueuedLog
	{
		FName ActivePackage;
		FReplicatedLogData LogData;
	};

	static void Marshal(FReplicatedLogData& OutData, FStringView Message, ELogVerbosity::Type Verbosity,
		const FName& Category);
	void UnMarshalAndLog(const FReplicatedLogData& LogData,
		TFunctionRef<bool(FName, const FString&)> MessagePassesFilter,
		TFunctionRef<bool(const FString&, FString&)> TryTransformMessage);
	bool UnMarshal(FCbFieldView Field, FLogRecord& OutLogRecord,
		TFunctionRef<bool(FName, const FString&)> MessagePassesFilter,
		TFunctionRef<bool(const FString&, FString&)> TryTransformMessage);

	template <UE::CCharType CharType>
	void ReportActiveLog(FReplicatedLogData&& LogData, TStringView<CharType> FormatMessage, ELogVerbosity::Type Verbosity);
	void RecordLogForIncrementalCook(FReplicatedLogData&& LogData, ELogVerbosity::Type Verbosity);
	void RecordLogForIncrementalCookGameThreadPortion(FName PackageName, FReplicatedLogData&& LogData);
	bool IsPackageCommitted(FName PackageName, const ITargetPlatform* TargetPlatform);

	void PruneReplay();

private:
	FCookDirector& Cooker;
	bool bRegistered = false;

	FCriticalSection QueuedLogsForIncrementalCookLock;
	TArray<FQueuedLog> QueuedLogsForIncrementalCook;

	FCriticalSection TableLock;
	TArray<FString> StringTable;
	// Log records point at the characters, so the strings must keep their address when the table grows
	TChunkedArray<FUtf8String, 2048> Utf8StringTable;
	TArray<FUniqueLogTemplate> TemplateTable;
};

FLogHandler::FLogHandler(FCookDirector& InCooker)
	: Cooker(InCooker)
{
	check(!bRegistered);
	check(GLog);
	GLog->AddOutputDevice(this);
	bRegistered = true;

#if UE_WITH_PACKAGE_ACCESS_TRACKING
	// Async load callbacks run in their requester's scope. Once the requester is committed its dependencies have been
	// collected, so the callback records nothing, just as RecordLogForIncrementalCookGameThreadPortion drops late
	// log messages for committed packages.
	PackageAccessTracking_Private::SetIsReferencerCommittedQuery(
		[this](FName PackageName, const ITargetPlatform* TargetPlatform)
		{
			return IsPackageCommitted(PackageName, TargetPlatform);
		});
#endif
}

FLogHandler::~FLogHandler()
{
#if UE_WITH_PACKAGE_ACCESS_TRACKING
	PackageAccessTracking_Private::SetIsReferencerCommittedQuery(TFunction<bool(FName, const ITargetPlatform*)>());
#endif

	PruneReplay();

	if (bRegistered)
	{
		if (GLog)
		{
			GLog->RemoveOutputDevice(this);
		}
		bRegistered = false;
	}
}

void FLogHandler::FlushIncrementalCookLogs()
{
	TArray<FQueuedLog> LocalQueuedLogs;
	{
		FScopeLock ScopeLock(&QueuedLogsForIncrementalCookLock);
		LocalQueuedLogs = MoveTemp(QueuedLogsForIncrementalCook);
	}

	for (FQueuedLog& QueuedLog : LocalQueuedLogs)
	{
		RecordLogForIncrementalCookGameThreadPortion(QueuedLog.ActivePackage, MoveTemp(QueuedLog.LogData));
	}
}

void FLogHandler::ReplayLogsFromIncrementallySkipped(FName PackageName,
	TConstArrayView<FReplicatedLogData> LogMessages)
{
	// Replays only come from MarkPackageIncrementallySkipped, which happens only on the CookCoordinator, during
	// CookRequestCluster traversal. We rely on that, and do not report whether messages from CookWorkers
	// came from a replay or an active log, we always assume they came from active logs. So we currently forbid
	// replay on CookWorkers.
	check(!Cooker.CookWorkerClient);

	if (LogMessages.IsEmpty())
	{
		return;
	}

	auto MessagePassesFilter = [](FName Category, const FString& Message)
		{
			return true;
		};
	auto TryTransformMessage = [](const FString& In, FString& Out)
		{
			Out = FString::Printf(TEXT("[IncrementalReplay]: %s"), *In);
			return true;
		};
	UE_LOGF(LogCook, Display, "IncrementalReplay of messages for %ls", *WriteToString<256>(PackageName))
	for (const FReplicatedLogData& LogMessage : LogMessages)
	{
		UnMarshalAndLog(LogMessage, MessagePassesFilter, TryTransformMessage);
	}
}

void FLogHandler::ReplayLogFromCookWorker(FReplicatedLogData&& LogData, int32 CookWorkerProfileId)
{
	auto MessagePassesFilter = [](FName Category, const FString& Message)
		{
			// Do not spam heartbeat messages into the CookCoordinator log
			return Category != LogCookName || !Message.Contains(HeartbeatCategoryText);
		};
	auto TryTransformMessage = [CookWorkerProfileId](const FString& In, FString& Out)
		{
			Out = FString::Printf(TEXT("[CookWorker %d]: %s"), CookWorkerProfileId, *In);
			return true;
		};
	UnMarshalAndLog(LogData, MessagePassesFilter, TryTransformMessage);
}

void FLogHandler::ConditionalPruneReplay()
{
	// Flush if the tables in the serialization context have exceeded 100 entries
	const int32 TableSizeToFlushAt = 100;
	if ((StringTable.Num() > TableSizeToFlushAt)
		|| (Utf8StringTable.Num() > TableSizeToFlushAt)
		|| (TemplateTable.Num() > TableSizeToFlushAt))
	{
		PruneReplay();
	}
}

void FLogHandler::PruneReplay()
{
	// We are going to drop data from our tables that might be pointed to from logs still pending in GLog. So Flush
	// logs before we prune the tables.
	if (!StringTable.IsEmpty() || !Utf8StringTable.IsEmpty() || !TemplateTable.IsEmpty())
	{
		// NOTE: We only call FlushThreadedLogs on GLog even though we might serialize structured logs via GLog or GWarn.
		// GWarn is an output device, but GLog is a an output redirector, and only the redirector has/needs FlushThreadedLogs.
		// Output devices are expected to not use any pointer on a structured log record after completion of the SerializeRecord call.
		GLog->FlushThreadedLogs();
	}

	StringTable.Empty();
	Utf8StringTable.Empty();
	TemplateTable.Empty();
}

void FLogHandler::Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity,
	const FName& Category)
{
	FReplicatedLogData SerializedData;
	FStringView FormatString(V);
	Marshal(SerializedData, V, Verbosity, Category);
	ReportActiveLog(MoveTemp(SerializedData), FormatString, Verbosity);
}

void FLogHandler::Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity,
	const FName& Category, const double Time)
{
	Serialize(V, Verbosity, Category);
}

void FLogHandler::SerializeRecord(const UE::FLogRecord& Record)
{
	FReplicatedLogData SerializedData;
	Marshal(SerializedData, Record);
	ReportActiveLog<UTF8CHAR>(MoveTemp(SerializedData), Record.GetFormat(), Record.GetVerbosity());
}

bool FLogHandler::CanBeUsedOnAnyThread() const
{
	return true;
}

bool FLogHandler::CanBeUsedOnMultipleThreads() const
{
	return true;
}

void FLogHandler::Marshal(FReplicatedLogData& OutData, FStringView Message,
	ELogVerbosity::Type Verbosity, const FName& Category)
{
	OutData.LogDataVariant.Emplace<FReplicatedLogData::FUnstructuredLogData>();
	FReplicatedLogData::FUnstructuredLogData& OutVal
		= OutData.LogDataVariant.Get<FReplicatedLogData::FUnstructuredLogData>();
	OutVal.Message = Message;
	OutVal.Category = Category;
	OutVal.Verbosity = Verbosity;
}

void FLogHandler::Marshal(FReplicatedLogData& OutData, const FLogRecord& LogRecord)
{
	FCbWriter Writer;
	Writer.BeginObject();
	Writer << "S";
	Writer.BeginArray();
	Writer << LogRecord.GetCategoryName();
	Writer << static_cast<uint8>(LogRecord.GetVerbosity());
	Writer << LogRecord.GetTime().GetUtcTime();
	Writer << LogRecord.GetFormat();
	Writer << LogRecord.GetFields();
	Writer << LogRecord.GetFile();
	Writer << LogRecord.GetLine();
	Writer << LogRecord.GetTextNamespace();
	Writer << LogRecord.GetTextKey();
	Writer.EndArray();
	Writer.EndObject();
	FCbObject Object = Writer.Save().AsObject();
	OutData.LogDataVariant.Emplace<FCbObject>(MoveTemp(Object));
}

void FLogHandler::UnMarshalAndLog(const FReplicatedLogData& LogData,
	TFunctionRef<bool(FName, const FString&)> MessagePassesFilter,
	TFunctionRef<bool(const FString&, FString&)> TryTransformMessage)
{
	if (const FReplicatedLogData::FUnstructuredLogData* UnStructuredLogData
		= LogData.LogDataVariant.TryGet<FReplicatedLogData::FUnstructuredLogData>())
	{
		if (!MessagePassesFilter(UnStructuredLogData->Category, UnStructuredLogData->Message))
		{
			return;
		}
		const FString* SerializedString = &UnStructuredLogData->Message;
		FString TransformedString;
		if (TryTransformMessage(*SerializedString, TransformedString))
		{
			SerializedString = &TransformedString;
		}

		UE::Logging::DynamicLog(__FILE__, __LINE__, UE_FNAME_TO_LOG_CATEGORY_NAME(UnStructuredLogData->Category), UnStructuredLogData->Verbosity,
			/*ProgramCounter*/ nullptr, "%ls", **SerializedString);
	}
	else if (const FCbObject* StructuredLogObject = LogData.LogDataVariant.TryGet<FCbObject>())
	{
		FLogRecord LogRecord;
		if (UnMarshal((*StructuredLogObject)["S"], LogRecord, MessagePassesFilter, TryTransformMessage))
		{
			DispatchDynamicLogRecord(LogRecord);
		}
	}
	else
	{
		checkNoEntry();
	}
}

bool FLogHandler::UnMarshal(FCbFieldView Field, FLogRecord& OutLogRecord,
	TFunctionRef<bool(FName, const FString&)> MessagePassesFilter,
	TFunctionRef<bool(const FString&, FString&)> TryTransformMessage)
{
	bool bOk = true;
	FCbFieldViewIterator It = Field.CreateViewIterator();
	FName Category;
	if (LoadFromCompactBinary(*It++, Category))
	{
		OutLogRecord.SetCategoryName(Category);
	}
	else
	{
		bOk = false;
	}
	if (uint8 Verbosity; LoadFromCompactBinary(*It++, Verbosity) && Verbosity < ELogVerbosity::NumVerbosity)
	{
		OutLogRecord.SetVerbosity(static_cast<ELogVerbosity::Type>(Verbosity));
	}
	else
	{
		bOk = false;
	}
	if (FDateTime Time; LoadFromCompactBinary(*It++, Time))
	{
		// A record stored for incremental replay has no time; it is logged as of now, like an unstructured replay.
		OutLogRecord.SetTime(Time.GetTicks() != StructuredLogNoTimeTicks
			? FLogTime::FromUtcTime(Time) : FLogTime::Now());
	}
	else
	{
		bOk = false;
	}
	if (FString SerializedString;
		LoadFromCompactBinary(*It++, SerializedString) && MessagePassesFilter(Category, SerializedString))
	{
		FString TransformedString;
		if (TryTransformMessage(SerializedString, TransformedString))
		{
			SerializedString = MoveTemp(TransformedString);
		}
		FUtf8String& FormatString = Utf8StringTable[Utf8StringTable.Emplace(SerializedString)];
		OutLogRecord.SetFormat(*FormatString);
	}
	else
	{
		bOk = false;
	}

	FCbObject Object(FCbObject::Clone(It->AsObjectView()));
	OutLogRecord.SetFields(MoveTemp(Object));
	bOk = !It->HasError() && bOk;
	It++;

	if (TUtf8StringBuilder<64> FileStringBuilder; LoadFromCompactBinary(*It++, FileStringBuilder))
	{
		FUtf8String& FileString = Utf8StringTable[Utf8StringTable.Emplace()];
		FileString = FileStringBuilder.ToString();
		OutLogRecord.SetFile((const ANSICHAR*)*FileString);
	}
	else
	{
		bOk = false;
	}
	if (int32 Line; LoadFromCompactBinary(*It++, Line))
	{
		OutLogRecord.SetLine(Line);
	}
	else
	{
		bOk = false;
	}
	if (FString TextNamespaceString; LoadFromCompactBinary(*It++, TextNamespaceString))
	{
		if (!TextNamespaceString.IsEmpty())
		{
			OutLogRecord.SetTextNamespace(*StringTable.Emplace_GetRef(MoveTemp(TextNamespaceString)));
		}
		else
		{
			OutLogRecord.SetTextNamespace(nullptr);
		}
	}
	else
	{
		bOk = false;
	}
	bool bHasTextKey = false;
	if (FString TextKeyString; LoadFromCompactBinary(*It++, TextKeyString))
	{
		if (!TextKeyString.IsEmpty())
		{
			bHasTextKey = true;
			OutLogRecord.SetTextKey(*StringTable.Emplace_GetRef(MoveTemp(TextKeyString)));
		}
		else
		{
			OutLogRecord.SetTextKey(nullptr);
		}
	}
	else
	{
		bOk = false;
	}

	if (bHasTextKey)
	{
		FLogTemplate* LogTemplate = TemplateTable.Emplace_GetRef(OutLogRecord.GetTextNamespace(), OutLogRecord.GetTextKey(), OutLogRecord.GetFormat()).Get();
		OutLogRecord.SetTemplate(LogTemplate);
	}
	else
	{
		FLogTemplate* LogTemplate = TemplateTable.Emplace_GetRef(OutLogRecord.GetFormat()).Get();
		OutLogRecord.SetTemplate(LogTemplate);
	}

	return bOk;
}

template <UE::CCharType CharType>
void FLogHandler::ReportActiveLog(FReplicatedLogData&& LogData, TStringView<CharType> FormatMessage,
	ELogVerbosity::Type Verbosity)
{
	if (Cooker.CookWorkerClient)
	{
		Cooker.CookWorkerClient->ReportLogMessage(LogData);
	}
	else if (Cooker.Coordinator)
	{
		if (FormatMessage.StartsWith(LITERAL(CharType, "[CookWorker")))
		{
			// Do not store logs from CookWorkers; only the CookWorker saving the package needs to store those logs.
			return;
		}
	}
	RecordLogForIncrementalCook(MoveTemp(LogData), Verbosity);
}

#if UE_WITH_PACKAGE_ACCESS_TRACKING
/**
 * Returns the package that a message logged now on this thread is stored on for incremental cook replay: the package of
 * the innermost scope that names one, or NAME_None. Messages logged inside a UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED
 * scope nested in that package scope come from work that is not attributable to the package (process-wide caches such
 * as the native class hash), so they are not stored on it, including from nested scopes that only set an op. A nested
 * package scope, such as a load triggered inside the disabled scope, stores its messages on its own package.
 * Reads the accumulated scope data, which tasks and async load callbacks inherit, so they store their messages on the
 * same package as the code that launched them.
 */
static FName GetPackageForIncrementalCookLog()
{
	using namespace PackageAccessTracking_Private;
	const FTrackedData* AccumulatedData = FPackageAccessRefScope::GetCurrentThreadAccumulatedData();
	if (!AccumulatedData || AccumulatedData->CookResultProjection == ResultProjection::None)
	{
		return NAME_None;
	}
	return AccumulatedData->PackageName;
}

/**
 * Clears the time of a structured record that is stored on a package, so that a package that logs the same messages
 * in two cooks stores the same bytes. The field layout written by FLogHandler::Marshal is kept.
 */
static void ClearTimeForStorage(FReplicatedLogData& LogData)
{
	FCbObject* StructuredLog = LogData.LogDataVariant.TryGet<FCbObject>();
	if (!StructuredLog)
	{
		return;
	}
	FCbWriter Writer;
	Writer.BeginObject();
	Writer << "S";
	Writer.BeginArray();
	int32 FieldIndex = 0;
	for (FCbFieldView Field : (*StructuredLog)["S"])
	{
		if (FieldIndex++ == StructuredLogTimeFieldIndex)
		{
			Writer << FDateTime(StructuredLogNoTimeTicks);
		}
		else
		{
			Writer.AddField(Field);
		}
	}
	Writer.EndArray();
	Writer.EndObject();
	*StructuredLog = Writer.Save().AsObject();
}
#endif // UE_WITH_PACKAGE_ACCESS_TRACKING

void FLogHandler::RecordLogForIncrementalCook(FReplicatedLogData&& LogData,
	ELogVerbosity::Type LogVerbosity)
{
#if UE_WITH_PACKAGE_ACCESS_TRACKING
	// Note that this function can be called from any thread. Only threadsafe data only can be accessed.
	if (LogVerbosity > ELogVerbosity::Warning)
	{
		// Only warnings and errors are recorded; we don't want to spam display logs and they would waste memory to record.
		return;
	}
	FName ActivePackage = GetPackageForIncrementalCookLog();
	if (ActivePackage.IsNone())
	{
		return;
	}
	if (!IsInGameThread())
	{
		// The rest of the function requires access to schedulerthread-only data, so queue it.
		FScopeLock ScopeLock(&QueuedLogsForIncrementalCookLock);
		QueuedLogsForIncrementalCook.Emplace(ActivePackage, MoveTemp(LogData));
	}
	else
	{
		RecordLogForIncrementalCookGameThreadPortion(ActivePackage, MoveTemp(LogData));
	}
#endif // UE_WITH_PACKAGE_ACCESS_TRACKING
}

void FLogHandler::RecordLogForIncrementalCookGameThreadPortion(FName ActivePackage, FReplicatedLogData&& LogData)
{
	if (!Cooker.IsInSession())
	{
		// It's illegal to call GetSessionPlatforms below before the cook session has started.
		// We don't need to record errors before session started for incremental cook, because they come from startup
		// packages and will be replayed on every cook anyway without our intervention.
		return;
	}
	FPackageData* PackageData = Cooker.PackageDatas->TryAddPackageDataByPackageName(ActivePackage);
	if (!PackageData)
	{
		return;
	}

	// We want to avoid wasting memory for packages if they have already saved, which we can do because we will not
	// have an opportunity to save the data for them anyway so it causes no change in behavior.
	if (PackageData->HasAllCommittedPlatforms(Cooker.PlatformManager->GetSessionPlatforms()))
	{
		return;
	}

	ClearTimeForStorage(LogData);
	PackageData->AddLogMessage(MoveTemp(LogData));
}

bool FLogHandler::IsPackageCommitted(FName PackageName, const ITargetPlatform* TargetPlatform)
{
	if (!Cooker.IsInSession() || !Cooker.PackageDatas)
	{
		return false;
	}
	FPackageData* PackageData = Cooker.PackageDatas->FindPackageDataByPackageName(PackageName);
	if (!PackageData)
	{
		return false;
	}
	if (TargetPlatform)
	{
		return PackageData->HasAllCommittedPlatforms(TArrayView<const ITargetPlatform* const>(&TargetPlatform, 1));
	}
	return PackageData->HasAllCommittedPlatforms(Cooker.PlatformManager->GetSessionPlatforms());
}

ILogHandler* CreateLogHandler(FCookDirector& Cooker)
{
	return new FLogHandler(Cooker);
}

} // namespace UE::Cook

#if WITH_DEV_AUTOMATION_TESTS && UE_WITH_PACKAGE_ACCESS_TRACKING

#include "IO/IoHash.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageAccessTrackingOps.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookLogDisabledTrackingScopeTest,
	"System.Core.Cooker.CookLog.DisabledTrackingScope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCookLogDisabledTrackingScopeTest::RunTest(const FString& Parameters)
{
	using namespace PackageAccessTracking_Private;

	const FName PackageName(TEXT("/Temp/CookLogDisabledTrackingScopeTest"));
	const FName NestedPackageName(TEXT("/Temp/CookLogDisabledTrackingScopeTestNested"));

	FPackageAccessRefScope SaveScope(PackageName, PackageAccessTrackingOps::NAME_Save);
	TestTrue(TEXT("A message logged in a package scope is stored on that package"),
		UE::Cook::GetPackageForIncrementalCookLog() == PackageName);
	{
		UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();
		TestTrue(TEXT("A message logged inside a disabled scope is not stored"),
			UE::Cook::GetPackageForIncrementalCookLog().IsNone());
		{
			UE_TRACK_REFERENCING_OPNAME_SCOPED(PackageAccessTrackingOps::NAME_ResetContext);
			TestTrue(TEXT("A nested scope that only sets an op does not store messages"),
				UE::Cook::GetPackageForIncrementalCookLog().IsNone());
			const FTrackedData* AccumulatedData = FPackageAccessRefScope::GetCurrentThreadAccumulatedData();
			TestTrue(TEXT("Tasks launched in a nested scope that only sets an op inherit the disabled projection"),
				AccumulatedData && AccumulatedData->CookResultProjection == UE::Cook::ResultProjection::None
				&& AccumulatedData->BuildOpName.IsNone());
		}
		{
			FPackageAccessRefScope LoadScope(NestedPackageName, PackageAccessTrackingOps::NAME_Load);
			TestTrue(TEXT("A nested package scope stores its messages on its own package"),
				UE::Cook::GetPackageForIncrementalCookLog() == NestedPackageName);
		}
		{
			// The shape of UE_COOK_STORE_LOGS_ON_PACKAGE_SCOPED.
			FPackageAccessRefScope LogScope(NestedPackageName, PackageAccessTrackingOps::NAME_ResetContext);
			TestTrue(TEXT("A nested log scope stores its messages on its package"),
				UE::Cook::GetPackageForIncrementalCookLog() == NestedPackageName);
			const FTrackedData* AccumulatedData = FPackageAccessRefScope::GetCurrentThreadAccumulatedData();
			TestTrue(TEXT("A nested log scope has no build op"),
				AccumulatedData && AccumulatedData->BuildOpName.IsNone());
		}
		TestTrue(TEXT("Leaving the nested package scope restores the disabled scope"),
			UE::Cook::GetPackageForIncrementalCookLog().IsNone());
	}
	TestTrue(TEXT("Leaving the disabled scope stores messages on the package again"),
		UE::Cook::GetPackageForIncrementalCookLog() == PackageName);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookLogStoredRecordHasNoTimeTest,
	"System.Core.Cooker.CookLog.StoredRecordHasNoTime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCookLogStoredRecordHasNoTimeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook;

	// Marshalled by the cooker's own writer, so the test fails if the time moves away from StructuredLogTimeFieldIndex.
	auto MakeStructuredLog = [](FDateTime Time)
		{
			FCbWriter FieldsWriter;
			FieldsWriter.BeginObject();
			FieldsWriter << "Value" << 1;
			FieldsWriter.EndObject();
			UE::FLogRecord LogRecord;
			LogRecord.SetCategoryName(FName("LogCook"));
			LogRecord.SetVerbosity(ELogVerbosity::Warning);
			LogRecord.SetTime(UE::FLogTime::FromUtcTime(Time));
			LogRecord.SetFormat(UTF8TEXT("Message {Value}"));
			LogRecord.SetFields(FieldsWriter.Save().AsObject());
			LogRecord.SetFile("CookLogPrivate.cpp");
			LogRecord.SetLine(1);
			LogRecord.SetTextNamespace(TEXT(""));
			LogRecord.SetTextKey(TEXT(""));
			FReplicatedLogData LogData;
			FLogHandler::Marshal(LogData, LogRecord);
			return LogData;
		};
	auto HashSerialized = [](const FReplicatedLogData& LogData)
		{
			FCbWriter Writer;
			Writer << LogData;
			return Writer.Save().GetRangeHash();
		};

	auto CountFields = [](const FReplicatedLogData& LogData)
		{
			return LogData.LogDataVariant.Get<FCbObject>()["S"].AsArrayView().Num();
		};

	FReplicatedLogData First = MakeStructuredLog(FDateTime(2001, 2, 3));
	FReplicatedLogData Second = MakeStructuredLog(FDateTime(2004, 5, 6));
	const uint64 NumFieldsAsLogged = CountFields(First);
	TestFalse(TEXT("Records logged at different times differ"), HashSerialized(First) == HashSerialized(Second));
	ClearTimeForStorage(First);
	ClearTimeForStorage(Second);
	TestTrue(TEXT("Stored records logged at different times are identical"),
		HashSerialized(First) == HashSerialized(Second));

	int32 FieldIndex = 0;
	bool bHasNoTime = false;
	for (FCbFieldView Field : First.LogDataVariant.Get<FCbObject>()["S"])
	{
		if (FieldIndex++ == StructuredLogTimeFieldIndex)
		{
			bHasNoTime = Field.IsDateTime() && Field.AsDateTimeTicks() == StructuredLogNoTimeTicks;
		}
	}
	TestTrue(TEXT("A stored record keeps every field"), CountFields(First) == NumFieldsAsLogged);
	TestTrue(TEXT("The time of a stored record is a date with no ticks"), bHasNoTime);

	FReplicatedLogData Unstructured;
	Unstructured.LogDataVariant.Emplace<FReplicatedLogData::FUnstructuredLogData>();
	FReplicatedLogData::FUnstructuredLogData& UnstructuredLogData
		= Unstructured.LogDataVariant.Get<FReplicatedLogData::FUnstructuredLogData>();
	UnstructuredLogData.Message = TEXT("Message");
	UnstructuredLogData.Category = FName("LogCook");
	UnstructuredLogData.Verbosity = ELogVerbosity::Warning;
	const FIoHash UnstructuredBefore = HashSerialized(Unstructured);
	ClearTimeForStorage(Unstructured);
	TestTrue(TEXT("An unstructured record is stored as it was logged"),
		UnstructuredBefore == HashSerialized(Unstructured));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && UE_WITH_PACKAGE_ACCESS_TRACKING