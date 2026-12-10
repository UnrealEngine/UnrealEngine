// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IoStoreConfigHelpers.h"
#include "IoStoreDependencyViewer.h"

#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogPathGuardTest, Log, All);

/**
 * Unit tests for IoStoreConfig::IsFullyQualifiedPath, invoked via -TestPathGuardUnit.
 *
 * The guard exists because three download modes pass `zen builds download --clean` at a path the
 * caller supplied. FPaths::IsRelative alone was used first and accepted two forms that resolve
 * somewhere the caller did not name, each of which shipped as a defect before being caught:
 * "D:foo" (current directory on drive D) and "\foo" (current drive's root).
 *
 * Also pins IoStoreConfig::FindUnclaimedCommand, the other guard on what the command line names:
 * a switch it waves through opens a GUI that idles forever, unattended.
 */
namespace PathGuardTest
{
	struct FTestResult
	{
		int32 NumPassed = 0;
		int32 NumFailed = 0;

		void Report(const FString& TestName, bool bPassed, const FString& Detail = FString())
		{
			if (bPassed)
			{
				UE_LOGF(LogPathGuardTest, Display, "  [PASS] %ls", *TestName);
				++NumPassed;
			}
			else
			{
				UE_LOGF(LogPathGuardTest, Error, "  [FAIL] %ls: %ls", *TestName, *Detail);
				++NumFailed;
			}
		}
	};

	void Expect(FTestResult& Result, const FString& Path, bool bExpected)
	{
		const bool bActual = IoStoreConfig::IsFullyQualifiedPath(Path);
		Result.Report(
			FString::Printf(TEXT("'%ls' -> %ls"), *Path, bExpected ? TEXT("accepted") : TEXT("rejected")),
			bActual == bExpected,
			FString::Printf(TEXT("got %ls"), bActual ? TEXT("accepted") : TEXT("rejected")));
	}

	void RunAcceptedForms(FTestResult& Result)
	{
		UE_LOGF(LogPathGuardTest, Display, "Fully-qualified paths are accepted");
#if PLATFORM_WINDOWS
		Expect(Result, TEXT("D:\\foo"), true);
		Expect(Result, TEXT("D:/foo"), true);
		Expect(Result, TEXT("Z:\\IoStoreTest\\tocsv"), true);
		Expect(Result, TEXT("Z:/IoStoreTest/tocsv"), true);
		Expect(Result, TEXT("D:\\"), true);
		Expect(Result, TEXT("D:/"), true);
		// UNC: both separators name one fixed host and share.
		Expect(Result, TEXT("\\\\server\\share"), true);
		Expect(Result, TEXT("//server/share"), true);
		Expect(Result, TEXT("\\\\server\\share\\sub"), true);
#else
		// This target is SupportedPlatforms(Desktop), so the guard has to accept the only
		// absolute form Mac and Linux have. Rejecting it would refuse every real path there.
		Expect(Result, TEXT("/home/user/dl"), true);
		Expect(Result, TEXT("/mnt/builds"), true);
		Expect(Result, TEXT("/"), true);
		// ':' is an ordinary filename character here, so these are relative despite
		// FPaths::IsRelative calling any "<letter>:" prefix rooted on every platform.
		Expect(Result, TEXT("D:foo"), false);
		Expect(Result, TEXT("D:/builds"), false);
		Expect(Result, TEXT("D:\\builds"), false);
		// A single backslash is a filename character too, not a separator.
		Expect(Result, TEXT("\\\\server\\share"), false);
#endif
	}

