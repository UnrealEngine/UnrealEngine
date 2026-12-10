// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VniLogFile.h"
#include "VniManifest.h"

#include "uLang/Common/Misc/Optional.h"
#include "uLang/Toolchain/CommandLine.h"
#include "uLang/HostServices/CmdLineUtils.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/HostServices/FileSystem.h"

#include <stdio.h> // for FILENAME_MAX
#include <fstream> // for timestamp files 
#include <iomanip> // std::get_time
#include <ctime>   // struct std::tm

// Disable MSVC warnings about localtime/fopen being unsafe (C4996).
#ifdef _MSC_VER
#pragma warning(disable: 4996)
#endif

namespace VniLogFile_Impl
{
	uLang::TOptional<FVniLog> GVniLog;

	static int MaxNumBackupLogs = 30;

	static uLang::CUTF8String BuildLogFilePath();
	static uLang::CUTF8String TimeToString(const std::time_t& EpochTime);
	static void BackupLogFile(const uLang::CUTF8String& LogFilePath, const uLang::CUTF8String& TimeStr);
}

static uLang::CUTF8String VniLogFile_Impl::BuildLogFilePath()
{
	using namespace uLang;
	using namespace uLang::FilePathUtils;

	CUTF8String RootDir;
	CUTF8StringBuilder LogFileName;

	if (CommandLine::Get()._Tokens.Num() > 0)
	{
		CUTF8StringView ProjectDir, ProjectFileName, ProjectName, ProjectExt;
		SplitPath(CommandLine::Get()._Tokens[0], ProjectDir, ProjectFileName);
		SplitFileName(ProjectFileName, ProjectName, ProjectExt);

		RootDir = ProjectDir;

		LogFileName.Append(ProjectName);
		LogFileName.Append("-VNI.log");
	}
	else
	{
		RootDir = ".";
		LogFileName.Append("VNI.log");
	}

	CUTF8String LogsDir = CombinePaths(RootDir, "Saved");

	CFileSystem FileSystem;
	FileSystem.CreateDirectory(LogsDir.AsCString());
	LogsDir = CombinePaths(LogsDir, "Logs");
	FileSystem.CreateDirectory(LogsDir.AsCString());

	return CombinePaths(LogsDir, LogFileName);
}

static uLang::CUTF8String VniLogFile_Impl::TimeToString(const std::time_t& EpochTime)
{
	char StrBuffer[FILENAME_MAX];
	std::strftime(StrBuffer, FILENAME_MAX, "%Y.%m.%d-%H.%M.%S", std::localtime(&EpochTime));

	return uLang::CUTF8String(StrBuffer);
}

static void VniLogFile_Impl::BackupLogFile(const uLang::CUTF8String& LogFilePath, const uLang::CUTF8String& TimeStr)
{
	using namespace uLang;
	using namespace uLang::FilePathUtils;

	std::ifstream LogFile(LogFilePath.AsCString());
	if (LogFile.fail())
	{
		// Nothing to backup
		return;
	}

	CUTF8StringView LogDir, LogFileName, LogName, LogExt;
	SplitPath(LogFilePath, LogDir, LogFileName);
	SplitFileName(LogFileName, LogName, LogExt);
	CUTF8String LogDirStr(LogDir);

	CUTF8StringBuilder BackupFileName;
	BackupFileName.Append(LogName);
	BackupFileName.Append("-backup-");

	uLang::TArray<CUTF8String> ExistingBackups;
	CFileSystem FileSystem;
	FileSystem.IterateDirectory(LogDirStr.AsCString(), /*bRecursive =*/false, [&BackupFileName, &ExistingBackups](const char* FileName, const char* DirPath, bool bIsDirectory)
		{
			if (!bIsDirectory && std::memcmp(FileName, BackupFileName.AsCString(), BackupFileName.ByteLen()) == 0)
			{
				ExistingBackups.Add(FileName);
			}
			return true; // Continue iterating the directory.
		});

	if (ExistingBackups.Num() >= MaxNumBackupLogs)
	{
		// Sort oldest-to-newest
		ExistingBackups.Sort([](const CUTF8String& Lhs, const CUTF8String& Rhs)
			{
				return std::strcmp(Lhs.AsCString(), Rhs.AsCString()) < 0;
			});

		// Delete older entries to make room
		for (int32_t FileIndex = 0; FileIndex < ExistingBackups.Num() - MaxNumBackupLogs + 1; ++FileIndex)
		{
			CUTF8String OldBackupPath = CombinePaths(LogDirStr, ExistingBackups[FileIndex]);
			FileSystem.DeleteFile(OldBackupPath.AsCString());
		}
	}

	BackupFileName.AppendFormat("%s%s", TimeStr.AsCString(), (const char*)LogExt._Begin);
	CUTF8String BackupPath = CombinePaths(LogDirStr, BackupFileName);

	std::ofstream BackupFile(BackupPath.AsCString());
	BackupFile << LogFile.rdbuf();
	BackupFile.close();
	LogFile.close();
}

/* FVniLog
 *****************************************************************************/

FVniLog& FVniLog::Get()
{
	using namespace uLang;
	using namespace VniLogFile_Impl;

	if (!GVniLog)
	{
		for (const CUTF8String& CmdSwitch : CommandLine::Get()._Switches)
		{
			CUTF8StringView SwitchValue;
			if (CmdLineUtils::ParseSwitchValue(CmdSwitch, "log", SwitchValue))
			{
				GVniLog.Emplace( MoveIfPossible(FVniLog(VniLogFile_Impl::BuildLogFilePath())) );
				break;
			}
		}

		if (!GVniLog.IsSet())
		{
			GVniLog.Emplace( MoveIfPossible(FVniLog()) );
		}
	}

	return *GVniLog;
}

FVniLog::FVniLog(FVniLog&& Rhs)
{
	LogStream = Rhs.LogStream;
	Rhs.LogStream = nullptr;

	FilePath = uLang::Move(Rhs.FilePath);
	bHasError = Rhs.bHasError;
}

FVniLog::~FVniLog()
{
	Close();
}

FVniLog::FVniLog(const uLang::CUTF8String& FilePath)
{
	Open(FilePath);
}

bool FVniLog::Open(const uLang::CUTF8String& LogFilePath)
{
	Close();

	uLang::CUTF8String TimeStr = VniLogFile_Impl::TimeToString(std::time(nullptr));
	VniLogFile_Impl::BackupLogFile(LogFilePath, TimeStr);

	if (!LogStream)
	{
		FilePath = LogFilePath;
		LogStream = fopen(FilePath.AsCString(), "w");

		LogMsgf("Command-line: %s", uLang::CommandLine::Get()._Unparsed.AsCString());
		LogMsgf("Date-Time:    %s", TimeStr.AsCString());
	}
	return (LogStream != nullptr);
}

bool FVniLog::IsOpen()
{
	return (LogStream != nullptr);
}

void FVniLog::Close()
{
	if (LogStream)
	{
		fclose(LogStream);
		LogStream = nullptr;

		if (bHasError)
		{
			fprintf(stderr, "ERROR: VNI encountered unexpected errors. Please see the log file for more detail: '%s'.", FilePath.AsCString());
		}

		bHasError = false;
		FilePath.Empty();
	}
}