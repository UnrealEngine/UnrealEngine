// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationTool;
using EpicGames.Core;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using UnrealBuildTool;

namespace Gauntlet
{
	/// <summary>Resolves the symbol-file path for a module. Return <see cref="string.Empty"/> if unavailable.</summary>
	public delegate string MobileSymbolPathResolver(UnrealTargetPlatform Platform, UnrealTargetConfiguration Configuration, UnrealBuildSource Build, string ModuleName);

	/// <summary>Resolves Android / iOS callstack frames against project-published symbols.</summary>
	public static class MobileSymbolicator
	{
		// Prefix on rewritten content so re-runs skip already-symbolicated logs.
		private const string SentinelLine = "[Symbolicated by Gauntlet.MobileSymbolicator]";

		// FAndroid/FApplePlatformStackWalk: "<Module>(0xOffset)!<Func> [<File>]"
		private static readonly Regex UnrealFrameSubstitutionRegex = new Regex(
			@"(?<module>[\w\-.]+)\((?<offset>0[xX][0-9A-Fa-f]+)\)!(?<func>.+?)\s+\[(?<file>[^\]]*)\]",
			RegexOptions.Compiled);
		private static readonly Regex UnrealFrameOffsetScanRegex = new Regex(
			@"(?<module>[\w\-.]+)\((?<offset>0[xX][0-9A-Fa-f]+)\)!",
			RegexOptions.Compiled);

		// Offset-prefixed frames: "0xOffset <Module>!<Func> [<File>]" — Android tombstone and iOS FApplePlatformStackWalk.
		// Module suffix is optional (iOS app names lack one) and func allows '[' for [Unknown]() placeholders.
		private static readonly Regex TombstoneFrameSubstitutionRegex = new Regex(
			@"(?<offset>0[xX][0-9A-Fa-f]+)\s+(?<module>[\w\-.]+)!(?<func>[^\r\n]+?)\s+\[(?<file>[^\]]*)\]",
			RegexOptions.Compiled);
		private static readonly Regex TombstoneFrameOffsetScanRegex = new Regex(
			@"(?<offset>0[xX][0-9A-Fa-f]+)\s+(?<module>[\w\-.]+)!",
			RegexOptions.Compiled);

		// Apple crash-report: "<frameNum> <module> 0xAbsAddr <module> + <decimal>" — offset is decimal, convert to hex.
		// Appears mid-line after a "LogIOS: Error: " prefix, so not anchored.
		private static readonly Regex AppleFrameSubstitutionRegex = new Regex(
			@"(?<=\s)(?<framenum>\d+)\s+(?<module>\S+)\s+(?<absaddr>0[xX][0-9A-Fa-f]+)\s+\S+\s+\+\s+(?<offset>\d+)(?=\s|$)",
			RegexOptions.Compiled);
		private static readonly Regex AppleFrameOffsetScanRegex = new Regex(
			@"(?<=\s)\d+\s+(?<module>\S+)\s+0[xX][0-9A-Fa-f]+\s+\S+\s+\+\s+(?<offset>\d+)(?=\s|$)",
			RegexOptions.Compiled);

		/// <summary>Emit each callstack on the log summary to the runner log.</summary>
		public static void LogSymbolicatedCallstacks(UnrealLog LogSummary)
		{
			if (LogSummary is null)
			{
				return;
			}

			if (LogSummary.FatalError is not null)
			{
				Log.Info("=== Symbolicated fatal callstack ===\n{Callstack}", LogSummary.FatalError.FormatForLog());
			}

			if (LogSummary.Ensures is not null)
			{
				int EnsureIndex = 0;
				foreach (UnrealLog.CallstackMessage Ensure in LogSummary.Ensures)
				{
					++EnsureIndex;
					Log.Info("=== Symbolicated ensure callstack #{Index} ===\n{Callstack}", EnsureIndex, Ensure.FormatForLog());
				}
			}
		}

