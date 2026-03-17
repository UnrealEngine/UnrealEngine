// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"
#include "Logging/SubmitToolLog.h"
#include "SOutputLog.h"

class FSubmitToolOutputLogHistory : public FOutputDevice
{
public:
	FSubmitToolOutputLogHistory()
	{
		GLog->AddOutputDevice(this);
	}

	virtual ~FSubmitToolOutputLogHistory()
	{
		if (GLog != nullptr)
		{
			GLog->RemoveOutputDevice(this);
		}
	}

	FSubmitToolOutputLogHistory(const FSubmitToolOutputLogHistory&) = delete;
	FSubmitToolOutputLogHistory(FSubmitToolOutputLogHistory&&) = delete;

	const TArray<TSharedPtr<FOutputLogMessage>>& GetMessages() const
	{
		return Messages;
	}

private:
	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		// this log history is meant to be short lived, its purpose is to store messages before the UI widget is created
		if (Messages.Num() < 2000)
		{
			SOutputLog::CreateLogMessages(V, Verbosity, Category, Messages);
		}
		else
		{
			GLog->RemoveOutputDevice(this);
			UE_LOG(LogSubmitToolDebug, Error, TEXT("Output log history went over 2000 messages, unregistering"));
		}
	}

	TArray<TSharedPtr<FOutputLogMessage>> Messages;
};
