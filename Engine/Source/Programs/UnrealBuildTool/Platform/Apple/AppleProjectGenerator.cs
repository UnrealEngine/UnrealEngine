// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Diagnostics;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Base class for Apple-based project generators
	/// </summary>
	abstract class AppleProjectGenerator : PlatformProjectGenerator
	{
		private static readonly XcrunRunner s_appleHelper = new();

		/// <inheritdoc/>
		protected AppleProjectGenerator(ILogger logger)
			: base(logger)
		{
		}

		/// <inheritdoc/>
		public override bool HasVisualStudioSupport(VSSettings inVSSettings)
		{
			return false;
		}

		/// <inheritdoc/>
		public override IReadOnlyList<string> GetSystemIncludeSearchPaths(UEBuildTarget inTarget)
		{
			if (UEBuildPlatform.IsPlatformInGroup(BuildHostPlatform.Current.Platform, UnrealPlatformGroup.Apple))
			{
				// Only generate Apple system include paths when host platform is Apple OS
				return s_appleHelper.GetAppleSystemIncludePaths(inTarget.Architectures.Architectures[0], inTarget.Platform);
			}

			// TODO: Fix case when working with MacOS on Windows host platform
			return [];
		}

		private sealed class XcrunRunner
		{
			private readonly ConcurrentDictionary<string, Lazy<IReadOnlyList<string>>> _cachedIncludePaths = new();

			public IReadOnlyList<string> GetAppleSystemIncludePaths(UnrealArch architecture, UnrealTargetPlatform platform)
			{
				if (!UEBuildPlatform.IsPlatformInGroup(platform, UnrealPlatformGroup.Apple))
				{
					throw new InvalidOperationException("xcrun can be run only for Apple's platforms");
				}

				string sdkPath = GetSDKPath(architecture, platform);
				return _cachedIncludePaths.GetOrAdd(sdkPath, path => new Lazy<IReadOnlyList<string>>(() => CalculateSystemIncludePaths(path))).Value;
			}

			private static IReadOnlyList<string> CalculateSystemIncludePaths(string sdkPath)
			{
				List<string> arguments = ["clang++", "-Wp,-v", "-x", "c++", "/dev/null", "-fsyntax-only"];
				if (!String.IsNullOrEmpty(sdkPath))
				{
					arguments.AddRange(["-isysroot", sdkPath]);
				}

				// Clang prints the include search list to standard error. The input is /dev/null, so it never waits for standard input
				List<string> outputLines = [];
				Process process = new() { StartInfo = new ProcessStartInfo("xcrun", arguments) };
				process.ErrorDataReceived += (_, args) =>
				{
					if (args.Data != null)
					{
						outputLines.Add(args.Data);
					}
				};
				Utils.RunLocalProcess(process);

				List<string> includePaths = [];
				bool isReadingIncludesSection = false;
				foreach (string line in outputLines)
				{
					if (isReadingIncludesSection)
					{
						if (line.StartsWith("End of search", StringComparison.Ordinal))
						{
							break;
						}
						if (!line.EndsWith("(framework directory)", StringComparison.Ordinal))
						{
							includePaths.Add(line.Trim(' ', '"'));
						}
					}
					else if (line.StartsWith("#include <...>", StringComparison.Ordinal))
					{
						isReadingIncludesSection = true;
					}
				}

				return includePaths;
			}

			private static string GetSDKPath(UnrealArch architecture, UnrealTargetPlatform platform)
			{
				if (platform == UnrealTargetPlatform.Mac)
				{
					return ApplePlatformSDK.GetPlatformSDKDirectory("MacOSX").FullName;
				}

				return ApplePlatformSDK.GetPlatformSDKDirectory(architecture == UnrealArch.IOSSimulator ? "iPhoneSimulator" : "iPhoneOS").FullName;
			}
		}
	}
}
