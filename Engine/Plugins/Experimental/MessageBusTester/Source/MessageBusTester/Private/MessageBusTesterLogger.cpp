// Copyright Epic Games, Inc. All Rights Reserved.

#include "MessageBusTesterLogger.h"


void FMessageBusTesterLogger::Log(const FName& TesterName, FString&& InLogMessage, EMessageSeverity::Type Verbosity /* = EMessageSeverity::Info */)
{
	TSharedPtr<FMessageBusTesterLogEntry> NewEntry = MakeShared<FMessageBusTesterLogEntry>(TesterName, MoveTemp(InLogMessage), Verbosity);
	Entries.Add(NewEntry);
	OnMessageBusTesterNewLogReceived().Broadcast(NewEntry.ToSharedRef());
}

void FMessageBusTesterLogger::ClearLog()
{
	Entries.Empty();
	OnMessageBusTesterLogCleared().Broadcast();
}
