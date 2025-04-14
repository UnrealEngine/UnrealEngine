// Copyright Epic Games, Inc. All Rights Reserved.

#include "CookOnTheSide/CookLog.h"

#include "Cooker/CookLogPrivate.h"

#include "Containers/AnsiString.h"
#include "CoreGlobals.h"
#include "Logging/StructuredLog.h"
#include "Logging/StructuredLogFormat.h"
#include "Misc/AssertionMacros.h"
#include "Misc/DateTime.h"
#include "Misc/FeedbackContext.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/CompactBinarySerialization.h"

DEFINE_LOG_CATEGORY(LogCook);
DEFINE_LOG_CATEGORY(LogCookStats);
DEFINE_LOG_CATEGORY(LogCookList);

FName LogCookName(TEXT("LogCook"));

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

void FLogRecordSerializationContext::Serialize(FReplicatedLogData& OutData, const TCHAR* V,
	ELogVerbosity::Type Verbosity, const FName& Category)
{
	OutData.LogDataVariant.Emplace<FReplicatedLogData::FUnstructuredLogData>();
	FReplicatedLogData::FUnstructuredLogData& OutVal
		= OutData.LogDataVariant.Get<FReplicatedLogData::FUnstructuredLogData>();
	OutVal.Message = V;
	OutVal.Category = Category;
	OutVal.Verbosity = Verbosity;
}

void FLogRecordSerializationContext::Serialize(FReplicatedLogData& OutData, const TCHAR* V,
	ELogVerbosity::Type Verbosity, const FName& Category, const double Time)
{
	Serialize(OutData, V, Verbosity, Category);
}

void FLogRecordSerializationContext::Serialize(FReplicatedLogData& OutData, const FLogRecord& LogRecord)
{
	FCbWriter Writer;
	Writer.BeginObject();
	Writer << "S";
	Serialize(Writer, LogRecord);
	Writer.EndObject();
	FCbObject Object = Writer.Save().AsObject();
	OutData.LogDataVariant.Emplace<FCbObject>(MoveTemp(Object));
}

FCbWriter& FLogRecordSerializationContext::Serialize(FCbWriter& Writer, const FLogRecord& LogRecord)
{
	Writer.BeginArray();
	Writer << LogRecord.GetCategory();
	Writer << static_cast<uint8>(LogRecord.GetVerbosity());
	Writer << LogRecord.GetTime().GetUtcTime();
	Writer << LogRecord.GetFormat();
	Writer << LogRecord.GetFields();
	Writer << LogRecord.GetFile();
	Writer << LogRecord.GetLine();
	Writer << LogRecord.GetTextNamespace();
	Writer << LogRecord.GetTextKey();
	Writer.EndArray();
	return Writer;
}

void FLogRecordSerializationContext::DeserializeAndLog(const FReplicatedLogData& LogData,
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

		FMsg::Logf(__FILE__, __LINE__, UnStructuredLogData->Category, UnStructuredLogData->Verbosity,
			TEXT("%s"), **SerializedString);
	}
	else if (const FCbObject* StructuredLogObject = LogData.LogDataVariant.TryGet<FCbObject>())
	{
		FLogRecord LogRecord;
		if (Deserialize((*StructuredLogObject)["S"], LogRecord, MessagePassesFilter, TryTransformMessage))
		{
			FOutputDevice* LogOverride = nullptr;
			switch (LogRecord.GetVerbosity())
			{
			case ELogVerbosity::Error:
			case ELogVerbosity::Warning:
			case ELogVerbosity::Display:
			case ELogVerbosity::SetColor:
				LogOverride = GWarn;
				break;
			default:
				break;
			}
			if (LogOverride)
			{
				LogOverride->SerializeRecord(LogRecord);
			}
			else
			{
				GLog->SerializeRecord(LogRecord);
			}
		}
	}
	else
	{
		checkNoEntry();
	}

}
bool FLogRecordSerializationContext::Deserialize(FCbFieldView Field, FLogRecord& OutLogRecord,
	TFunctionRef<bool(FName, const FString&)> MessagePassesFilter,
	TFunctionRef<bool(const FString&, FString&)> TryTransformMessage)
{
	bool bOk = true;
	FCbFieldViewIterator It = Field.CreateViewIterator();
	FName Category;
	if (LoadFromCompactBinary(*It++, Category))
	{
		OutLogRecord.SetCategory(Category);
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
		OutLogRecord.SetTime(FLogTime::FromUtcTime(Time));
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
		FString& FormatString = StringTable.AddDefaulted_GetRef();
		FormatString = MoveTemp(SerializedString);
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
		FAnsiString& FileString = AnsiStringTable.AddDefaulted_GetRef();
		FileString = FileStringBuilder.ToString();
		OutLogRecord.SetFile(*FileString);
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
		FLogTemplate* LogTemplate = CreateLogTemplate(OutLogRecord.GetTextNamespace(), OutLogRecord.GetTextKey(), OutLogRecord.GetFormat());
		TemplateTable.Add(LogTemplate);
		OutLogRecord.SetTemplate(LogTemplate);
	}
	else
	{
		FLogTemplate* LogTemplate = CreateLogTemplate(OutLogRecord.GetFormat());
		TemplateTable.Add(LogTemplate);
		OutLogRecord.SetTemplate(LogTemplate);
	}

	return bOk;
}

void FLogRecordSerializationContext::ConditionalFlush()
{
	// Flush if the tables in the serialization context have exceeded 100 entries
	const int32 TableSizeToFlushAt = 100;
	if ((StringTable.Num() > TableSizeToFlushAt)
		|| (AnsiStringTable.Num() > TableSizeToFlushAt)
		|| (TemplateTable.Num() > TableSizeToFlushAt))
	{
		Flush();
	}
}

void FLogRecordSerializationContext::Flush()
{
	if (!StringTable.IsEmpty() || !AnsiStringTable.IsEmpty() || !TemplateTable.IsEmpty())
	{
		// NOTE: We only call FlushThreadedLogs on GLog even though we might serialize structured logs via GLog or GWarn.
		// GWarn is an output device, but GLog is a an output redirector, and only the redirector has/needs FlushThreadedLogs.
		// Output devices are expected to not use any pointer on a structured log record after completion of the SerializeRecord call.
		GLog->FlushThreadedLogs();
	}
	for (FLogTemplate* LogTemplate : TemplateTable)
	{
		DestroyLogTemplate(LogTemplate);
	}

	StringTable.Empty();
	AnsiStringTable.Empty();
	TemplateTable.Empty();
}

} // namespace UE::Cook