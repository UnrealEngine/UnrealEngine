// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Curves/CurveJson.h"
#include "Curves/CurveBase.h"
#include "JsonObjectConverter.h"

void ImportCurveFromJSONString(UCurveBase& Curve, const FString& InString, TArray<FString>& OutProblems)
{
	TSharedPtr<FJsonObject> JsonObject;
	{
		const TSharedRef<TJsonReader<TCHAR>> JsonReader = TJsonReaderFactory<TCHAR>::Create(InString);
		if (!FJsonSerializer::Deserialize(JsonReader, JsonObject) || !JsonObject.IsValid())
		{
			OutProblems.Add(FString::Printf(TEXT("Failed to parse the JSON data. Error: %s"), *JsonReader->GetErrorMessage()));
			return;
		}
	}

	UClass* CurveClass = Curve.GetClass();

	const TSharedRef<FJsonObject> BackupJSONObject = MakeShared<FJsonObject>();
	if (!FJsonObjectConverter::UStructToJsonAttributes(CurveClass, &Curve, BackupJSONObject))
	{
		OutProblems.Add(FString::Printf(TEXT("Failed to backup existing data before import.")));
		return;
	}

	if (!FJsonObjectConverter::JsonAttributesToUStruct(JsonObject->Values, CurveClass, &Curve, 0, CPF_Deprecated | CPF_Transient, true))
	{
		// Rollback any changes made during import with the backup
		FJsonObjectConverter::JsonAttributesToUStruct(BackupJSONObject->Values, CurveClass, &Curve, 0, CPF_Deprecated | CPF_Transient, true);

		OutProblems.Add(FString::Printf(TEXT("Failed to import JSON data. Check logs for details.")));
		return;
	}

	Curve.Modify(true);
}

FString ExportCurveAsJSONString(const UCurveBase& Curve)
{
	FString Result;
	const TSharedRef<FJsonObject> JSONObject = MakeShared<FJsonObject>();
	if (FJsonObjectConverter::UStructToJsonAttributes(Curve.GetClass(), &Curve, JSONObject, 0, CPF_Deprecated | CPF_Transient))
	{
		const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> JsonWriter = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Result);
		FJsonSerializer::Serialize(JSONObject, JsonWriter);
	}
	return Result;
}
