// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HeadlessEventStream.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Logging/SubmitToolLog.h"
#include "Misc/DateTime.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

FHeadlessEventStream::FHeadlessEventStream(const FString& InPath)
{
	if (!InPath.IsEmpty())
	{
		Writer.Reset(IFileManager::Get().CreateFileWriter(*InPath, FILEWRITE_AllowRead));
		if (!Writer.IsValid())
		{
			UE_LOGF(LogSubmitTool, Error, "Headless: could not open events file '%ls'.", *InPath);
			bOpenFailed = true;
		}
	}
}

void FHeadlessEventStream::Emit(const TSharedRef<FJsonObject>& Event)
{
	if (!Writer.IsValid())
	{
		return;
	}
	// Monotonic, gap-free sequence stamped at emit time: lets a consumer order events, detect a
	// truncated stream, and dedup on replay without relying on timestamps (which can tie).
	Event->SetNumberField(TEXT("seq"), static_cast<double>(Sequence++));
	FString Line;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> JsonWriter =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
	FJsonSerializer::Serialize(Event, JsonWriter);
	Line.AppendChar(TEXT('\n'));
	const auto Utf8 = StringCast<UTF8CHAR>(*Line);
	Writer->Serialize(const_cast<UTF8CHAR*>(Utf8.Get()), Utf8.Length());
	Writer->Flush();
}

TSharedRef<FJsonObject> FHeadlessEventStream::MakeEvent(const TCHAR* Type)
{
	TSharedRef<FJsonObject> Event = MakeShared<FJsonObject>();
	Event->SetStringField(TEXT("event"), Type);
	Event->SetStringField(TEXT("utc"), FDateTime::UtcNow().ToIso8601());
	return Event;
}
