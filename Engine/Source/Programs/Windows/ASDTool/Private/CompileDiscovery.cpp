// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileDiscovery.h"

#include "ASDToolCommands.h"   // LogASDTool
#include "ASDToolUtil.h"       // RunProcess
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// Plugin discovery + enumeration (internal helpers).
//--------------------------------------------------------------------------------------------------

/** Scan PluginDir for <IHV>/<CompilerVersion>/*.dll and populate FCompilerPlugin entries. Does not
 *  enumerate adapter families -- DiscoverAndEnumeratePlugins handles that follow-up step. */
static void DiscoverPlugins(const FString& PluginDir, TArray<FCompilerPlugin>& OutPlugins)
{
	TArray<FString> DllFiles;
	IFileManager::Get().FindFilesRecursive(DllFiles, *PluginDir, TEXT("*.dll"), true, false);

	for (const FString& DllPath : DllFiles)
	{
		FString RelPath = DllPath;
		FPaths::MakePathRelativeTo(RelPath, *(PluginDir / TEXT("")));

		TArray<FString> Parts;
		RelPath.ParseIntoArray(Parts, TEXT("/"));
		if (Parts.Num() < 3)
		{
			RelPath.ParseIntoArray(Parts, TEXT("\\"));
		}

		if (Parts.Num() >= 3)
		{
			FCompilerPlugin Plugin;
			Plugin.DllPath         = FPaths::ConvertRelativePathToFull(DllPath);
			Plugin.IHVName         = Parts[0];
			Plugin.CompilerVersion = Parts[1];
			OutPlugins.Add(MoveTemp(Plugin));
		}
		else
		{
			UE_LOGF(LogASDTool, Warning, "Skipping DLL with unexpected path structure: %ls", *DllPath);
		}
	}
}

/** Parse the output of 'D3D12StateObjectCompiler.exe list --plugin <dll>'. */
static bool ParseListOutput(const FString& Output, TArray<FAdapterFamily>& OutFamilies)
{
	TArray<FString> Lines;
	Output.ParseIntoArrayLines(Lines);

	FAdapterFamily* CurrentFamily = nullptr;
	for (const FString& Line : Lines)
	{
		FString Trimmed = Line.TrimStartAndEnd();

		if (Trimmed.Len() > 0 && FChar::IsDigit(Trimmed[0]) && Trimmed.EndsWith(TEXT(":")))
		{
			CurrentFamily = &OutFamilies.Emplace_GetRef();
			continue;
		}
		if (!CurrentFamily)
		{
			continue;
		}

		if      (Trimmed.StartsWith(TEXT("Adapter Family:")))   CurrentFamily->Name            = Trimmed.Mid(16).TrimStartAndEnd();
		else if (Trimmed.StartsWith(TEXT("Compiler Version:"))) CurrentFamily->CompilerVersion = Trimmed.Mid(18).TrimStartAndEnd();
		else if (Trimmed.StartsWith(TEXT("ABI Versions:")))
		{
			FString ABIStr = Trimmed.Mid(14).TrimStartAndEnd();
			ABIStr.RemoveFromStart(TEXT("{"));
			ABIStr.RemoveFromEnd(TEXT("}"));
			TArray<FString> ABIParts;
			ABIStr.ParseIntoArray(ABIParts, TEXT(","));
			for (const FString& Part : ABIParts)
			{
				const uint64 ABI = FCString::Strtoui64(*Part.TrimStartAndEnd(), nullptr, 10);
				if (ABI > 0)
				{
					CurrentFamily->ABIVersions.Add(ABI);
				}
			}
		}
	}
	return OutFamilies.Num() > 0;
}

/** Enumerate adapter families for a plugin by running the compiler exe. */
static bool EnumeratePlugin(const FString& CompilerExe, FCompilerPlugin& Plugin)
{
	FString Output;
	const int32 ExitCode = RunProcess(CompilerExe, FString::Printf(TEXT("list --plugin \"%s\""), *Plugin.DllPath), Output);
	if (ExitCode != 0)
	{
		UE_LOGF(LogASDTool, Warning, "Failed to enumerate plugin '%ls' (exit code %d)", *Plugin.DllPath, ExitCode);
		return false;
	}
	return ParseListOutput(Output, Plugin.Families);
}

/** Returns true for "0:", "12:", etc -- the section delimiters used by `list --adapters`
 *  (there are no blank lines between adapter blocks). */
static bool IsAdapterHeader(const FString& Trimmed)
{
	if (Trimmed.Len() < 2 || !Trimmed.EndsWith(TEXT(":")))
	{
		return false;
	}
	for (int32 i = 0; i < Trimmed.Len() - 1; ++i)
	{
		if (!FChar::IsDigit(Trimmed[i]))
		{
			return false;
		}
	}
	return true;
}

