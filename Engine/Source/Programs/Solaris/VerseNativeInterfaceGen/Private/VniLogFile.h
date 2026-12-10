// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "uLang/Common/Text/UTF8String.h"
#include <stdio.h> // for FILE

/**
 * Convenience structure specifically tailored to writing log file output for
 * the VNI process. 
 *
 * Added as a debug mechanism to help devs understand what happens when VNI 
 * fails for non-dev users.
 *
 * Only works when the process is ran with the -log argument (otherwise this
 * will consume log messages without outputting them).
 */
class FVniLog
{
public:
	static FVniLog& Get();
	
	FVniLog(FVniLog&& Rhs);
	~FVniLog();

	bool IsOpen();

	template<typename... FmtArgs>
	void LogMsgf(const char* Fmt, FmtArgs&&... Args);

	template<typename... FmtArgs>
	void LogErrf(const char* Fmt, FmtArgs&&... Args);

private:
	FVniLog() {} // null log
	FVniLog(const uLang::CUTF8String& FilePath);

	bool Open(const uLang::CUTF8String& LogFilePath);
	void Close();

	FILE* LogStream = nullptr;
	uLang::CUTF8String FilePath;
	bool bHasError = false;
};

template<typename... FmtArgs>
void FVniLog::LogMsgf(const char* Fmt, FmtArgs&&... Args)
{
	if (LogStream)
	{
		fprintf(LogStream, Fmt, Args...);
		fputs("\n", LogStream);
	}
}

template<typename... FmtArgs>
void FVniLog::LogErrf(const char* Fmt, FmtArgs&&... Args)
{
	LogMsgf(Fmt, Args...);
	bHasError = true;
}