		/// <summary>Overwrite the role's on-disk artifact log with symbolicated content.</summary>
		public static void PersistArtifactLog(UnrealRoleArtifacts Artifacts, string SymbolicatedContent)
		{
			if (Artifacts is null)
			{
				return;
			}

			// Use the path the session actually wrote the role log to. This may live outside ArtifactPath
			// (e.g. the Horde log folder on build machines) and its file name accounts for Dummy/CookServer roles.
			string LogPath = Artifacts.LogPath;
			if (string.IsNullOrEmpty(LogPath))
			{
				return;
			}

			try
			{
				if (File.Exists(LogPath))
				{
					File.WriteAllText(LogPath, SymbolicatedContent);
					Log.Info("MobileSymbolicator: rewrote artifact log {Path} with symbolicated frames.", LogPath);
				}
			}
			catch (Exception WriteException)
			{
				Log.Warning(KnownLogEvents.Gauntlet_TestEvent,
					"MobileSymbolicator: failed to rewrite artifact log {Path}: {Message}",
					LogPath, WriteException.Message);
			}
		}

		/// <summary>Rewrite every mobile callstack frame in <paramref name="LogContent"/>. Returns the input unchanged on non-mobile or no-op cases. Never throws.</summary>
		public static string SymbolicateLogContent(string LogContent, UnrealTargetPlatform? Platform, UnrealTargetConfiguration Configuration, UnrealBuildSource Build, MobileSymbolPathResolver SymbolPathResolver)
		{
			if (string.IsNullOrEmpty(LogContent) || Build is null || SymbolPathResolver is null)
			{
				return LogContent;
			}

			if (Platform != UnrealTargetPlatform.Android && Platform != UnrealTargetPlatform.IOS)
			{
				return LogContent;
			}

			if (LogContent.StartsWith(SentinelLine, StringComparison.Ordinal))
			{
				return LogContent;
			}

			Dictionary<string, HashSet<string>> OffsetsByModule = new Dictionary<string, HashSet<string>>(StringComparer.OrdinalIgnoreCase);
			foreach (Match ScanMatch in UnrealFrameOffsetScanRegex.Matches(LogContent))
			{
				AddOffset(OffsetsByModule, ScanMatch.Groups["module"].Value, ScanMatch.Groups["offset"].Value);
			}
			foreach (Match ScanMatch in TombstoneFrameOffsetScanRegex.Matches(LogContent))
			{
				AddOffset(OffsetsByModule, ScanMatch.Groups["module"].Value, ScanMatch.Groups["offset"].Value);
			}
			foreach (Match ScanMatch in AppleFrameOffsetScanRegex.Matches(LogContent))
			{
				if (ulong.TryParse(ScanMatch.Groups["offset"].Value, out ulong DecimalOffset))
				{
					AddOffset(OffsetsByModule, ScanMatch.Groups["module"].Value, $"0x{DecimalOffset:X}");
				}
			}

			if (OffsetsByModule.Count == 0)
			{
				return LogContent;
			}

			(string SymbolizerPath, SymbolizerKind SymbolizerType) = LocateSymbolizer();
			if (string.IsNullOrEmpty(SymbolizerPath))
			{
				Log.Warning(KnownLogEvents.Gauntlet_TestEvent,
					"MobileSymbolicator: no symbolizer found (NDKROOT={NdkRoot}); leaving callstacks unsymbolicated.",
					Environment.GetEnvironmentVariable("NDKROOT") ?? string.Empty);
				return LogContent;
			}

			Dictionary<string, Dictionary<string, FrameResolution>> ResolutionsByModule =
				new Dictionary<string, Dictionary<string, FrameResolution>>(StringComparer.OrdinalIgnoreCase);
			int ResolvedFrameCount = 0;
			int SkippedModuleCount = 0;

			foreach (KeyValuePair<string, HashSet<string>> ModulePair in OffsetsByModule)
			{
				string ModuleName = ModulePair.Key;
				HashSet<string> ModuleOffsets = ModulePair.Value;

				string SymbolFilePath;
				try
				{
					SymbolFilePath = SymbolPathResolver(Platform.Value, Configuration, Build, ModuleName) ?? string.Empty;
				}
				catch (Exception ResolverException)
				{
					Log.Warning(KnownLogEvents.Gauntlet_TestEvent,
						"MobileSymbolicator: symbol path resolver threw for module {Module}: {Message}",
						ModuleName, ResolverException.Message);
					++SkippedModuleCount;
					continue;
				}
				if (string.IsNullOrEmpty(SymbolFilePath))
				{
					Log.Warning(KnownLogEvents.Gauntlet_TestEvent,
						"MobileSymbolicator: no symbol file for module {Module} (platform {Platform}, config {Configuration}, CL {Changelist}); skipping {FrameCount} unique offset(s).",
						ModuleName, Platform.Value, Configuration, Build.Changelist, ModuleOffsets.Count);
					++SkippedModuleCount;
					continue;
				}

				Dictionary<string, FrameResolution> ResolutionsForModule = RunSymbolizerBatch(SymbolizerPath, SymbolizerType, SymbolFilePath, ModuleOffsets);
				if (ResolutionsForModule.Count == 0)
				{
					Log.Warning(KnownLogEvents.Gauntlet_TestEvent,
						"MobileSymbolicator: symbolizer returned no usable output for module {Module} (symbols at {SymbolPath}); skipping {FrameCount} unique offset(s).",
						ModuleName, SymbolFilePath, ModuleOffsets.Count);
					++SkippedModuleCount;
					continue;
				}

				ResolutionsByModule[ModuleName] = ResolutionsForModule;
				ResolvedFrameCount += ResolutionsForModule.Count;
			}

			if (ResolutionsByModule.Count == 0)
			{
				return LogContent;
			}

			// Patterns are mutually exclusive, so order is harmless.
			string Substituted = UnrealFrameSubstitutionRegex.Replace(LogContent, FrameMatch =>
			{
				string Module = FrameMatch.Groups["module"].Value;
				string Offset = FrameMatch.Groups["offset"].Value;
				if (ResolutionsByModule.TryGetValue(Module, out Dictionary<string, FrameResolution> Resolutions)
					&& Resolutions.TryGetValue(Offset, out FrameResolution Resolved))
				{
					return $"{Module}({Offset})!{Resolved.Function}  [{Resolved.FileLine}]";
				}
				return FrameMatch.Value;
			});
			Substituted = TombstoneFrameSubstitutionRegex.Replace(Substituted, FrameMatch =>
			{
				string Module = FrameMatch.Groups["module"].Value;
				string Offset = FrameMatch.Groups["offset"].Value;
				if (ResolutionsByModule.TryGetValue(Module, out Dictionary<string, FrameResolution> Resolutions)
					&& Resolutions.TryGetValue(Offset, out FrameResolution Resolved))
				{
					return $"{Offset} {Module}!{Resolved.Function}  [{Resolved.FileLine}]";
				}
				return FrameMatch.Value;
			});
			Substituted = AppleFrameSubstitutionRegex.Replace(Substituted, FrameMatch =>
			{
				string Module = FrameMatch.Groups["module"].Value;
				string AbsAddr = FrameMatch.Groups["absaddr"].Value;
				if (!ulong.TryParse(FrameMatch.Groups["offset"].Value, out ulong DecimalOffset))
				{
					return FrameMatch.Value;
				}
				string HexOffset = $"0x{DecimalOffset:X}";
				if (ResolutionsByModule.TryGetValue(Module, out Dictionary<string, FrameResolution> Resolutions)
					&& Resolutions.TryGetValue(HexOffset, out FrameResolution Resolved))
				{
					return $"{AbsAddr} {Module}({HexOffset})!{Resolved.Function}  [{Resolved.FileLine}]";
				}
				return FrameMatch.Value;
			});

			Log.Info("MobileSymbolicator: resolved {ResolvedFrames} unique offset(s) across {ModuleCount} module(s); {SkippedModuleCount} module(s) skipped.",
				ResolvedFrameCount, ResolutionsByModule.Count, SkippedModuleCount);

			return SentinelLine + Environment.NewLine + Substituted;
		}