	void RunRejectedForms(FTestResult& Result)
	{
		UE_LOGF(LogPathGuardTest, Display, "Paths that depend on process state are rejected");
		Expect(Result, FString(), false);
		Expect(Result, TEXT("SomeRelativeDir"), false);
		Expect(Result, TEXT(".."), false);
		Expect(Result, TEXT("foo/bar"), false);
		Expect(Result, TEXT("./foo"), false);
#if PLATFORM_WINDOWS
		Expect(Result, TEXT("foo\\bar"), false);
		Expect(Result, TEXT(".\\foo"), false);
		// Drive-relative: resolves against the current directory ON that drive.
		Expect(Result, TEXT("D:foo"), false);
		Expect(Result, TEXT("Z:bar"), false);
		Expect(Result, TEXT("D:"), false);
		// Root-relative: resolves against the current DRIVE's root.
		Expect(Result, TEXT("\\foo"), false);
		Expect(Result, TEXT("/foo"), false);
		Expect(Result, TEXT("\\"), false);
		Expect(Result, TEXT("/"), false);
		// Incomplete UNC. Callers append a leaf to whatever passes, so "//" would become
		// "//<leaf>/<subdir>" -- a server and share Windows would happily try to write to.
		Expect(Result, TEXT("\\\\"), false);
		Expect(Result, TEXT("//"), false);
		Expect(Result, TEXT("\\\\server"), false);
		Expect(Result, TEXT("//server"), false);
		Expect(Result, TEXT("\\\\server\\"), false);
		Expect(Result, TEXT("\\\\\\foo"), false);
		// Empty share: a second separator where the share name should start.
		Expect(Result, TEXT("\\\\server\\\\"), false);
		Expect(Result, TEXT("//server//"), false);
		Expect(Result, TEXT("\\\\server\\\\share"), false);
		Expect(Result, TEXT("//server//share"), false);
#endif
	}

	void RunRegressionCases(FTestResult& Result)
	{
#if PLATFORM_WINDOWS
		UE_LOGF(LogPathGuardTest, Display, "Previously-shipped gaps stay closed");
		Expect(Result, TEXT("D:foo"), false);
		Expect(Result, TEXT("\\Builds"), false);

		// One of several forms FPaths::IsRelative gets wrong for this purpose -- it also calls
		// "/foo", "\\" and "//" rooted on Windows, and "D:/builds" rooted on POSIX, all of which
		// the cases above require to be rejected. Asserted rather than described so the two
		// cannot drift together unnoticed; this passing is NOT grounds to drop the helper.
		Result.Report(TEXT("Stricter than FPaths::IsRelative on 'D:foo'"),
			!FPaths::IsRelative(TEXT("D:foo")) && !IoStoreConfig::IsFullyQualifiedPath(TEXT("D:foo")),
			TEXT("FPaths::IsRelative now reports 'D:foo' as relative; one of several gaps this helper closes"));

		// Root-relative forms are already relative to FPaths, contrary to what the first version
		// of this guard's comment claimed. Pinned so the claim stays checked rather than repeated.
		Result.Report(TEXT("FPaths::IsRelative already rejects '\\Builds'"),
			FPaths::IsRelative(TEXT("\\Builds")),
			TEXT("FPaths::IsRelative now reports '\\Builds' as rooted; IsFullyQualifiedPath must cover it"));
#endif

		// Platform-independent, and the one that matters most: whatever the engine itself
		// produces as a full path has to pass. An earlier version applied Windows drive rules on
		// every platform, so on Mac and Linux it rejected every absolute path there was -- the
		// enumerated cases above could not catch that, because they only run on one platform.
		const FString EngineFullPath = FPaths::ConvertRelativePathToFull(TEXT("somewhere"));
		Result.Report(
			FString::Printf(TEXT("Accepts FPaths::ConvertRelativePathToFull output ('%ls')"), *EngineFullPath),
			IoStoreConfig::IsFullyQualifiedPath(EngineFullPath),
			TEXT("the guard rejects the engine's own absolute-path form on this platform"));

		// The inverse: a path the engine would have to resolve must never pass.
		Result.Report(TEXT("Rejects a plainly relative path"),
			!IoStoreConfig::IsFullyQualifiedPath(TEXT("somewhere")));
	}

