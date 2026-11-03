// Copyright Epic Games, Inc. All Rights Reserved.

#include "WFToolsetWaitAsyncResult.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Internationalization/Internationalization.h"
#include "JsonObjectConverter.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "WFModule.h"
#include "WFToolsetLog.h"
#include "WFToolsetTypes.h"

#define LOCTEXT_NAMESPACE "WFToolsetWaitAsyncResult"

namespace UE::WidgetFinderToolset::Private
{
	// Interval to check if a task was canceled to unregister the observer
	constexpr float CancellationPollIntervalSeconds = 0.5f;
}

void UWidgetFinderWaitAsyncResult::Complete(const FWidgetFinderWaitResponse& Response)
{
	const TSharedRef<FJsonObject> JsonObject = MakeShared<FJsonObject>();
	if (!FJsonObjectConverter::UStructToJsonObject(FWidgetFinderWaitResponse::StaticStruct(), &Response, JsonObject))
	{
		UE_LOGF(LogWidgetFinderToolset, Warning, "Failed to serialize FWidgetFinderWaitResponse, so WaitForQuery returns an incomplete result.");
	}
	SetValue(MakeShared<FJsonValueObject>(JsonObject));
}

void UWidgetFinderWaitAsyncResult::WatchForCancellation(int32 InObserverId)
{
	using namespace UE::WidgetFinderToolset::Private;

	// Wait could be completed synchronously
	if (InObserverId == INDEX_NONE || bIsComplete || CancellationTickerHandle.IsValid())
	{
		return;
	}

	ObserverId = InObserverId;
	CancellationTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UWidgetFinderWaitAsyncResult::TickCancellation),
		CancellationPollIntervalSeconds);
}

bool UWidgetFinderWaitAsyncResult::TickCancellation(float /*DeltaTime*/)
{
	using namespace UE::WidgetFinder;

	// Task is already finished, observer is gone, no need to check for cancellation
	if (bIsComplete)
	{
		CancellationTickerHandle.Reset();
		ObserverId = INDEX_NONE;
		return false;
	}

	if (!IsCanceled())
	{
		// Continue to tick
		return true;
	}

	// The observer delegate holds a strong reference keeping 'this' alive, and dropping the observer drops that reference too.
	static const FText WaitCancelledText = LOCTEXT("WaitCancelled", "The Widget Finder wait was cancelled.");
	SetError(WaitCancelledText.ToString());
	FWidgetFinderModule::Get().UnregisterQueryObserver(ObserverId);

	UE_LOGF(LogWidgetFinderToolset, Warning, "Tool call cancelled: The Widget Finder wait was aborted.");

	ObserverId = INDEX_NONE;
	CancellationTickerHandle.Reset();
	return false;
}

TSharedRef<FJsonObject> UWidgetFinderWaitAsyncResult::MakeJsonSchema() const
{
	// The same struct Complete() serializes, so schema and value share same fields.
	const TSharedPtr<FJsonObject> Schema = FJsonSchemaGenerator::UStructToJsonSchemaObject(FWidgetFinderWaitResponse::StaticStruct());
	if (!Schema.IsValid())
	{
		UE_LOGF(LogWidgetFinderToolset, Warning, "Failed to generate the WaitForQuery JSON schema from FWidgetFinderWaitResponse.");
		return MakeShared<FJsonObject>();
	}
	return Schema.ToSharedRef();
}

#undef LOCTEXT_NAMESPACE