		private sealed record FrameResolution(string Function, string FileLine);

		private static void AddOffset(Dictionary<string, HashSet<string>> OffsetsByModule, string Module, string Offset)
		{
			if (!OffsetsByModule.TryGetValue(Module, out HashSet<string> OffsetSet))
			{
				OffsetSet = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
				OffsetsByModule[Module] = OffsetSet;
			}
			OffsetSet.Add(Offset);
		}

		private enum SymbolizerKind { LlvmSymbolizer, Atos }

		// Windows: NDK llvm-symbolizer. macOS: prefer llvm-symbolizer, fall back to atos.
		private static (string Path, SymbolizerKind Kind) LocateSymbolizer()
		{
			if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
			{
				string NdkRoot = Environment.GetEnvironmentVariable("NDKROOT");
				if (string.IsNullOrEmpty(NdkRoot))
				{
					NdkRoot = Environment.GetEnvironmentVariable("ANDROID_NDK_ROOT");
				}
				if (string.IsNullOrEmpty(NdkRoot))
				{
					return (string.Empty, SymbolizerKind.LlvmSymbolizer);
				}

				string CandidatePath = Path.Combine(NdkRoot, "toolchains", "llvm", "prebuilt", "windows-x86_64", "bin", "llvm-symbolizer.exe");
				return (File.Exists(CandidatePath) ? CandidatePath : string.Empty, SymbolizerKind.LlvmSymbolizer);
			}

			if (RuntimeInformation.IsOSPlatform(OSPlatform.OSX))
			{
				// atos can't read DWARF 5 / GNU call-site attributes ("Unhandled dwarf attribute 83") so file:line is lost.
				string[] LlvmCandidates = new[] {
					ResolveViaXcrun("llvm-symbolizer"),
					"/opt/homebrew/opt/llvm/bin/llvm-symbolizer",
					"/usr/local/opt/llvm/bin/llvm-symbolizer",
					"/opt/homebrew/bin/llvm-symbolizer",
					"/usr/local/bin/llvm-symbolizer",
					"/usr/bin/llvm-symbolizer",
				};
				string LlvmPath = LlvmCandidates.Where(P => !string.IsNullOrEmpty(P)).FirstOrDefault(File.Exists);
				if (!string.IsNullOrEmpty(LlvmPath))
				{
					return (LlvmPath, SymbolizerKind.LlvmSymbolizer);
				}

				string AtosPath = ResolveViaXcrun("atos");
				if (string.IsNullOrEmpty(AtosPath))
				{
					AtosPath = new[] { "/usr/bin/atos", "/usr/local/bin/atos" }.FirstOrDefault(File.Exists) ?? string.Empty;
				}
				Log.Warning(KnownLogEvents.Gauntlet_TestEvent,
					"MobileSymbolicator: llvm-symbolizer not found (searched: {Candidates}); falling back to atos. " +
					"atos may return symbol-only resolution on dSYMs with DWARF 5 attributes.",
					string.Join(", ", LlvmCandidates.Where(P => !string.IsNullOrEmpty(P))));
				return (AtosPath, SymbolizerKind.Atos);
			}

			return (string.Empty, SymbolizerKind.LlvmSymbolizer);
		}