	/** ExpectedToken empty means the command line must be accepted. */
	void ExpectCommand(FTestResult& Result, const FString& CommandLine, const FString& ExpectedToken)
	{
		const FString Actual = IoStoreConfig::FindUnclaimedCommand(*CommandLine);
		Result.Report(
			ExpectedToken.IsEmpty()
				? FString::Printf(TEXT("Command gate: '%ls' -> accepted"), *CommandLine)
				: FString::Printf(TEXT("Command gate: '%ls' -> rejects '%ls'"), *CommandLine, *ExpectedToken),
			Actual.Equals(ExpectedToken, ESearchCase::CaseSensitive),
			Actual.IsEmpty() ? FString(TEXT("got accepted")) : FString::Printf(TEXT("got rejects '%ls'"), *Actual));
	}

	void RunCommandGateCases(FTestResult& Result)
	{
		UE_LOGF(LogPathGuardTest, Display, "A -List/-Export switch no headless branch claimed is rejected, not sent to the GUI");
		ExpectCommand(Result, FString(), FString());
		ExpectCommand(Result, TEXT("-unattended -nopause -stdout -TestPathGuardUnit"), FString());

		ExpectCommand(Result, TEXT("-ListNamespaces"), TEXT("-ListNamespaces"));
		ExpectCommand(Result, TEXT("-exporttypo"), TEXT("-exporttypo"));
		ExpectCommand(Result, TEXT("/ExportTypo"), TEXT("/ExportTypo"));
		// Value-carrying: without a value the export branch does not claim the run.
		ExpectCommand(Result, TEXT("-ExportContainerAssets"), TEXT("-ExportContainerAssets"));
		ExpectCommand(Result, TEXT("-ExportContainerAssets="), TEXT("-ExportContainerAssets="));
		// Quoted, FParse::Param cannot see the switch, so no branch claimed it even though the name is valid.
		ExpectCommand(Result, TEXT("\"-ListBuckets\""), TEXT("-ListBuckets"));

		// The reason for FParse::Token: a whitespace split would see "-ExportTypo/x\"" as a switch.
		ExpectCommand(Result, TEXT("-Path=\"D:/My -ExportTypo/x\""), FString());
		ExpectCommand(Result, TEXT("-Path=\"D:/My -ExportTypo/x\" -ListNope -ExportTypo"), TEXT("-ListNope"));

		// The gate only sees -List/-Export switches, so a command with any other prefix would bypass it.
		TArray<FString> ListedCommands;
		IoStoreConfig::GetValidCommandsText().ParseIntoArray(ListedCommands, TEXT(", "));
		Result.Report(TEXT("Command gate: error message lists the valid commands"),
			ListedCommands.Num() > 0,
			FString::Printf(TEXT("got '%ls'"), *IoStoreConfig::GetValidCommandsText()));
		for (const FString& Command : ListedCommands)
		{
			FString Switch = Command;
			Command.Split(TEXT("="), &Switch, nullptr);
			ExpectCommand(Result, Switch, Switch);
		}
	}
}

bool RunTestPathGuardUnit()
{
	UE_LOGF(LogPathGuardTest, Display, "========================================");
	UE_LOGF(LogPathGuardTest, Display, "Download-path guard unit tests");
	UE_LOGF(LogPathGuardTest, Display, "========================================");

	PathGuardTest::FTestResult Result;
	PathGuardTest::RunAcceptedForms(Result);
	PathGuardTest::RunRejectedForms(Result);
	PathGuardTest::RunRegressionCases(Result);
	PathGuardTest::RunCommandGateCases(Result);

	UE_LOGF(LogPathGuardTest, Display, "========================================");
	UE_LOGF(LogPathGuardTest, Display, "Summary: %d passed, %d failed", Result.NumPassed, Result.NumFailed);
	UE_LOGF(LogPathGuardTest, Display, "========================================");
	return Result.NumFailed == 0;
}
