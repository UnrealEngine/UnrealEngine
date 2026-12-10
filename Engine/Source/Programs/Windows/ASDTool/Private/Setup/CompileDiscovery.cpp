// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CompileDiscovery.h"

#include "Commands/ASDToolCommands.h"   // LogASDTool
#include "CompilerPluginStore.h"
#include "Utils/ASDToolUtil.h"       // RunProcess

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// 'list' output parsing and enumeration (preview plugins, local adapters).
//--------------------------------------------------------------------------------------------------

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

		// Parse line-by-line. Mid() offsets = len(prefix) + 1 (skip colon).
		if (Trimmed.StartsWith(TEXT("Adapter Family:")))
		{
			CurrentFamily->Name = Trimmed.Mid(16).TrimStartAndEnd();
		}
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
			const bool bAlreadyAdded = OutAdapters.ContainsByPredicate([&Current](const FLocalAdapterInfo& Adapter)
			{
				return Adapter.FamilyName == Current.FamilyName;
			});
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
		// Parse line-by-line. Mid() offsets = len(prefix) + 1 (skip colon).
		if (Trimmed.StartsWith(TEXT("Adapter Family:")))
		{
			CurrentAdapter.FamilyName = Trimmed.Mid(16).TrimStartAndEnd();
		}
		else if (Trimmed.StartsWith(TEXT("MinimumABISupportVersion:")))
		{
			CurrentAdapter.MinABIVersion = FCString::Strtoui64(*Trimmed.Mid(25).TrimStartAndEnd(), nullptr, 10);
		}
		else if (Trimmed.StartsWith(TEXT("MaximumABISupportVersion:")))
		{
			CurrentAdapter.MaxABIVersion = FCString::Strtoui64(*Trimmed.Mid(25).TrimStartAndEnd(), nullptr, 10);
		}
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
	const TArray<FString>& PreviewPluginDirs,
	TArray<FCompilerPlugin>& OutPlugins)
{
	// Previews are compiled on their own: store jobs would share their family/ABI output paths.
	if (!PreviewPluginDirs.IsEmpty() && !PluginDir.IsEmpty())
	{
		UE_LOGF(LogASDTool, Display, "Preview mode: ignoring compiler plugin store '%ls'.", *PluginDir);
	}
	else if (!PluginDir.IsEmpty())
	{
		FString StoreError;
		if (!LoadCompilerPluginStore(PluginDir, OutPlugins, StoreError))
		{
			UE_LOGF(LogASDTool, Error, "%ls", *StoreError);
			return 1;
		}
	}

	if (!PreviewPluginDirs.IsEmpty())
	{
		// Always resolve the compiler exe from the AgilitySDK drop -- avoids version skew between
		// the exe and the DLLs it loads.
		const FString CompilerExe = FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.exe"));
		if (CompilerExe.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "D3D12StateObjectCompiler.exe not found in the AgilitySDK drop.");
			return 1;
		}

		for (const FString& PreviewPluginDir : PreviewPluginDirs)
		{
			FCompilerPlugin Plugin;
			FString PreviewError;
			if (!ReadPreviewCompilerPlugin(PreviewPluginDir, Plugin, PreviewError))
			{
				UE_LOGF(LogASDTool, Error, "%ls", *PreviewError);
				return 1;
			}
			// Jobs are identified by IHV + compiler version, so a preview must not reuse one.
			if (FindCompilerPlugin(OutPlugins, Plugin.IHVName, Plugin.CompilerVersion) != nullptr)
			{
				UE_LOGF(LogASDTool, Error, "Preview plugin '%ls': %ls/%ls is already provided by another preview; rename the preview folder.",
					*PreviewPluginDir, *Plugin.IHVName, *Plugin.CompilerVersion);
				return 1;
			}
			if (!EnumeratePlugin(CompilerExe, Plugin))
			{
				UE_LOGF(LogASDTool, Error, "Preview plugin '%ls': adapter family enumeration failed.", *Plugin.DllPath);
				return 1;
			}
			if (!ValidateAdapterFamilies(Plugin, PreviewError))
			{
				UE_LOGF(LogASDTool, Error, "Preview plugin: %ls", *PreviewError);
				return 1;
			}
			UE_LOGF(LogASDTool, Display, "Preview plugin %ls/%ls: %d adapter families (%ls).",
				*Plugin.IHVName, *Plugin.CompilerVersion, Plugin.Families.Num(), *Plugin.DllPath);
			OutPlugins.Add(MoveTemp(Plugin));
		}
	}

	if (OutPlugins.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "No compiler plugins: pass -PluginDir=<store> or -PreviewPlugin=<folder>.");
		return 1;
	}

	int32 TotalFamilies = 0;
	for (const FCompilerPlugin& Plugin : OutPlugins)
	{
		TotalFamilies += Plugin.Families.Num();
	}
	UE_LOGF(LogASDTool, Display, "Discovered %d plugin DLL(s), %d adapter families.", OutPlugins.Num(), TotalFamilies);
	return 0;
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
