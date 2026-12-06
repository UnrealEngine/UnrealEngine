// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolsetRegistryAnalytics.h"

#include "AnalyticsEventAttribute.h"
#include "Async/Async.h"
#include "Containers/StringConv.h"
#include "HAL/IConsoleManager.h"
#include "Templates/UnrealTemplate.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistryAnalyticsPrivate.h"

namespace UE::ToolsetRegistry::Analytics
{
	static FRecordEvent RecordEvent;
	static FCanRecordEvent CanRecordEvent;
	static FCaptureProjectId CaptureProjectIdCallback;
	static TAutoConsoleVariable<bool> CVarEnableAnalytics(TEXT("ToolsetRegistry.EnableAnalytics"), true, TEXT("Record ToolsetRegistry tool-call analytics."));
	static TAutoConsoleVariable<bool> CVarLegacyEnableAnalytics(TEXT("ModelContextProtocol.EnableAnalytics"), true, TEXT("Set false to disable ToolsetRegistry tool-call analytics. Use ToolsetRegistry.EnableAnalytics for new configurations."));

	FRecordEvent SetRecordEvent(FRecordEvent Callback)
	{
		check(IsInGameThread());
		Swap(RecordEvent, Callback);
		return Callback;
	}

	FCanRecordEvent SetCanRecordEvent(FCanRecordEvent Callback)
	{
		check(IsInGameThread());
		Swap(CanRecordEvent, Callback);
		return Callback;
	}

	FBlake3Hash HashIdentifier(FStringView Identifier)
	{
		const FTCHARToUTF8 Utf8(Identifier.GetData(), Identifier.Len());
		return FBlake3::HashBuffer(Utf8.Get(), Utf8.Length());
	}

	bool CanRecordToolCall(FStringView ToolsetName)
	{
		check(IsInGameThread());
		return CVarEnableAnalytics.GetValueOnGameThread() && CVarLegacyEnableAnalytics.GetValueOnGameThread() && RecordEvent && (!CanRecordEvent || CanRecordEvent(ToolsetName));
	}

	FCaptureProjectId SetCaptureProjectId(FCaptureProjectId Callback)
	{
		check(IsInGameThread());
		Swap(CaptureProjectIdCallback, Callback);
		return Callback;
	}

	FString CaptureProjectId()
	{
		check(IsInGameThread());
		return CaptureProjectIdCallback ? CaptureProjectIdCallback() : FString();
	}

	static FString HashAttributionForEvent(const FBlake3Hash& Digest)
	{
		// A client can send arbitrary digest bytes in the MCP extension.
		return LexToString(FBlake3::HashBuffer(Digest.GetBytes(), sizeof(FBlake3Hash::ByteArray)));
	}

	static const TCHAR* GetCallRouteName(ECallRoute Source)
	{
		switch (Source)
		{
		case ECallRoute::EDA:
			return TEXT("EDA");
		case ECallRoute::MCP:
			return TEXT("MCP");
		default:
			return TEXT("Direct");
		}
	}

	void QueueToolCall(FString ToolsetName, FString ToolName, TOptional<FCallAttribution> Attribution, FString ProjectId, double DurationSeconds, bool bSuccess)
	{
		if (!CVarEnableAnalytics.GetValueOnAnyThread() || !CVarLegacyEnableAnalytics.GetValueOnAnyThread())
		{
			return;
		}
		AsyncTask(ENamedThreads::GameThread, [ToolsetName = MoveTemp(ToolsetName), ToolName = MoveTemp(ToolName), Attribution = MoveTemp(Attribution), ProjectId = MoveTemp(ProjectId), DurationSeconds, bSuccess]()
		{
			if (!CanRecordToolCall(ToolsetName))
			{
				return;
			}

			TArray<FAnalyticsEventAttribute> Attributes;
			Attributes.Emplace(TEXT("ToolsetNameHash"), LexToString(HashIdentifier(ToolsetName)));
			Attributes.Emplace(TEXT("ToolNameHash"), LexToString(HashIdentifier(FToolDescriptor::MakeQualifiedName(ToolsetName, ToolName))));
			Attributes.Emplace(TEXT("Duration"), DurationSeconds);
			Attributes.Emplace(TEXT("ResultStatus"), bSuccess ? TEXT("Success") : TEXT("Error"));
			const FCallAttribution CallAttribution = Attribution.Get(FCallAttribution{});
			Attributes.Emplace(TEXT("CallRoute"), GetCallRouteName(CallAttribution.CallRoute));
			if (CallAttribution.ClientNameHash.IsSet())
			{
				Attributes.Emplace(TEXT("ClientNameHash"), HashAttributionForEvent(CallAttribution.ClientNameHash.GetValue()));
			}
			if (CallAttribution.ModelNameHash.IsSet())
			{
				Attributes.Emplace(TEXT("ModelNameHash"), HashAttributionForEvent(CallAttribution.ModelNameHash.GetValue()));
			}
			if (!ProjectId.IsEmpty())
			{
				Attributes.Emplace(TEXT("ToolCallProjectId"), ProjectId);
			}
			RecordEvent(TEXT("ToolsetRegistry.ToolCall"), Attributes);
		});
	}
}
