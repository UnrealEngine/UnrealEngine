// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringFwd.h"
#include "Misc/OutputDevice.h"

class FCbFieldView;
class FCbWriter;

class FOutputDeviceStdOutput final : public FOutputDevice
{
public:
	CORE_API FOutputDeviceStdOutput();

	bool CanBeUsedOnAnyThread() const final { return true; }
	bool CanBeUsedOnPanicThread() const final { return true; }

	void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) final
	{
		Serialize(V, Verbosity, Category, -1.0);
	}

	void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time) final;
	void SerializeRecord(const UE::FLogRecord& Record) final;

private:
	void SerializeAsText(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time);
	void SerializeRecordAsText(const UE::FLogRecord& Record);

	template <typename CharType>
	void WriteLine(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time);

	void SerializeAsJson(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, double Time);

	static void AddMessage(FCbWriter& Writer, const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, bool bShowCategory, bool bShowVerbosity);
	static void AddFormat(FCbWriter& Writer, const TCHAR* Message, bool bShowCategory, bool bShowVerbosity);

	void SerializeRecordAsJson(const UE::FLogRecord& Record);

	static void AddMessage(FCbWriter& Writer, const UE::FLogRecord& Record, bool bShowCategory, bool bShowVerbosity);
	static void AddFormat(FCbWriter& Writer, const UE::FLogRecord& Record, bool bShowCategory, bool bShowVerbosity);

	void WriteAsJson(const FCbWriter& Writer);

	template <typename CharType>
	void WriteLine(const FCbFieldView& Field);

	void WriteLine(FUtf8StringBuilderBase& Line) const;
#if PLATFORM_WINDOWS || !(PLATFORM_TCHAR_IS_UTF8CHAR || PLATFORM_TCHAR_IS_CHAR16)
	void WriteLine(FWideStringBuilderBase& Line) const;
#endif

	static FAnsiStringView GetLevel(ELogVerbosity::Type Verbosity);

private:
	ELogVerbosity::Type AllowedLogVerbosity = ELogVerbosity::Display;
	bool bIsConsoleOutput = false;
	bool bIsJsonOutput = false;

#if PLATFORM_WINDOWS
	static bool IsStdoutAttachedToConsole();
#endif
};