		private static string ResolveViaXcrun(string ToolName)
		{
			try
			{
				ProcessStartInfo XcrunInfo = new ProcessStartInfo("xcrun", $"--find {ToolName}")
				{
					RedirectStandardOutput = true,
					RedirectStandardError = true,
					UseShellExecute = false,
					CreateNoWindow = true,
				};
				using Process XcrunProcess = Process.Start(XcrunInfo);
				if (XcrunProcess is null)
				{
					return string.Empty;
				}
				string XcrunOutput = XcrunProcess.StandardOutput.ReadToEnd().Trim();
				XcrunProcess.WaitForExit(5000);
				return File.Exists(XcrunOutput) ? XcrunOutput : string.Empty;
			}
			catch (Exception)
			{
				return string.Empty;
			}
		}

		/// <summary>Symlink a flat dSYM under a non-".dSYM" name so atos treats it as a plain Mach-O instead of drilling in as a bundle.</summary>
		public static string AliasFlatDsym(string FlatDsymPath, string ModuleName)
		{
			if (string.IsNullOrEmpty(FlatDsymPath) || !File.Exists(FlatDsymPath))
			{
				return string.Empty;
			}

			string AliasPath = Path.Combine(Path.GetTempPath(), "MobileSymbolicator", ModuleName);
			try
			{
				Directory.CreateDirectory(Path.GetDirectoryName(AliasPath));
				// Replace any leftover from a previous run — its target may have been evicted.
				try { File.Delete(AliasPath); } catch { }
				File.CreateSymbolicLink(AliasPath, FlatDsymPath);
				return AliasPath;
			}
			catch (Exception AliasException)
			{
				Log.Warning(KnownLogEvents.Gauntlet_TestEvent,
					"MobileSymbolicator: failed to alias flat dSYM {FlatPath} -> {AliasPath}: {Message}",
					FlatDsymPath, AliasPath, AliasException.Message);
				return FlatDsymPath;
			}
		}

