// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Diagnostics;
using System.Text;
using System.Text.RegularExpressions;

namespace UnrealBuildTool
{
	internal partial class WasmPlatformSDK : UEBuildPlatformSDK
	{
		public WasmPlatformSDK(ILogger logger)
			: base(logger)
		{
		}

		public static string? GetEMSDKRoot() => WasmSDKInfo.SDKBasePath;

		public static string GetClangPath() => WasmSDKInfo.ClangPath;

		public static string GetArPath() => WasmSDKInfo.ArchiverPath;
		
		public static string? GetEmscriptenLocation()
		{
			string? emsdkPath = GetEMSDKRoot();
			if (emsdkPath != null)
			{
				return Path.Combine(emsdkPath, "upstream", "emscripten");
			}

			return null;
		}

		protected override string? GetInstalledSDKVersion()
		{
			string? emscripten = GetEmscriptenLocation();
			if (emscripten == null)
			{
				return null;
			}

			return WasmSDKInfo.SDKVersion;
		}

		public static List<string> GetSystemIncludePaths() =>
		[
			WasmSDKInfo.SystemIncludePath.FullName
		];

		/// <inheritdoc/>
		public override bool TryConvertVersionToInt(string? stringValue, out ulong outValue, string? hint = null)
		{
			outValue = 0;

			if (String.IsNullOrEmpty(stringValue))
			{
				return false;
			}

			Match result = Regex.Match(stringValue, @"^(\d+).(\d+).(\d+)");

			if (result.Success)
			{
				outValue |= UInt64.Parse(result.Groups[1].Value) << (32 + 16);
				outValue |= UInt64.Parse(result.Groups[2].Value) << (32 + 8);
				outValue |= UInt64.Parse(result.Groups[3].Value) << (32 + 0);
				return true;
			}

			return false;
		}

		protected override bool PlatformSupportsAutoSDKs()
		{
			return true;
		}
	}

	/// <summary>
	/// 
	/// </summary>
	public static class WasmSDKInfo
	{
		/// <summary>
		/// Base WASM SDK path
		/// </summary>
		public static string SDKBasePath 
		{
			get
			{
				string emsdkPath = GetEnvVar("EMSDK");
				try
				{
					
					if (String.IsNullOrEmpty(emsdkPath))
					{
						// look bashrc or zshrc for a reference to the envvar
						if (!OperatingSystem.IsWindows())
						{
							emsdkPath = Utils.RunLocalProcessAndReturnStdOut("/bin/sh", "-c \"sed -nr 's/^.* (.*)\\/emsdk_env.sh/\\1/p' ~/.zshrc\"");
							if (emsdkPath.Length == 0)
							{
								emsdkPath = Utils.RunLocalProcessAndReturnStdOut("/bin/sh", "-c \"sed -nr 's/^.* (.*)\\/emsdk_env.sh/\\1/p' ~/.bashrc\"");
							}
						}
					}

					if (!String.IsNullOrEmpty(emsdkPath))
					{
						emsdkPath = emsdkPath.Replace("\"", "", StringComparison.Ordinal);
					}
				}
				catch 
				{
					emsdkPath = String.Empty;
				}

				return emsdkPath;
			}
		}

		/// <summary>
		/// Path to NodeJS binary in EMSDK
		/// </summary>
		public static string Node => GetEnvVar("EMSDK_NODE");

		/// <summary>
		/// Path to Python Binary in EMSDK
		/// </summary>
		public static string Python => GetEnvVar("EMSDK_PYTHON");

		/// <summary>
		/// Get Version of Python with this SDK
		/// </summary>
		public static readonly string? PythonVersion = GetVersion(Python);

		/// <summary>
		/// Get Version of NodeJS with this SDK
		/// </summary>
		public static readonly string? NodeVersion = GetVersion(Node);

		/// <summary>
		/// Path to clang in this SDK
		/// </summary>
		public static string ClangPath => Path.Combine(SDKBasePath, $"upstream/emscripten/emcc{ScriptExt}");

		/// <summary>
		/// Path to LLVM Archiver in this SDK
		/// </summary>
		public static string ArchiverPath => Path.Combine(SDKBasePath, $"upstream/emscripten/emar{ScriptExt}");

		/// <summary>
		/// List of SDK system include paths
		/// </summary>
		public static FileReference SystemIncludePath => FileReference.Combine(new DirectoryReference(SDKBasePath), "upstream/emscripten/system/include");

		/// <summary>
		/// EMSDK Version
		/// </summary>
		public static string? SDKVersion
		{
			get
			{
				string? versionString = GetVersion(ClangPath);
				if(!String.IsNullOrEmpty(versionString))
				{
					Match match = Regex.Match(versionString, @"emcc \(.*?\) (.*?) \(.*?\)");
					if (match.Success)
					{
						return match.Groups[1].Value;
					}
				}

				return versionString; // Will contain the whole version string
			}
		}

		private static string? GetVersion(string appPath, string versionArg = "--version", int successExitCode = 0)
		{
			try
			{
				ProcessStartInfo versionCheckProcess = new();
				versionCheckProcess.FileName = appPath;
				versionCheckProcess.Arguments = versionArg;
				versionCheckProcess.UseShellExecute = false;
				versionCheckProcess.RedirectStandardOutput = true;
				versionCheckProcess.CreateNoWindow = true; 

				using (Process? checkProcess = Process.Start(versionCheckProcess))
				{
					if(checkProcess == null)
					{
						throw new BuildException($"Unable to start process('{appPath}') for version check");
					}

					StringBuilder output = new();
					checkProcess.OutputDataReceived += (sender, args) => output.AppendLine(args.Data);
					checkProcess.BeginOutputReadLine();
					checkProcess.WaitForExit();

					if (checkProcess.ExitCode == successExitCode)
					{
						return output.ToString().Trim();
					}
					else
					{
						throw new BuildException($"Process exited with code {checkProcess.ExitCode}");
					}
				}
			}
			catch
			{
				return null;
			}
		}

		private static string GetEnvVar(string key)
		{
			string? value = Environment.GetEnvironmentVariable(key);
			return value == null ? String.Empty : value;
		}

		private static string ScriptExt => OperatingSystem.IsWindows() ? ".bat" : "";
	}
}
