// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		public override IList<string> GetSystemIncludePaths(UEBuildTarget inTarget)
		{
			if (UEBuildPlatform.IsPlatformInGroup(BuildHostPlatform.Current.Platform, UnrealPlatformGroup.Apple))
			{
				// Only generate Apple system include paths when host platform is Apple OS
				return s_appleHelper.GetAppleSystemIncludePaths(inTarget.Architectures.SingleArchitecture, inTarget.Platform, Logger);
			}

			// TODO: Fix case when working with MacOS on Windows host platform
			return [];
		}

		private sealed class XcrunRunner : IDisposable
		{
			private readonly Dictionary<string, IList<string>> _cachedIncludePaths = [];

			private string _currentlyProcessedSDK = String.Empty;
			private Process? _xcrunProcess;
			private bool _isReadingIncludesSection;

			/// <inheritdoc/>
			public void Dispose()
			{
				_xcrunProcess?.Kill(true);
				_xcrunProcess?.Dispose();
				_xcrunProcess = null;
			}

			public IList<string> GetAppleSystemIncludePaths(UnrealArch architecture, UnrealTargetPlatform platform, ILogger logger)
			{
				if (!UEBuildPlatform.IsPlatformInGroup(platform, UnrealPlatformGroup.Apple))
				{
					throw new InvalidOperationException("xcrun can be run only for Apple's platforms");
				}

				string sdkPath = GetSDKPath(architecture, platform);
				if (!_cachedIncludePaths.ContainsKey(sdkPath))
				{
					CalculateSystemIncludePaths(sdkPath, logger);
				}

				return _cachedIncludePaths[sdkPath];
			}

			private void CalculateSystemIncludePaths(string sdkPath, ILogger logger)
			{
				if (!String.IsNullOrEmpty(_currentlyProcessedSDK))
				{
					throw new InvalidOperationException("Cannot calculate include paths for several platforms at once");
				}

				_currentlyProcessedSDK = sdkPath;
				_cachedIncludePaths[sdkPath] = [];
				using (_xcrunProcess = new Process())
				{
					string appName = "xcrun";
					string systemRootArgument = String.IsNullOrEmpty(sdkPath) ? String.Empty : (" -isysroot " + sdkPath);
					string arguments = "clang++ -Wp,-v -x c++ - -fsyntax-only" + systemRootArgument;
					_xcrunProcess.StartInfo.FileName = appName;
					_xcrunProcess.StartInfo.Arguments = arguments;
					_xcrunProcess.StartInfo.UseShellExecute = false;
					_xcrunProcess.StartInfo.CreateNoWindow = true;

					// For some weird reason output of this command is written to error channel so we're redirecting both channels
					_xcrunProcess.StartInfo.RedirectStandardOutput = true;
					_xcrunProcess.StartInfo.RedirectStandardError = true;
					_xcrunProcess.OutputDataReceived += OnOutputDataReceived;
					_xcrunProcess.ErrorDataReceived += OnOutputDataReceived;
					_xcrunProcess.Start();
					_xcrunProcess.BeginOutputReadLine();
					_xcrunProcess.BeginErrorReadLine();

					// xcrun is not finished on it's own. It should be killed by OnOutputDataReceived when reading is finished. But we'll add timeout as a safeguard.
					// While usually it is fast, first launch on macOS might take ~10 seconds so timeout is quite big: https://github.com/llvm/llvm-project/issues/75179
					bool hasExited = _xcrunProcess.WaitForExit(30_000);
					if (!hasExited)
					{
						logger.LogWarning("xcrun didn't finish in 30 second. List of system include paths will not be complete");
						_xcrunProcess.Kill();
					}
				}

				_xcrunProcess = null;
				_isReadingIncludesSection = false;
				_currentlyProcessedSDK = String.Empty;
			}

			private void OnOutputDataReceived(object sender, DataReceivedEventArgs args)
			{
				if (args.Data != null)
				{
					if (_isReadingIncludesSection)
					{
						if (args.Data.StartsWith("End of search", StringComparison.Ordinal))
						{
							_isReadingIncludesSection = false;
							_xcrunProcess!.Kill();
						}
						else
						{
							if (!args.Data.EndsWith("(framework directory)", StringComparison.Ordinal))
							{
								_cachedIncludePaths[_currentlyProcessedSDK].Add(args.Data.Trim(' ', '"'));
							}
						}
					}

					if (args.Data.StartsWith("#include <...>", StringComparison.Ordinal))
					{
						_isReadingIncludesSection = true;
					}
				}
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
