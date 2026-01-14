// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Text.RegularExpressions;
using UnrealBuildTool;

public class NNERuntimeIREE : ModuleRules
{
	private static readonly Regex LLVMExportPattern = new(
		@"^\s*(?:\[\s*)?\d+(?:\s*\])?\s+(?:0x)?[A-Fa-f0-9]+\s+(?<func>\S+)",
		RegexOptions.Multiline | RegexOptions.Compiled
	);


	public NNERuntimeIREE(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange
		(
			new string[]
			{
				"Core",
				"CoreUObject",
				"DeveloperSettings",
				"Engine",
				"IREE",
				"IREEDriverRDG",
				"IREEUtils",
				"NNE",
				"NNEMlirTools",
				"Projects",
				"RenderCore",
				"RHI"
			}
		);

		if (Target.Type == TargetType.Editor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"DerivedDataCache",
					"Json",
					"TargetPlatform"
				}
			);
		}

		if (Target.Platform == UnrealTargetPlatform.Win64 && Target.Architecture != UnrealArch.Arm64)
		{
			PublicDefinitions.Add("WITH_NNE_RUNTIME_IREE");
			PublicDefinitions.Add("WITH_NNE_RUNTIME_IREE_RDG");

			if (Target.Type == TargetType.Editor)
			{
				// Ensure UCRT import library is present and up-to-date
				// It is generated from the engine's bundled urctbase.dll (Engine/Binaries/ThirdParty/AppLocalDependencies/...)
				// The library is not used for linking with UBT; its staged for the NNERuntimeIREECpu compilation.
				string DllName = "ucrtbase.dll";
				string DllPath = Path.Combine(EngineDirectory, "Binaries", "ThirdParty", "AppLocalDependencies", "Win64", "x64", "UCRT", DllName);

				string ImportLibraryName = "ucrtbase_applocal.lib";
				string ImportLibraryPath = Path.Combine(PluginDirectory, "Binaries", "ThirdParty", "IREE", "Windows", ImportLibraryName);

				if (TryEnsureImportLibraryExists(DllPath, ImportLibraryPath))
				{
					RuntimeDependencies.Add(ImportLibraryPath);
				}
				else
				{
					Logger.LogWarning("NNERuntimeIREE: Failed to generate UCRT import library. Runtime IREE CPU compilation may fail.");
				}
			}
		}
		else if (Target.Platform == UnrealTargetPlatform.Linux)
		{
			PublicDefinitions.Add("WITH_NNE_RUNTIME_IREE");
			PrivateDefinitions.Add("NNE_RUNTIME_IREE_USE_COMBINED_LIB_PATH");
			PublicDefinitions.Add("WITH_NNE_RUNTIME_IREE_RDG");
		}
		else if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			PublicDefinitions.Add("WITH_NNE_RUNTIME_IREE");
			PrivateDefinitions.Add("NNE_RUNTIME_IREE_USE_COMBINED_LIB_PATH");
			PublicDefinitions.Add("WITH_NNE_RUNTIME_IREE_RDG");
		}
	}

	private bool TryEnsureImportLibraryExists(string DllPath, string LibPath)
	{
		if (!File.Exists(DllPath))
		{
			Logger.LogWarning($"NNERuntimeIREE: Source DLL is missing: {DllPath}");
			return false;
		}

		try
		{
			string HashPath = Path.Combine(Path.GetDirectoryName(LibPath), Path.GetFileName(DllPath) + ".hash");

			// Make sure that we run when these change or get deleted
			ExternalDependencies.Add(DllPath);
			ExternalDependencies.Add(LibPath);
			ExternalDependencies.Add(HashPath);

			string CurrentHash = GetFileHash(DllPath);

			if (File.Exists(LibPath) && File.Exists(HashPath))
			{
				string StoredHash = File.ReadAllText(HashPath).Trim();
				if (CurrentHash == StoredHash)
				{
					return true;
				}
			}

			Stopwatch Timer = Stopwatch.StartNew();

			bool bSuccess = GenerateImportLibrary(DllPath, LibPath);

			Timer.Stop();
			Logger.LogInformation($"NNERuntimeIREE: Generate import library for {Path.GetFileName(DllPath)} took {Timer.ElapsedMilliseconds} ms.");

			if (bSuccess)
			{
				File.WriteAllText(HashPath, CurrentHash);

				return true;
			}

			return false;
		}
		catch (Exception Ex)
		{
			Logger.LogWarning($"NNERuntimeIREE: Exception while ensuring import library exists: {Ex.Message}");
			return false;
		}
	}

	private static string GetFileHash(string Filename)
	{
		using (var Md5 = MD5.Create())
		using (var Stream = File.OpenRead(Filename))
		{
			return BitConverter.ToString(Md5.ComputeHash(Stream)).Replace("-", "").ToLowerInvariant();
		}
	}

	private bool GenerateImportLibrary(string DllPath, string OutputLibPath)
	{
		string LLVMBinPath = Path.Combine(PluginDirectory, "Binaries", "ThirdParty", "IREE", "Windows");
		string ObjDumpExe = Path.Combine(LLVMBinPath, "llvm-objdump.exe");
		string LibExe = Path.Combine(LLVMBinPath, "llvm-lib.exe");

		if (!File.Exists(ObjDumpExe) || !File.Exists(LibExe))
		{
			Logger.LogWarning($"NNERuntimeIREE: Tools missing at path: {LLVMBinPath}");
			return false;
		}

		try
		{
			// Generate .def
			ProcessStartInfo DumpInfo = new ProcessStartInfo
			{
				FileName = ObjDumpExe,
				Arguments = $"-p \"{DllPath}\"",
				RedirectStandardOutput = true,
				UseShellExecute = false,
				CreateNoWindow = true
			};

			List<string> Exports = new List<string>();
			using (Process Proc = Process.Start(DumpInfo))
			{
				string Output = Proc.StandardOutput.ReadToEnd();
				Proc.WaitForExit();

				if (Proc.ExitCode != 0)
				{
					Logger.LogWarning($"NNERuntimeIREE: llvm-objdump.exe failed with exit code: {Proc.ExitCode}");
					return false;
				}

				foreach (Match M in LLVMExportPattern.Matches(Output))
				{
					string FuncName = M.Groups["func"].Value;
					if (!string.IsNullOrWhiteSpace(FuncName))
					{
						Exports.Add(FuncName);
					}
				}
			}

			if (Exports.Count == 0)
			{
				Logger.LogWarning("NNERuntimeIREE: No exports found in DLL.");
				return false;
			}

			// Create import library
			string TempDefPath = Path.GetTempFileName();

			try
			{
				List<string> DefContent =
				[
					$"LIBRARY \"{Path.GetFileName(DllPath)}\"",
					"EXPORTS",
					..Exports,
				];
				File.WriteAllLines(TempDefPath, DefContent);

				Directory.CreateDirectory(Path.GetDirectoryName(OutputLibPath));

				ProcessStartInfo LibInfo = new ProcessStartInfo
				{
					FileName = LibExe,
					Arguments = $"/nologo /def:\"{TempDefPath}\" /out:\"{OutputLibPath}\" /machine:x64",
					RedirectStandardOutput = true,
					UseShellExecute = false,
					CreateNoWindow = true
				};
				using (Process Proc = Process.Start(LibInfo))
				{
					string Output = Proc.StandardOutput.ReadToEnd();
					Proc.WaitForExit();

					if (Proc.ExitCode != 0)
					{
						Logger.LogWarning($"NNERuntimeIREE: llvm-lib.exe failed: {Output}");
						return false;
					}
				}
			}
			finally
			{
				if (File.Exists(TempDefPath))
				{
					File.Delete(TempDefPath);
				}
			}

			string ExpPath = Path.ChangeExtension(OutputLibPath, ".exp");
			if (File.Exists(ExpPath))
			{
				File.Delete(ExpPath);
			}

			return true;
		}
		catch (Exception Ex)
		{
			Logger.LogWarning($"NNERuntimeIREE: Failed to generate import library: {Ex.Message}");
			return false;
		}
	}
}
