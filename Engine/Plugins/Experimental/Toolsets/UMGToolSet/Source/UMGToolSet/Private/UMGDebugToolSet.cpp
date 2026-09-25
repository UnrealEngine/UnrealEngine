// Copyright Epic Games, Inc. All Rights Reserved.

#include "UMGDebugToolSet.h"

#include "Debugging/SWidgetLifetimeLogWindow.h"
#include "Debugging/WidgetLifetimeRecorder.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Kismet/KismetSystemLibrary.h"
#include "WidgetLifetimeEventTypeNames.h"
#include "Widgets/Docking/SDockTab.h"

static_assert(UE_WITH_UMG_DEBUGGING,
	"UMGDebugToolSet drives UE::UMG::Debugging::FWidgetLifetimeRecorder, which is compiled out of non-editor Shipping and Test builds. "
	"The module is editor-only, so this should never fire.");

void UUMGDebugToolSet::StartWidgetLifetimeLogging(int32 BufferSize, bool bCaptureInvalidations)
{
	if (BufferSize < UE::UMG::Debugging::FWidgetLifetimeRecorder::MinBufferSize || BufferSize > UE::UMG::Debugging::FWidgetLifetimeRecorder::MaxBufferSize)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("StartWidgetLifetimeLogging: BufferSize must be between %d and %d events, got %d."),
			UE::UMG::Debugging::FWidgetLifetimeRecorder::MinBufferSize, UE::UMG::Debugging::FWidgetLifetimeRecorder::MaxBufferSize, BufferSize));
		return;
	}

	UE::UMG::Debugging::FWidgetLifetimeRecorder::Get().Start(BufferSize, bCaptureInvalidations);
}

void UUMGDebugToolSet::StopWidgetLifetimeLogging()
{
	UE::UMG::Debugging::FWidgetLifetimeRecorder::Get().Stop();
}

void UUMGDebugToolSet::ClearWidgetLifetimeLog()
{
	UE::UMG::Debugging::FWidgetLifetimeRecorder::Get().Clear();
}

FUMGWidgetLifetimeLogStatus UUMGDebugToolSet::GetWidgetLifetimeLogStatus()
{
	return UE::UMG::Debugging::FWidgetLifetimeRecorder::Get().GetStatus();
}

TArray<FUMGWidgetLifetimeEvent> UUMGDebugToolSet::GetWidgetLifetimeEvents(const FString& NameFilter, const FString& ClassFilter, const FString& EventTypeFilter, int32 MaxCount, int32 PlayerFilter)
{
	EUMGWidgetLifetimeEventType WantedEventType = EUMGWidgetLifetimeEventType::Constructed;
	const bool bFilterByEventType = !EventTypeFilter.IsEmpty();
	if (bFilterByEventType && !UE::UMGToolSet::TryParseWidgetLifetimeEventType(*EventTypeFilter, WantedEventType))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetWidgetLifetimeEvents: EventTypeFilter must be %s, or empty, got '%s'."),
			*UE::UMGToolSet::JoinLifetimeEventTypeNames(TEXT(", ")), *EventTypeFilter));
		return {};
	}

	TArray<FUMGWidgetLifetimeEvent> Result;
	UE::UMG::Debugging::FWidgetLifetimeRecorder::Get().ForEachEventNewestFirst(
		[&Result, &NameFilter, &ClassFilter, bFilterByEventType, WantedEventType, MaxCount, PlayerFilter](const FUMGWidgetLifetimeEvent& Event)
		{
			if (bFilterByEventType && Event.EventType != WantedEventType)
			{
				return true;
			}
			if (PlayerFilter >= 0 && Event.PlayerIndex != PlayerFilter)
			{
				return true;
			}
			if (!NameFilter.IsEmpty() && !Event.WidgetName.Contains(NameFilter, ESearchCase::IgnoreCase))
			{
				return true;
			}
			if (!ClassFilter.IsEmpty() && !Event.ClassName.Contains(ClassFilter, ESearchCase::IgnoreCase))
			{
				return true;
			}
			Result.Add(Event);
			return MaxCount <= 0 || Result.Num() < MaxCount;
		});

	return Result;
}

bool UUMGDebugToolSet::ShowWidgetLifetimeLogWindow()
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->TryInvokeTab(FTabId(UE::UMGEditor::WidgetLifetimeLogTabId));
	return Tab.IsValid();
}
