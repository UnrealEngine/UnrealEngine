// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ASDToolUtil.h"
#include "Commands/ASDToolCommands.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "IO/IoHash.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "S3/S3Client.h"

namespace ASDTool
{

bool TryReadJsonHash(const TSharedPtr<FJsonObject>& Object, const TCHAR* FieldName, FIoHash& OutHash)
{
	FString Value;
	return Object->HasTypedField<EJson::String>(FieldName)
		&& Object->TryGetStringField(FieldName, Value) && TryLexFromString(OutHash, FStringView(Value));
}

bool TryReadJsonUInt64(const TSharedPtr<FJsonObject>& Object, const TCHAR* FieldName, uint64& OutValue)
{
	FString Text;
	if (!Object->HasTypedField<EJson::String>(FieldName)
		|| !Object->TryGetStringField(FieldName, Text) || Text.IsEmpty())
	{
		return false;
	}

	uint64 Value = 0;
	for (const TCHAR Character : Text)
	{
		if (Character < TEXT('0') || Character > TEXT('9'))
		{
			return false;
		}
		const uint64 Digit = static_cast<uint64>(Character - TEXT('0'));
		if (Value > (MAX_uint64 - Digit) / 10)
		{
			return false;
		}
		Value = Value * 10 + Digit;
	}
	OutValue = Value;
	return true;
}

FString SanitizeCompileTempComponent(const FString& Component)
{
	FString Sanitized = Component;
	static constexpr TCHAR InvalidCharacters[] = TEXT("<>:\"/\\|?*");
	for (TCHAR& Character : Sanitized)
	{
		if (Character < 32 || FCString::Strchr(InvalidCharacters, Character) != nullptr)
		{
			Character = TEXT('_');
		}
	}
	Sanitized.TrimStartAndEndInline();
	while (Sanitized.EndsWith(TEXT(".")) || Sanitized.EndsWith(TEXT(" ")))
	{
		Sanitized.LeftChopInline(1);
	}
	return Sanitized.IsEmpty() ? TEXT("Unknown") : Sanitized;
}

FString MakeCompileJobTempDirectory(const FString& TempRoot, const FString& AdapterFamily, uint64 ABI, int32 JobIndex, const TCHAR* BackendName)
{
	return TempRoot
		/ SanitizeCompileTempComponent(AdapterFamily)
		/ FString::Printf(TEXT("abi_%llu"), (unsigned long long)ABI)
		/ FString::Printf(TEXT("job_%d"), JobIndex)
		/ BackendName;
}

FString MakePSDBGroupKey(const FString& AdapterFamily, uint64 ABI)
{
	return AdapterFamily + TEXT("|") + LexToString(ABI);
}

bool LoadS3Credentials(const FString& CredentialsFile, const FString& CredentialsProfile, const TCHAR* CommandLabel,
	UE::FS3ClientCredentials& OutCredentials)
{
	// FS3CredentialsProfileStore::FromFile ignores its error output and returns an empty store for
	// an unreadable file, so check the file separately to keep the two failures distinguishable.
	if (!IFileManager::Get().FileExists(*CredentialsFile))
	{
		UE_LOGF(LogASDTool, Error, "%ls: credentials file does not exist: %ls", CommandLabel, *CredentialsFile);
		return false;
	}

	const UE::FS3CredentialsProfileStore CredentialsStore = UE::FS3CredentialsProfileStore::FromFile(CredentialsFile);
	if (!CredentialsStore.TryGetCredentials(CredentialsProfile, OutCredentials))
	{
		UE_LOGF(LogASDTool, Error, "%ls: credentials file '%ls' has no profile '%ls'",
			CommandLabel, *CredentialsFile, *CredentialsProfile);
		return false;
	}

	return true;
}

// S3Client uses Key verbatim as the URL path, so encode logical keys at this ASD boundary.
FString EncodeS3ObjectKeyForUrl(const FString& Key)
{
	static constexpr TCHAR HexDigits[] = TEXT("0123456789ABCDEF");

	FTCHARToUTF8 Utf8Key(*Key);
	FString EncodedKey;
	EncodedKey.Reserve(Utf8Key.Length());

	for (int32 ByteIndex = 0; ByteIndex < Utf8Key.Length(); ++ByteIndex)
	{
		const uint8 Byte = static_cast<uint8>(Utf8Key.Get()[ByteIndex]);
		const bool bIsUnreserved = (Byte >= 'a' && Byte <= 'z') || (Byte >= 'A' && Byte <= 'Z')
			|| (Byte >= '0' && Byte <= '9') || Byte == '-' || Byte == '_' || Byte == '.' || Byte == '~';

		if (bIsUnreserved || Byte == '/')
		{
			EncodedKey.AppendChar(static_cast<TCHAR>(Byte));
		}
		else
		{
			EncodedKey.AppendChar(TEXT('%'));
			EncodedKey.AppendChar(HexDigits[Byte >> 4]);
			EncodedKey.AppendChar(HexDigits[Byte & 0x0F]);
		}
	}

	return EncodedKey;
}

bool ReadS3Object(UE::FS3Client& Client, const FString& Bucket, const FString& Key,
	FS3ObjectData& OutObject, FString& OutError)
{
	OutObject = FS3ObjectData();
	OutError.Reset();

	const UE::FS3GetObjectResponse Response = Client.GetObject(UE::FS3GetObjectRequest
	{
		.BucketName = Bucket,
		.Key        = EncodeS3ObjectKeyForUrl(Key)
	});
	if (!Response.IsOk())
	{
		TStringBuilder<512> ErrorMsg;
		Response.GetErrorResponse(ErrorMsg);
		OutError = ErrorMsg.ToString();
		return false;
	}

	OutObject.Body = Response.GetBody();
	OutObject.ETag = Response.GetETag();
	return true;
}

//--------------------------------------------------------------------------------------------------
// Process execution
//--------------------------------------------------------------------------------------------------

int32 RunProcess(const FString& ExePath, const FString& Args, FString& OutOutput, bool bLogOutput)
{
	if (!bLogOutput)
	{
		int32 ExitCode = -1;
		FString StdOut;
		FString StdErr;
		FPlatformProcess::ExecProcess(*ExePath, *Args, &ExitCode, &StdOut, &StdErr);
		OutOutput = StdOut;
		if (!StdErr.IsEmpty())
		{
			if (!OutOutput.IsEmpty()) OutOutput += TEXT("\n");
			OutOutput += StdErr;
		}
		return ExitCode;
	}

	// Streaming: use CreateProc with pipes so we can log output in real-time
	int32 ExitCode = -1;
	void* ReadPipe  = nullptr;
	void* WritePipe = nullptr;

	if (!FPlatformProcess::CreatePipe(ReadPipe, WritePipe))
	{
		UE_LOGF(LogASDTool, Error, "RunProcess: Failed to create pipe for '%ls'", *ExePath);
		return -1;
	}

	// NOTE: WritePipe is passed to CreateProc for the child's stdout and remains open in the parent
	// until ClosePipe at function exit. Ideally the parent would close its write-end immediately
	// after spawn to ensure proper EOF semantics, but FPlatformProcess does not expose a
	// CloseWritePipe API -- ClosePipe closes both ends together. This is a UE API limitation.
	// In practice the read loop terminates via IsProcRunning rather than EOF, so no hang occurs.
	FProcHandle Proc = FPlatformProcess::CreateProc(
		*ExePath, *Args,
		false,    // bLaunchDetached
		true,     // bLaunchHidden
		true,     // bLaunchReallyHidden
		nullptr,  // OutProcessID
		0,        // PriorityModifier
		nullptr,  // OptionalWorkingDirectory
		WritePipe);

	if (Proc.IsValid())
	{
		OutOutput.Empty();
		FString LineBuffer;
		FString LastProgressLine;

		while (FPlatformProcess::IsProcRunning(Proc))
		{
			FString NewOutput = FPlatformProcess::ReadPipe(ReadPipe);
			if (!NewOutput.IsEmpty())
			{
				OutOutput  += NewOutput;
				LineBuffer += NewOutput;

				// Process all complete lines (delimited by \n or \r)
				// The compiler uses \r for progress updates on the same line
				for (;;)
				{
					int32 NewlineIdx = INDEX_NONE;
					int32 CRIdx      = INDEX_NONE;
					LineBuffer.FindChar(TCHAR('\n'), NewlineIdx);
					LineBuffer.FindChar(TCHAR('\r'), CRIdx);

					int32 SplitIdx = INDEX_NONE;
					if      (NewlineIdx != INDEX_NONE && CRIdx != INDEX_NONE) { SplitIdx = FMath::Min(NewlineIdx, CRIdx); }
					else if (NewlineIdx != INDEX_NONE)                        { SplitIdx = NewlineIdx; }
					else if (CRIdx      != INDEX_NONE)                        { SplitIdx = CRIdx; }
					else                                                       { break; }

					FString Line = LineBuffer.Left(SplitIdx).TrimEnd();
					LineBuffer.RightChopInline(SplitIdx + 1);
					if (Line.IsEmpty())
					{
						continue;
					}

					// Detect progress lines (e.g. "00:00:01: 23 / 308") -- overwrite in console
					if (Line.Contains(TEXT(" / ")) && (Line[0] == TCHAR('0') || FChar::IsDigit(Line[0])))
					{
						FPlatformMisc::LocalPrint(*FString::Printf(TEXT("\r    %s    "), *Line));
						LastProgressLine = Line;
					}
					else
					{
						if (!LastProgressLine.IsEmpty())
						{
							FPlatformMisc::LocalPrint(TEXT("\r"));
							UE_LOGF(LogASDTool, Display, "    %ls", *LastProgressLine);
							LastProgressLine.Empty();
						}
						UE_LOGF(LogASDTool, Display, "    %ls", *Line);
					}
				}
			}
			FPlatformProcess::Sleep(0.05f);
		}

		FString FinalOutput = FPlatformProcess::ReadPipe(ReadPipe);
		if (!FinalOutput.IsEmpty())
		{
			OutOutput  += FinalOutput;
			LineBuffer += FinalOutput;
		}

		if (!LastProgressLine.IsEmpty())
		{
			FPlatformMisc::LocalPrint(TEXT("\r"));
			UE_LOGF(LogASDTool, Display, "    %ls", *LastProgressLine);
		}

		FString RemainingLine = LineBuffer.TrimEnd();
		if (!RemainingLine.IsEmpty())
		{
			UE_LOGF(LogASDTool, Display, "    %ls", *RemainingLine);
		}

		FPlatformProcess::GetProcReturnCode(Proc, &ExitCode);
		FPlatformProcess::CloseProc(Proc);
	}

	FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
	return ExitCode;
}

//--------------------------------------------------------------------------------------------------
// AgilitySDK path helpers
//--------------------------------------------------------------------------------------------------

static FString GetAgilitySDKBinDir()
{
	return FPaths::ConvertRelativePathToFull(
		FPaths::EngineDir() / TEXT("Source/ThirdParty/Windows/AgilitySDK") / TEXT(AGILITY_SDK_VERSION_STRING) / TEXT("Binaries/x64"));
}

FString FindAgilitySDKFile(const FString& Filename)
{
	FString Path = GetAgilitySDKBinDir() / Filename;
	if (FPaths::FileExists(Path))
	{
		return Path;
	}
	UE_LOGF(LogASDTool, Warning, "AgilitySDK file not found: %ls", *Path);
	return FString();
}


} // namespace ASDTool
