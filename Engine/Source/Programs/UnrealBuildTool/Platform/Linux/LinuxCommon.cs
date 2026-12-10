// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class LinuxCommon
	{
		public static string? Which(string name, ILogger logger)
		{
			Process proc = new();
			proc.StartInfo.FileName = "/bin/sh";
			proc.StartInfo.Arguments = System.String.Format("-c 'which {0}'", name);
			proc.StartInfo.UseShellExecute = false;
			proc.StartInfo.CreateNoWindow = true;
			proc.StartInfo.RedirectStandardOutput = true;
			proc.StartInfo.RedirectStandardError = true;

			proc.Start();
			proc.WaitForExit();

			string? path = proc.StandardOutput.ReadLine();
			logger.LogDebug("which {Name} result: ({ExitCode}) {Path}", name, proc.ExitCode, path);

			if (proc.ExitCode == 0 && System.String.IsNullOrEmpty(proc.StandardError.ReadToEnd()))
			{
				return path;
			}
			return null;
		}

		public static string? WhichClang(ILogger logger)
		{
			string? internalSDKPath = UEBuildPlatform.GetSDK(UnrealTargetPlatform.Linux)?.GetInternalSDKPath();
			if (!System.String.IsNullOrEmpty(internalSDKPath))
			{
				return Path.Combine(internalSDKPath, "bin", "clang++");
			}

			return Which("clang++", logger);
		}
	}
}

