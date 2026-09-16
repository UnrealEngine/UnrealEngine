// Copyright Epic Games, Inc. All Rights Reserved.

using AutomationTool;
using Microsoft.Extensions.Logging;
using System.IO;

class LogFolderContent : BuildCommand
{
	readonly EnumerationOptions options = new()	{ RecurseSubdirectories = true };
	readonly string binariesRoot = Path.Combine("Build", "++Fortnite", "Sync", "Tests", "DeviceCache", "Win64", "LocalDevice0", "++Fortnite+Dev-Bulldog", "Server", "FortniteGame", "Binaries");
	public override void ExecuteBuild()
	{
		string Root = Path.Combine(Directory.GetCurrentDirectory(), ParseParamValue("root", binariesRoot));

		if (!Directory.Exists(Root))
		{
			Logger.LogInformation($"{Root} is not a valid directory");
			return;
		}

		foreach (string path in Directory.EnumerateFileSystemEntries(Root, "*", options))
		{
			Logger.LogInformation(path);
		}
	}
}

