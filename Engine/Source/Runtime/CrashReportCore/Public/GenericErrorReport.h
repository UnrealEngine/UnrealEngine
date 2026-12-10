// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreMinimal.h"
#include "CrashDescription.h"
#include "HAL/Platform.h"
#include "Misc/Paths.h"

class FCrashDebugHelperModule;
class FText;
struct FPrimaryCrashProperties;

/** Outcome of the memory test CRC runs before sending a report */
enum class EMemTestOutcome : uint8
{
	/** The test ran and found no errors */
	Passed,
	/** The test ran and found errors, suggesting faulty RAM */
	Failed,
	/** The test did not run, see FMemTestReport::SkipReason */
	Skipped,
};

/** Converts the outcome to the string stored in the crash report (MemTest.Outcome) */
CRASHREPORTCORE_API const TCHAR* LexToString(EMemTestOutcome Outcome);

/** Result of the memory test CRC runs before sending a report, written to the report's MemTest.* properties */
struct FMemTestReport
{
	/** Whether the test passed, failed or did not run */
	EMemTestOutcome Outcome = EMemTestOutcome::Skipped;
	/** Why the test did not run (e.g. "Disabled", "Ensure", "AllocFailed"). Empty unless Outcome is Skipped */
	FString SkipReason;
	/** Which test implementation ran, e.g. "FMath". Empty if Outcome is Skipped */
	FString Type;
	/** Amount of memory actually tested, which may be less than requested. 0 if Outcome is Skipped */
	uint32 SizeMB = 0;
	/** How long the test took to run, in milliseconds. 0 if Outcome is Skipped */
	uint32 TimeTakenMs = 0;
};

/**
 * Helper that works with Windows Error Reports
 */
class FGenericErrorReport
{
public:
	/**
	 * Default constructor: creates a report with no files
	 */
	FGenericErrorReport()
	{
	}

	/**
	 * Discover all files in the crash report directory
	 * @param Directory Full path to directory containing the report
	 */
	CRASHREPORTCORE_API explicit FGenericErrorReport(const FString& Directory);

	/**
	 * One-time initialisation: does nothing by default
	 */
	static void Init()
	{
	}

	/**
	 * One-time clean-up: does nothing by default
	 */
	static void ShutDown()
	{
	}

	/**
	 * Write the provided comment into the error report
	 * @param UserComment Information provided by the user to add to the report
	 * @return Whether the comment was successfully written to the report
	 */
	bool SetUserComment(const FText& UserComment);

	/** Sets properties specific to the processed crash. Used to convert the old data into the crash context format. */
	void SetPrimaryCrashProperties( FPrimaryCrashProperties& out_PrimaryCrashProperties );

	/** Sets the version string in the error report and saves the change */
	void SetCrashReportClientVersion(const FString& InVersion);

	/** Sets the memory test result in the error report and saves the change */
	void SetMemTestReport(const FMemTestReport& InMemTestReport);

	/**
	 * Provide full paths to all the report files
	 * @return List of paths
	 */
	CRASHREPORTCORE_API TArray<FString> GetFilesToUpload() const;

	/**
	 * Provide full paths to all the report's optional attachment files
	 * @return List of paths
	 */
	CRASHREPORTCORE_API TArray<FString> GetOptionalAttachmentsToUpload() const;

	/**
	 * Load the WER XML file for this report
	 * @note This is Windows specific and so shouldn't really be part of the public interface, but currently the server
	 * is Windows-specific in its checking of reports, so this is needed.
	 * @param OutString String to load the file into
	 * @return Whether finding and loading the file succeeded
	 */
	bool LoadWindowsReportXmlFile( FString& OutString ) const;

	/**
	 * @return Whether the file was found and successfully read
	 */
	bool TryReadDiagnosticsFile();

	/**
	 * Provide the full path of the error report directory
	 */
	FString GetReportDirectory() const
	{
		return ReportDirectory;
	}

	/**
	 * Provide the name of the error report directory
	 */
	FString GetReportDirectoryLeafName() const
	{
		// Using GetPathLeaf to actually get directory name
		return FPaths::GetPathLeaf(ReportDirectory);
	}

	/**
	 * Get the name of the crashed app from the report
	 */
	CRASHREPORTCORE_API FString FindCrashedAppName() const;

	/**
	 * Get the full path of the crashed app from the report
	 */
	CRASHREPORTCORE_API FString FindCrashedAppPath() const;

	/**
	 * Is there anything to upload?
	 */
	bool HasFilesToUpload() const
	{
		return ReportFilenames.Num() != 0;
	}


	/**
	 * Look thought the list of report files to find one with the given extension
	 * @return Whether a file with the extension was found
	 */
	CRASHREPORTCORE_API bool FindFirstReportFileWithExtension(FString& OutFilename, const TCHAR* Extension) const;

	/**
	 * Delete files from disk
	 */
	void DeleteFiles();
	
protected:
	/** Full path to the directory the report files are in */
	FString ReportDirectory;

	/** List of leaf filenames of all the files in the report folder */
	TArray<FString> ReportFilenames;

	/** Full path to the directory the report's optional attachment files are in */
	FString OptionalAttachmentsDirectory;

	/** List of leaf filenames of all the files in the report's optional attachments folder */
	TArray<FString> OptionalAttachmentsFilenames;

	/** Whether the error report generated an valid callstack. */
	mutable bool bValidCallstack;
};
