// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UbaHordeDemand.h"

namespace UbaHordeDemand
{
	// Sequence orders the session's reports; the session id is new for each manager, so it also names the writer
	inline FString BuildResourceNeedsBody(const FString& SessionId, const FString& Pool, const uba::DemandReport& Report, int64 Sequence)
	{
		const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("sessionId"), SessionId);
		Root->SetStringField(TEXT("pool"), Pool);
		const TSharedRef<FJsonObject> Needs = MakeShared<FJsonObject>();
		// Keys UnrealBuildTool uses; remaining is left out when unknown
		Needs->SetNumberField(TEXT("LogicalCores"), (double)Report.needed);
		Needs->SetNumberField(TEXT("LogicalCoresActive"), (double)Report.active);
		Needs->SetNumberField(TEXT("LogicalCoresQueued"), (double)Report.queued);
		if (Report.remaining >= 0)
		{
			Needs->SetNumberField(TEXT("LogicalCoresRemaining"), (double)Report.remaining);
		}
		Root->SetObjectField(TEXT("resourceNeeds"), Needs);
		Root->SetNumberField(TEXT("sequence"), (double)Sequence);
		Root->SetStringField(TEXT("writerId"), SessionId);

		FString Body;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Body);
		FJsonSerializer::Serialize(Root, Writer);
		return Body;
	}

	// Empty if Horde did not resolve a cluster
	inline FString ParseClusterId(int32 ResponseCode, const FString& Body)
	{
		if (ResponseCode < 200 || ResponseCode >= 300)
		{
			return FString();
		}
		TSharedPtr<FJsonObject> Json;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Body), Json) || !Json.IsValid())
		{
			return FString();
		}
		FString ClusterId;
		Json->TryGetStringField(TEXT("clusterId"), ClusterId);
		return ClusterId;
	}
}
