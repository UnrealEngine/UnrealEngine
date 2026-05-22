// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/Defines.h"
#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Logging/StructuredLog.h"
#include "Misc/FeedbackContext.h"

// A helper class that for the lifetime of the object, intercepts and records UE_LOG/LOGF/LOGFMT warnings.
class FCaptureWarningContext : private FFeedbackContext
{
public:
	FCaptureWarningContext() : OldContext(GWarn) { GWarn = this; }
	~FCaptureWarningContext() { GWarn = OldContext; }

	AUTORTFM_OPEN void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (Verbosity == ELogVerbosity::Warning)
		{
			Warnings.Emplace(V);
		}
		else
		{
			OldContext->Serialize(V, Verbosity, Category);
		}
	}

	AUTORTFM_OPEN void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time) override
	{
		if (Verbosity == ELogVerbosity::Warning)
		{
			Warnings.Emplace(V);
		}
		else
		{
			OldContext->Serialize(V, Verbosity, Category, Time);
		}
	}

	AUTORTFM_OPEN void SerializeRecord(const UE::FLogRecord& Record) override
	{
		if (Record.GetVerbosity() == ELogVerbosity::Warning)
		{
			// Skip FFeedbackContext and allow the base impl to turn the record into a string so we can store it
			FOutputDevice::SerializeRecord(Record);
		}
		else
		{
			OldContext->SerializeRecord(Record);
		}
	}

	AUTORTFM_OPEN const TArray<FString>& GetWarnings() const
	{
		return Warnings;
	}

	AUTORTFM_OPEN bool HasWarning(FStringView Expected) const
	{
		for (const FString& Warning : Warnings)
		{
			if (FStringView(Warning).Equals(Expected, ESearchCase::CaseSensitive))
			{
				return true;
			}
		}
		return false;
	}

	AUTORTFM_OPEN bool HasWarningSubstring(FStringView Substr) const
	{
		for (const FString& Warning : Warnings)
		{
			if (FStringView(Warning).Contains(Substr, ESearchCase::CaseSensitive))
			{
				return true;
			}
		}
		return false;
	}

private:
	FCaptureWarningContext(const FCaptureWarningContext&) = delete;
	FCaptureWarningContext& operator = (const FCaptureWarningContext&) = delete;

	FFeedbackContext* OldContext = nullptr;
	TArray<FString> Warnings;
};
