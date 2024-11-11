// Copyright Epic Games, Inc. All Rights Reserved.

#include "CSVToTelemetry.h"
#include "RequiredProgramMainCPPInclude.h"
#include "Analytics.h"
#include "AnalyticsET.h"
#include "StudioTelemetry.h"
#include "Logging/LogMacros.h"
#include "ProjectUtilities.h"


DEFINE_LOG_CATEGORY_STATIC(LogCSVToTelemetry, Log, All);
IMPLEMENT_APPLICATION(CSVToTelemetry, "CSVToTelemetry");



INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	FTaskTagScope Scope(ETaskTag::EGameThread);

	// Allows this program to accept a project argument on the commandline and use project-specific config
	UE::ProjectUtilities::ParseProjectDirFromCommandline(ArgC, ArgV);

	// start up the main loop,
	GEngineLoop.PreInit(ArgC, ArgV);

	int32 Result = 1;

	FString FilePath;
	FString EventName;

	if (FParse::Value(FCommandLine::Get(), TEXT("csv="), FilePath)==false)
	{
		UE_LOG(LogCSVToTelemetry, Error, TEXT("Must provide a CSV file with -csv=[fillename]"));
	}

	if (FParse::Value(FCommandLine::Get(), TEXT("event="), EventName) == false)
	{
		UE_LOG(LogCSVToTelemetry, Error, TEXT("Must provide a Event name with -event=[eventname]"));
	}
	
	if (FilePath.Len()>0 && EventName.Len()>0)
	{
		TArray<FString> Rows;

		// Load all the rows from the file into memory
		if (FFileHelper::LoadFileToStringArray(Rows, *FilePath))
		{
			UE_LOG(LogCSVToTelemetry, Display, TEXT("Imported %d rows from file"), Rows.Num());

			FStudioTelemetry::Get().StartSession();

			// Start the telemetry session and record each row as a single telemetry event 
			if (FStudioTelemetry::Get().IsSessionRunning())
			{
				uint32 TotalUploadSize = 0;
				uint32 RowIndex = 0;
				uint32 KeySize = 0;
				uint32 ValueSize = 0;

				TArray<FString> KeyArray;

				FString Columns;

				uint32 SchemaVersion(0);
				FParse::Value(FCommandLine::Get(), TEXT("schema="), SchemaVersion);
				
				if (FParse::Value(FCommandLine::Get(), TEXT("columns="), Columns) == true)
				{
					// We have specified the CSV columns on the command line 
					Columns.ParseIntoArray(KeyArray, TEXT("|"));
					KeySize = Columns.Len();
				}

				for (const FString& Row : Rows)
				{
					if (KeyArray.IsEmpty())
					{
						// Parse the keys on the first row
						Row.ParseIntoArray(KeyArray, TEXT(","));
						KeySize = Row.Len();

						for (int32 i = 0; i < KeyArray.Num(); ++i)
						{
							KeyArray[i].RemoveSpacesInline();
						}
					}
					else
					{
						// Parse the values from subsequent rows
						TArray<FString> ValueArray;
						Row.ParseIntoArray(ValueArray, TEXT(","));

						// Keys and values count should always be the same
						if (KeyArray.Num() >= ValueArray.Num())
						{
							ValueSize = Row.Len();

							TArray<FAnalyticsEventAttribute> Attributes;

							// If we've specified a non-zero schema version then add that
							if (SchemaVersion != 0)
							{
								Attributes.Emplace(TEXT("SchemaVersion"), SchemaVersion);
							}

							// Add the Key/Value pair to the attribute list
							for (int32 i = 0; i < ValueArray.Num(); ++i)
							{
								ValueArray[i].RemoveSpacesInline();
								Attributes.Emplace(KeyArray[i], ValueArray[i]);
							}
	
							// Keep track of the total data we're uploading
							TotalUploadSize += KeySize + ValueSize;

							// Now we have a complete event so send it
							FStudioTelemetry::Get().RecordEvent(EventName, Attributes);
						}
						else
						{
							// The key/value counts don't match
							UE_LOG(LogCSVToTelemetry, Warning, TEXT("Row %d contains the incorrect value count of %d ( expected %d ) and will be skipped."), RowIndex, ValueArray.Num(), KeyArray.Num());
						}
					}

					RowIndex++;
				}

				UE_LOG(LogCSVToTelemetry, Display, TEXT("Generated %d bytes of event data"), TotalUploadSize);

				FStudioTelemetry::Get().EndSession();

				Result = 0;
			}
		}
		else
		{
			UE_LOG(LogCSVToTelemetry, Error, TEXT("Unable to read rows from CSV file %s"), *FilePath);
		}
	}

	if (Result!=0)
	{
		// Always show the usage example if we have not been successful
		UE_LOG(LogCSVToTelemetry, Display, TEXT("Usage CSVToTelemetry.exe -csv=[filename] -event=[eventname] ( -schema=[value] -columns=[name1|name2|....] )"));
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("fastexit")))
	{
		FPlatformMisc::RequestExitWithStatus(true, Result);
	}

	GLog->Flush();

	RequestEngineExit(TEXT("CSVToTelemetry Exiting"));

	FEngineLoop::AppPreExit();
	FModuleManager::Get().UnloadModulesAtShutdown();
	FEngineLoop::AppExit();

	return Result;
}