		private static Dictionary<string, FrameResolution> RunSymbolizerBatch(string SymbolizerPath, SymbolizerKind Kind, string SymbolFilePath, HashSet<string> Offsets)
		{
			Dictionary<string, FrameResolution> Resolutions = new Dictionary<string, FrameResolution>(StringComparer.OrdinalIgnoreCase);
			List<string> OrderedOffsets = Offsets.ToList();

			string Args = Kind == SymbolizerKind.Atos
				? $"-o \"{SymbolFilePath}\" -arch arm64 -offset"
				: $"--obj=\"{SymbolFilePath}\" --demangle --inlines --pretty-print";

			ProcessStartInfo SymbolizerInfo = new ProcessStartInfo(SymbolizerPath, Args)
			{
				RedirectStandardInput = true,
				RedirectStandardOutput = true,
				RedirectStandardError = true,
				UseShellExecute = false,
				CreateNoWindow = true,
			};

			StringBuilder StdoutBuffer = new StringBuilder();
			StringBuilder StderrBuffer = new StringBuilder();

			try
			{
				using Process SymbolizerProcess = Process.Start(SymbolizerInfo);
				if (SymbolizerProcess is null)
				{
					return Resolutions;
				}

				SymbolizerProcess.OutputDataReceived += (Sender, EventArgs) =>
				{
					StdoutBuffer.AppendLine(EventArgs.Data ?? string.Empty);
				};
				SymbolizerProcess.ErrorDataReceived += (Sender, EventArgs) =>
				{
					if (EventArgs.Data is not null)
					{
						StderrBuffer.AppendLine(EventArgs.Data);
					}
				};
				SymbolizerProcess.BeginOutputReadLine();
				SymbolizerProcess.BeginErrorReadLine();

				foreach (string Offset in OrderedOffsets)
				{
					SymbolizerProcess.StandardInput.WriteLine(Offset);
				}
				SymbolizerProcess.StandardInput.Close();

				if (!SymbolizerProcess.WaitForExit(60_000))
				{
					try { SymbolizerProcess.Kill(); } catch { }
					Log.Warning(KnownLogEvents.Gauntlet_TestEvent,
						"MobileSymbolicator: llvm-symbolizer timed out after 60s for {SymbolFile}.", SymbolFilePath);
					return Resolutions;
				}
			}
			catch (Exception SymbolizerException)
			{
				Log.Warning(KnownLogEvents.Gauntlet_TestEvent,
					"MobileSymbolicator: llvm-symbolizer failed for {SymbolFile}: {Message}",
					SymbolFilePath, SymbolizerException.Message);
				return Resolutions;
			}

			List<string> RecordsPerOffset = Kind == SymbolizerKind.Atos
				? StdoutBuffer.ToString().Split('\n').Select(L => L.TrimEnd('\r')).Where(L => L.Length > 0).ToList()
				: SplitSymbolizerOutput(StdoutBuffer.ToString());

			string StderrText = StderrBuffer.ToString().Trim();
			if (RecordsPerOffset.Count == 0)
			{
				Log.Info("MobileSymbolicator: symbolizer produced no stdout for {SymbolFile}; stderr: {Stderr}",
					SymbolFilePath, StderrText);
			}
			else if (Kind == SymbolizerKind.Atos)
			{
				int SampleCount = Math.Min(3, RecordsPerOffset.Count);
				string Sample = string.Join(" | ", RecordsPerOffset.Take(SampleCount));
				Log.Info("MobileSymbolicator: atos returned {RecordCount} record(s) for {SymbolFile}; first {SampleCount}: {Sample}",
					RecordsPerOffset.Count, SymbolFilePath, SampleCount, Sample);
				if (StderrText.Length > 0)
				{
					Log.Info("MobileSymbolicator: atos stderr for {SymbolFile}: {Stderr}", SymbolFilePath, StderrText);
				}
			}

			for (int Index = 0; Index < OrderedOffsets.Count && Index < RecordsPerOffset.Count; ++Index)
			{
				string Record = RecordsPerOffset[Index];
				if (string.IsNullOrWhiteSpace(Record))
				{
					continue;
				}

				FrameResolution Resolved = Kind == SymbolizerKind.Atos ? ParseAtosRecord(Record) : ParseFrameRecord(Record);
				if (Resolved is not null)
				{
					Resolutions[OrderedOffsets[Index]] = Resolved;
				}
			}

			return Resolutions;
		}