/** Query installed adapters via 'list --adapters'. Returns family names with ABI ranges. */
static bool EnumerateLocalAdapters(const FString& CompilerExe, TArray<FLocalAdapterInfo>& OutAdapters)
{
	FString Output;
	const int32 ExitCode = RunProcess(CompilerExe, TEXT("list --adapters"), Output);
	if (ExitCode != 0)
	{
		UE_LOGF(LogASDTool, Error, "Failed to enumerate local adapters (exit code %d)", ExitCode);
		return false;
	}

	TArray<FString> Lines;
	Output.ParseIntoArrayLines(Lines);

	auto CommitCurrent = [&OutAdapters](FLocalAdapterInfo& Current)
	{
		if (!Current.FamilyName.IsEmpty() && Current.MaxABIVersion > 0)
		{
			const bool bAlreadyAdded = OutAdapters.ContainsByPredicate(
				[&](const FLocalAdapterInfo& E) { return E.FamilyName == Current.FamilyName; });
			if (!bAlreadyAdded)
			{
				OutAdapters.Add(Current);
			}
		}
		Current = FLocalAdapterInfo();
	};

	FLocalAdapterInfo CurrentAdapter;
	bool bSeenFirstHeader = false;
	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		if (IsAdapterHeader(Trimmed))
		{
			if (bSeenFirstHeader)
			{
				CommitCurrent(CurrentAdapter);
			}
			bSeenFirstHeader = true;
			continue;
		}
		if      (Trimmed.StartsWith(TEXT("Adapter Family:")))           CurrentAdapter.FamilyName     = Trimmed.Mid(16).TrimStartAndEnd();
		else if (Trimmed.StartsWith(TEXT("MinimumABISupportVersion:"))) CurrentAdapter.MinABIVersion  = FCString::Strtoui64(*Trimmed.Mid(25).TrimStartAndEnd(), nullptr, 10);
		else if (Trimmed.StartsWith(TEXT("MaximumABISupportVersion:"))) CurrentAdapter.MaxABIVersion  = FCString::Strtoui64(*Trimmed.Mid(25).TrimStartAndEnd(), nullptr, 10);
	}
	// Commit the final adapter (output ends without a trailing header).
	if (bSeenFirstHeader)
	{
		CommitCurrent(CurrentAdapter);
	}
	return OutAdapters.Num() > 0;
}

//--------------------------------------------------------------------------------------------------
// Public entry points.
//--------------------------------------------------------------------------------------------------

int32 DiscoverAndEnumeratePlugins(
	const FString& PluginDir,
	TArray<FCompilerPlugin>& OutPlugins,
	int32& OutTotalFamilies)
{
	// Always resolve the compiler exe from the AgilitySDK drop -- avoids version skew between
	// the exe and the DLLs it loads.
	const FString CompilerExe = FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.exe"));
	if (CompilerExe.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "D3D12StateObjectCompiler.exe not found in the AgilitySDK drop.");
		return 1;
	}

	DiscoverPlugins(PluginDir, OutPlugins);
	if (OutPlugins.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "No compiler plugin DLLs found in '%ls'", *PluginDir);
		return 1;
	}

	OutTotalFamilies = 0;
	for (FCompilerPlugin& Plugin : OutPlugins)
	{
		if (EnumeratePlugin(CompilerExe, Plugin))
		{
			OutTotalFamilies += Plugin.Families.Num();
		}
		else
		{
			UE_LOGF(LogASDTool, Warning, "  %ls/%ls: enumeration failed, skipping", *Plugin.IHVName, *Plugin.CompilerVersion);
		}
	}

	UE_LOGF(LogASDTool, Display, "Discovered %d plugin DLL(s), %d adapter families.", OutPlugins.Num(), OutTotalFamilies);
	return 0;
}

void LogDiscoveredPlugins(const TArray<FCompilerPlugin>& Plugins)
{
	for (const FCompilerPlugin& Plugin : Plugins)
	{
		UE_LOGF(LogASDTool, Display, "  %ls/%ls: %d adapter families",
			   *Plugin.IHVName, *Plugin.CompilerVersion, Plugin.Families.Num());
		for (const FAdapterFamily& Family : Plugin.Families)
		{
			FString ABIStr;
			for (uint64 ABI : Family.ABIVersions)
			{
				ABIStr += (ABIStr.IsEmpty() ? TEXT("") : TEXT(", ")) + FString::Printf(TEXT("%llu"), ABI);
			}
			UE_LOGF(LogASDTool, Display, "    %-40ls  ABI: {%ls}  Compiler: %ls", *Family.Name, *ABIStr, *Family.CompilerVersion);
		}
	}
}

int32 EnumerateAndLogLocalAdapters(TArray<FLocalAdapterInfo>& OutAdapters)
{
	const FString CompilerExe = FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.exe"));
	if (CompilerExe.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "D3D12StateObjectCompiler.exe not found in the AgilitySDK drop.");
		return 1;
	}

	if (!EnumerateLocalAdapters(CompilerExe, OutAdapters))
	{
		UE_LOGF(LogASDTool, Error, "Failed to enumerate local adapters for -LocalAdapter filter");
		return 1;
	}

	UE_LOGF(LogASDTool, Display, "Local adapter filter -- compiling only for:");
	for (const FLocalAdapterInfo& Adapter : OutAdapters)
	{
		UE_LOGF(LogASDTool, Display, "  %ls (ABI range: %llu - %llu)",
			   *Adapter.FamilyName, Adapter.MinABIVersion, Adapter.MaxABIVersion);
	}
	return 0;
}

} // namespace ASDTool