		// --pretty-print separates each address's output with a blank line.
		private static List<string> SplitSymbolizerOutput(string CombinedOutput)
		{
			return CombinedOutput.Replace("\r\n", "\n")
				.Split(new[] { "\n\n" }, StringSplitOptions.RemoveEmptyEntries)
				.Select(Record => Record.Trim())
				.Where(Record => Record.Length > 0)
				.ToList();
		}

		// atos: "<func> (in <module>) (<file>:<line>)", or just "<func> (in <module>)" without DWARF.
		private static FrameResolution ParseAtosRecord(string Record)
		{
			string Trimmed = Record.Trim();
			Match FullMatch = Regex.Match(Trimmed, @"^(?<func>.+?)\s+\(in\s+\S+\)\s+\((?<file>[^)]+)\)$");
			if (FullMatch.Success)
			{
				return new FrameResolution(FullMatch.Groups["func"].Value.Trim(), FullMatch.Groups["file"].Value.Trim());
			}
			Match FuncOnly = Regex.Match(Trimmed, @"^(?<func>.+?)\s+\(in\s+\S+\)$");
			if (FuncOnly.Success)
			{
				return new FrameResolution(FuncOnly.Groups["func"].Value.Trim(), "Unknown File");
			}
			return new FrameResolution(Trimmed, "Unknown File");
		}

		private static FrameResolution ParseFrameRecord(string Record)
		{
			// "<func> at <file>:<line>:<col>" with optional "(inlined by)" continuations — take the leaf.
			string LeafLine = Record.Split('\n', 2)[0];

			int AtIndex = LeafLine.LastIndexOf(" at ", StringComparison.Ordinal);
			if (AtIndex < 0)
			{
				return new FrameResolution(LeafLine.Trim(), "Unknown File");
			}

			string FunctionPart = LeafLine.Substring(0, AtIndex).Trim();
			string FileLinePart = LeafLine.Substring(AtIndex + 4).Trim();

			// Unreal log frames end at :line, not :col.
			int LastColon = FileLinePart.LastIndexOf(':');
			int PenultimateColon = LastColon > 0 ? FileLinePart.LastIndexOf(':', LastColon - 1) : -1;
			if (PenultimateColon > 0 && int.TryParse(FileLinePart.AsSpan(LastColon + 1), out _))
			{
				FileLinePart = FileLinePart.Substring(0, LastColon);
			}

			if (string.IsNullOrEmpty(FunctionPart) || FunctionPart == "??")
			{
				FunctionPart = "[Unknown]";
			}
			if (string.IsNullOrEmpty(FileLinePart) || FileLinePart.StartsWith("??", StringComparison.Ordinal))
			{
				FileLinePart = "Unknown File";
			}

			return new FrameResolution(FunctionPart, FileLinePart);
		}
	}
}
