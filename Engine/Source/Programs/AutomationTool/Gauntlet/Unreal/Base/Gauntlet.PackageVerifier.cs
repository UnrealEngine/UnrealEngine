// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.RegularExpressions;
using UnrealBuildTool;

namespace Gauntlet
{
	/// <summary>
	/// How much a package check message matters to the test that reports it
	/// </summary>
	public enum PackageCheckSeverity
	{
		/// <summary>Diagnostic detail for someone reading the log</summary>
		Info,

		/// <summary>Something the report should show that does not fail the test</summary>
		Warning,

		/// <summary>The package is not what the platform needs</summary>
		Failure,
	}

	/// <summary>
	/// One message of a package check: a structured message template ("{File} is missing from {Dir}") and its arguments,
	/// so the test can report it through the Reporter with the template intact
	/// </summary>
	public sealed class PackageCheckMessage
	{
		/// <summary>How much the message matters</summary>
		public PackageCheckSeverity Severity { get; }

		/// <summary>Message template with named placeholders, as Reporter and Log take it</summary>
		public string Format { get; }

		/// <summary>Values for the placeholders, in order</summary>
		public object[] Args { get; }

		/// <summary>
		/// Creates a message
		/// </summary>
		public PackageCheckMessage(PackageCheckSeverity InSeverity, string InFormat, params object[] InArgs)
		{
			Severity = InSeverity;
			Format = InFormat ?? throw new ArgumentNullException(nameof(InFormat));
			Args = InArgs ?? Array.Empty<object>();
		}

		private static readonly Regex PlaceholderPattern = new Regex(@"\{([^{}:]+)(?::([^{}]+))?\}");

		/// <summary>
		/// The message with its placeholders filled in order, for tests and exception text
		/// </summary>
		public override string ToString()
		{
			int Index = 0;
			return PlaceholderPattern.Replace(Format, Placeholder =>
			{
				if (Index >= Args.Length)
				{
					return Placeholder.Value;
				}
				object Value = Args[Index++];
				string ValueFormat = Placeholder.Groups[2].Success ? Placeholder.Groups[2].Value : null;
				return Value is IFormattable Formattable && ValueFormat != null
					? Formattable.ToString(ValueFormat, System.Globalization.CultureInfo.InvariantCulture)
					: Convert.ToString(Value, System.Globalization.CultureInfo.InvariantCulture);
			});
		}
	}

	/// <summary>
	/// The outcome of a package check: its messages in the order they were found. The check failed when any message is a failure.
	/// </summary>
	public sealed class PackageCheckResult
	{
		private readonly List<PackageCheckMessage> MessageList = new List<PackageCheckMessage>();

		/// <summary>Every message, in the order it was added</summary>
		public IReadOnlyList<PackageCheckMessage> Messages => MessageList;

		/// <summary>The failure messages</summary>
		public IEnumerable<PackageCheckMessage> Failures => MessageList.Where(Message => Message.Severity == PackageCheckSeverity.Failure);

		/// <summary>The warning messages</summary>
		public IEnumerable<PackageCheckMessage> Warnings => MessageList.Where(Message => Message.Severity == PackageCheckSeverity.Warning);

		/// <summary>True when no failure was added</summary>
		public bool Passed => !Failures.Any();

		/// <summary>Adds a failure</summary>
		public void AddFailure(string Format, params object[] Args) => MessageList.Add(new PackageCheckMessage(PackageCheckSeverity.Failure, Format, Args));

		/// <summary>Adds a warning</summary>
		public void AddWarning(string Format, params object[] Args) => MessageList.Add(new PackageCheckMessage(PackageCheckSeverity.Warning, Format, Args));

		/// <summary>Adds a diagnostic detail</summary>
		public void AddInfo(string Format, params object[] Args) => MessageList.Add(new PackageCheckMessage(PackageCheckSeverity.Info, Format, Args));
	}

	/// <summary>
	/// Checks the package a platform's packaging step produced: what the package output must hold for the client to run.
	/// One implementation per platform, in that platform's Gauntlet folder (Platform/&lt;Platform&gt; or Engine/Platforms/&lt;Platform&gt;/...),
	/// found by reflection and chosen with <see cref="PackageVerifiers.Select(IEnumerable{IPackageVerifier}, UnrealTargetPlatform, string)"/>.
	/// Implementations return their findings, or raise <see cref="PackageVerifierException"/> when they can't check (no build of their
	/// kind, invalid options): that is a harness problem, not a package one. They never report or log a failure themselves.
	/// Implementations need a public parameterless constructor, otherwise discovery skips them.
	/// </summary>
	public interface IPackageVerifier
	{
		/// <summary>Name a test passes in -PackageVerifier= to choose this verifier, e.g. "Android"</summary>
		string Name { get; }

		/// <summary>True if this verifier checks packages built for the given platform</summary>
		bool CanSupportPlatform(UnrealTargetPlatform Platform);

		/// <summary>
		/// Reads this verifier's own options from the test's arguments. Raises <see cref="PackageVerifierException"/> when they are
		/// invalid; the test then fails to start.
		/// </summary>
		void ApplyArguments(string[] Arguments);

		/// <summary>
		/// Checks the package output of the client's build (the build the session installs from). A check that ran adds at least one
		/// message; a result with none means nothing was checked (<see cref="PackageVerifiers.RequireFindings"/>).
		/// </summary>
		PackageCheckResult VerifyPackageOutput(UnrealAppConfig ClientConfig);

		/// <summary>
		/// What removes the installed package after the run. The default, <see cref="NoPackageRemoval"/>, removes nothing, for platforms
		/// that run the package where it was staged. A platform that installs the package on the device returns its own check.
		/// </summary>
		IPackageRemovalCheck RemovalCheck => NoPackageRemoval.Instance;
	}

	/// <summary>
	/// Removes the installed package from the client's device after the run and checks it is gone. A concern of its own, supplied by
	/// the platform's package verifier (<see cref="IPackageVerifier.RemovalCheck"/>).
	/// </summary>
	public interface IPackageRemovalCheck
	{
		/// <summary>
		/// Removes the client's installed package from its device and checks the device no longer lists it. ClientInstall is null when
		/// the session holds no install for the client. Raises <see cref="PackageVerifierException"/> when it can't remove (no install
		/// of its kind).
		/// </summary>
		PackageCheckResult RemoveAndVerify(IAppInstall ClientInstall);
	}

	/// <summary>
	/// The neutral removal check: the package stays where it was staged, so there is nothing to remove
	/// </summary>
	public sealed class NoPackageRemoval : IPackageRemovalCheck
	{
		/// <summary>The one instance; it holds no state</summary>
		public static readonly NoPackageRemoval Instance = new NoPackageRemoval();

		private NoPackageRemoval()
		{
		}

		/// <summary>Removes nothing and says so</summary>
		public PackageCheckResult RemoveAndVerify(IAppInstall ClientInstall)
		{
			PackageCheckResult Result = new PackageCheckResult();
			Result.AddInfo("Package removal check: nothing to remove, this platform runs the package where it was staged");
			return Result;
		}
	}

	/// <summary>
	/// Raised when no package verifier can be chosen for a test, or a verifier or removal check can't do its check (no build or
	/// install of its kind, invalid options, no findings). A harness problem: the test reports it as an interrupt, not a package failure.
	/// </summary>
	public class PackageVerifierException : TestException
	{
		/// <summary>
		/// Creates the exception with its message
		/// </summary>
		public PackageVerifierException(string Message)
			: base(Message)
		{
		}

		/// <summary>
		/// Creates the exception with its message and the exception that caused it
		/// </summary>
		public PackageVerifierException(string Message, Exception InnerException)
			: base(Message, InnerException)
		{
		}
	}

	/// <summary>
	/// Discovery and selection of package verifiers.
	/// Selection rules: -PackageVerifier=&lt;Name&gt; chooses any discovered verifier by name (two with that name is an error that names
	/// both types). Without a name only engine verifiers (compiled into the Gauntlet assembly, platform folders included) are candidates,
	/// and exactly one of them must support the client platform. A verifier in project scripts is used only when named, so a verifier
	/// another project compiles into the same run can't change the verifier chosen for runs that don't name it. A verifier whose constructor
	/// throws stops selection with a <see cref="PackageVerifierException"/> that names its type.
	/// </summary>
	public static class PackageVerifiers
	{
		/// <summary>
		/// A new instance of every package verifier in the loaded automation assemblies, project scripts included, in type-name order.
		/// Not cached: a verifier holds the options of the test that applied them, so each test gets its own instances.
		/// </summary>
		public static IReadOnlyList<IPackageVerifier> FindAll()
		{
			return Instantiate(Utils.InterfaceHelpers.FindTypes<IPackageVerifier>(true));
		}

		/// <summary>
		/// One instance of each concrete verifier type with a public parameterless constructor, in type-name order so that selection and
		/// its messages don't depend on reflection order. Other types are skipped, as Utils.InterfaceHelpers.FindImplementations does.
		/// </summary>
		internal static IReadOnlyList<IPackageVerifier> Instantiate(IEnumerable<Type> Types)
		{
			return (Types ?? Enumerable.Empty<Type>())
				.Where(VerifierType => typeof(IPackageVerifier).IsAssignableFrom(VerifierType) && !VerifierType.IsAbstract && !VerifierType.IsInterface
					&& VerifierType.GetConstructor(Type.EmptyTypes) != null)
				.Distinct()
				.OrderBy(VerifierType => VerifierType.FullName, StringComparer.Ordinal)
				.Select(Create)
				.ToList();
		}

		/// <summary>A new instance of the verifier type; a constructor that throws is a harness problem named by its type</summary>
		private static IPackageVerifier Create(Type VerifierType)
		{
			try
			{
				return (IPackageVerifier)Activator.CreateInstance(VerifierType);
			}
			catch (TargetInvocationException Ex) when (Ex.InnerException != null)
			{
				throw new PackageVerifierException($"Package verifier {VerifierType.FullName} could not be created: {Ex.InnerException.GetType().Name}: {Ex.InnerException.Message}", Ex.InnerException);
			}
		}

		/// <summary>
		/// True for a verifier compiled into the Gauntlet assembly (the engine's and the platform folders'): one that can be chosen by platform
		/// </summary>
		public static bool IsEngineVerifier(IPackageVerifier Verifier)
		{
			return Verifier != null && Verifier.GetType().Assembly == typeof(IPackageVerifier).Assembly;
		}

		/// <summary>
		/// Chooses the verifier for a client platform by the rules in the class summary.
		/// Raises <see cref="PackageVerifierException"/> when the name is unknown or taken by two verifiers, the named verifier does not
		/// support the platform, or not exactly one engine verifier supports it.
		/// </summary>
		public static IPackageVerifier Select(IEnumerable<IPackageVerifier> Candidates, UnrealTargetPlatform Platform, string Override)
		{
			return Select(Candidates, Platform, Override, IsEngineVerifier);
		}

		/// <summary>
		/// <see cref="Select(IEnumerable{IPackageVerifier}, UnrealTargetPlatform, string)"/> with the "can be chosen by platform" test passed in
		/// </summary>
		internal static IPackageVerifier Select(IEnumerable<IPackageVerifier> Candidates, UnrealTargetPlatform Platform, string Override, Func<IPackageVerifier, bool> IsPlatformDefault)
		{
			List<IPackageVerifier> All = (Candidates ?? Enumerable.Empty<IPackageVerifier>()).Where(Verifier => Verifier != null).ToList();
			string Available = All.Count > 0 ? string.Join(", ", All.Select(Verifier => Verifier.Name).OrderBy(Name => Name, StringComparer.OrdinalIgnoreCase)) : "none";

			if (!string.IsNullOrWhiteSpace(Override))
			{
				string Name = Override.Trim();
				List<IPackageVerifier> Named = All.Where(Verifier => string.Equals(Verifier.Name, Name, StringComparison.OrdinalIgnoreCase)).ToList();
				if (Named.Count == 0)
				{
					throw new PackageVerifierException($"No package verifier is named '{Name}'. Available: {Available}");
				}
				if (Named.Count > 1)
				{
					throw new PackageVerifierException($"More than one package verifier is named '{Name}' ({DescribeTypes(Named)}); rename one");
				}
				if (!Named[0].CanSupportPlatform(Platform))
				{
					throw new PackageVerifierException($"Package verifier '{Named[0].Name}' does not support {Platform} packages");
				}
				return Named[0];
			}

			List<IPackageVerifier> Supporting = All.Where(Verifier => Verifier.CanSupportPlatform(Platform)).ToList();
			List<IPackageVerifier> Defaults = Supporting.Where(IsPlatformDefault).ToList();
			if (Defaults.Count == 0)
			{
				string ByName = Supporting.Count > 0
					? $"; project verifiers that do: {string.Join(", ", Supporting.Select(Verifier => Verifier.Name))} (choose one with -PackageVerifier=<Name>)"
					: "";
				throw new PackageVerifierException($"No engine package verifier supports {Platform} packages{ByName}. Available: {Available}");
			}
			if (Defaults.Count > 1)
			{
				throw new PackageVerifierException($"More than one engine package verifier supports {Platform} packages ({DescribeTypes(Defaults)}); choose one with -PackageVerifier=<Name>");
			}
			return Defaults[0];
		}

		/// <summary>
		/// Returns Result when it holds at least one message. A check that returns none looked at nothing, and passing it would pass a
		/// package nobody checked, so this raises <see cref="PackageVerifierException"/> (a harness problem) instead.
		/// </summary>
		public static PackageCheckResult RequireFindings(PackageCheckResult Result, string CheckName, string VerifierName)
		{
			if (Result == null || Result.Messages.Count == 0)
			{
				throw new PackageVerifierException($"{CheckName}: package verifier '{VerifierName}' returned no findings, so nothing was checked");
			}
			return Result;
		}

		/// <summary>
		/// How the host's file system compares file names: exactly on Linux, ignoring case on Windows and Mac (their default volumes).
		/// The disk readers list folders with it, so a name that differs only in case counts as present only where the file system says so.
		/// </summary>
		internal static StringComparer HostFileNameComparer => OperatingSystem.IsLinux() ? StringComparer.Ordinal : StringComparer.OrdinalIgnoreCase;

		/// <summary>
		/// Reads the package output on the host. A folder that changes or can't be listed while it is read shows nothing about the
		/// package, so an IOException or access error becomes a <see cref="PackageVerifierException"/> (a harness problem).
		/// </summary>
		internal static T ReadPackageOutput<T>(string Dir, Func<T> Read)
		{
			try
			{
				return Read();
			}
			catch (Exception Ex) when (Ex is IOException || Ex is UnauthorizedAccessException)
			{
				throw new PackageVerifierException($"Package output check: could not read {Dir}: {Ex.Message}");
			}
		}

		private static string DescribeTypes(IEnumerable<IPackageVerifier> Verifiers)
		{
			return string.Join(", ", Verifiers.Select(Verifier => $"{Verifier.Name}: {Verifier.GetType().FullName}").OrderBy(Text => Text, StringComparer.Ordinal));
		}
	}

	/// <summary>
	/// What a staged package folder holds: every file with its size, the staging manifests and, when staging moved them to the
	/// separate debug folder, that folder's files. The only part of the staged package check that reads the disk.
	/// </summary>
	public sealed class StagedPackageSnapshot
	{
		/// <summary>Staging manifests every staged package holds (CopyBuildToStagingDirectory.Automation.cs CopyUsingStagingManifest)</summary>
		public const string NonUFSManifestName = "NonUFSFiles";

		/// <summary>Staging manifest whose files are packed instead of copied when the package uses a pak</summary>
		public const string UFSManifestName = "UFSFiles";

		/// <summary>Staging manifest of the debug files, copied to the DebugStageDirectory (CopyOrWriteManifestFilesToStageDir)</summary>
		public const string DebugManifestName = "DebugFiles";

		/// <summary>
		/// With -SeparateDebugInfo staging writes the manifests and debug files to a sibling folder named after the stage folder plus
		/// this suffix (DeploymentContext.cs DebugStageDirectory, FinalCookPlatform + "Debug")
		/// </summary>
		public const string DebugStageDirectorySuffix = "Debug";

		/// <summary>The stage folder, for messages</summary>
		public string StageDir { get; internal set; } = "";

		/// <summary>Platform name in the manifest file names, Manifest_&lt;Name&gt;_&lt;Platform&gt;.txt</summary>
		public string PlatformName { get; internal set; } = "";

		/// <summary>True when the stage folder exists</summary>
		public bool StageDirExists { get; internal set; }

		/// <summary>Client executable, relative to the stage folder with forward slashes</summary>
		public string ExecutablePath { get; internal set; } = "";

		/// <summary>Every file in the stage folder: path relative to it with forward slashes, and size in bytes</summary>
		public Dictionary<string, long> Files { get; internal set; } = new Dictionary<string, long>(StringComparer.OrdinalIgnoreCase);

		/// <summary>Folder the manifests were read from: the stage folder, or the separate debug folder when the stage folder has none</summary>
		public string ManifestDir { get; internal set; } = "";

		/// <summary>True when the manifests came from the separate debug folder</summary>
		public bool ManifestsInDebugDir { get; internal set; }

		/// <summary>Each manifest file name and the paths it lists (first tab-separated field of each non-empty line)</summary>
		public Dictionary<string, List<string>> Manifests { get; internal set; } = new Dictionary<string, List<string>>(StringComparer.OrdinalIgnoreCase);

		/// <summary>Manifests that could not be read, with the reason</summary>
		public Dictionary<string, string> UnreadableManifests { get; internal set; } = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);

		/// <summary>Files of the separate debug folder when the manifests came from it, else empty</summary>
		public HashSet<string> DebugDirFiles { get; internal set; } = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

		/// <summary>
		/// Reads a stage folder. Each Manifest_&lt;Name&gt;_&lt;Platform&gt;.txt line is "&lt;path relative to the stage folder&gt;\t&lt;timestamp or MD5&gt;"
		/// (CopyBuildToStagingDirectory.Automation.cs DumpTargetManifest). The manifests are written to the DebugStageDirectory
		/// (CopyBuildToStagingDirectory.Automation.cs, CopyUsingStagingManifest), which is the stage folder itself unless -SeparateDebugInfo
		/// moves it to the sibling &lt;stage folder&gt;Debug. The sibling is read only when the stage folder has no manifests at all, so a
		/// leftover sibling can't replace current manifests. An unreadable manifest is recorded; a folder that can't be listed raises IOException.
		/// </summary>
		/// <param name="StageDir">The staged build folder</param>
		/// <param name="ExecutablePath">The client executable, absolute or relative to the stage folder</param>
		/// <param name="PlatformName">Platform name in the manifest file names</param>
		public static StagedPackageSnapshot Read(string StageDir, string ExecutablePath, string PlatformName)
		{
			StagedPackageSnapshot Snapshot = new StagedPackageSnapshot
			{
				StageDir = StageDir,
				PlatformName = PlatformName,
				ManifestDir = StageDir,
				StageDirExists = Directory.Exists(StageDir),
				Files = new Dictionary<string, long>(PackageVerifiers.HostFileNameComparer),
			};
			if (!Snapshot.StageDirExists)
			{
				return Snapshot;
			}

			Snapshot.ExecutablePath = ToStagedPath(StageDir, Path.Combine(StageDir, ExecutablePath ?? ""));
			foreach (FileInfo File in new DirectoryInfo(StageDir).EnumerateFiles("*", SearchOption.AllDirectories))
			{
				Snapshot.Files[ToStagedPath(StageDir, File.FullName)] = File.Length;
			}

			string ManifestPattern = "Manifest_*_" + PlatformName + ".txt";
			List<string> ManifestPaths = Directory.EnumerateFiles(StageDir, ManifestPattern).ToList();
			string DebugStageDir = Path.TrimEndingDirectorySeparator(StageDir) + DebugStageDirectorySuffix;
			if (ManifestPaths.Count == 0 && Directory.Exists(DebugStageDir))
			{
				Snapshot.ManifestDir = DebugStageDir;
				Snapshot.ManifestsInDebugDir = true;
				ManifestPaths = Directory.EnumerateFiles(DebugStageDir, ManifestPattern).ToList();
				Snapshot.DebugDirFiles = new HashSet<string>(Directory.EnumerateFiles(DebugStageDir, "*", SearchOption.AllDirectories).Select(FilePath => ToStagedPath(DebugStageDir, FilePath)), PackageVerifiers.HostFileNameComparer);
			}

			foreach (string ManifestPath in ManifestPaths)
			{
				string ManifestName = Path.GetFileName(ManifestPath);
				try
				{
					Snapshot.Manifests[ManifestName] = File.ReadLines(ManifestPath).Select(Line => Line.Split('\t')[0].Trim()).Where(Name => Name.Length > 0).ToList();
				}
				catch (Exception Ex) when (Ex is IOException || Ex is UnauthorizedAccessException)
				{
					Snapshot.UnreadableManifests[ManifestName] = Ex.Message;
				}
			}

			return Snapshot;
		}

		/// <summary>
		/// Path relative to the stage folder with forward slashes, the form the staging manifests use
		/// </summary>
		public static string ToStagedPath(string StageDir, string FilePath)
		{
			return Path.GetRelativePath(StageDir, Path.GetFullPath(FilePath)).Replace('\\', '/');
		}
	}

	/// <summary>
	/// Package verifier for platforms whose packaging stages a folder with UAT's staging manifests: every file the manifests list
	/// must be staged (packed files excepted when the package uses containers), the containers on disk must be whole, and the client
	/// executable must be there. A platform opts in with a subclass that names its platform; the check itself is platform-neutral.
	/// </summary>
	public abstract class StagedPackageVerifier : IPackageVerifier
	{
		/// <summary>The platform whose staged packages this verifier checks</summary>
		protected abstract UnrealTargetPlatform Platform { get; }

		/// <inheritdoc/>
		public virtual string Name => Platform.ToString();

		/// <inheritdoc/>
		public virtual bool CanSupportPlatform(UnrealTargetPlatform InPlatform) => InPlatform == Platform;

		/// <summary>A staged package needs no options</summary>
		public virtual void ApplyArguments(string[] Arguments)
		{
		}

		/// <summary>
		/// Checks the client's staged build folder. Raises <see cref="PackageVerifierException"/> when the client has no staged build.
		/// </summary>
		public virtual PackageCheckResult VerifyPackageOutput(UnrealAppConfig ClientConfig)
		{
			if (ClientConfig?.Build is not StagedBuild Build)
			{
				// The session resolved no build of this kind: a harness problem, not a package one
				throw new PackageVerifierException($"Package output check: the client has no staged {Platform} build (got {ClientConfig?.Build?.GetType().Name ?? "none"})");
			}

			Log.Info("Package output check in {Dir}", Build.BuildPath);
			return Evaluate(PackageVerifiers.ReadPackageOutput(Build.BuildPath, () => StagedPackageSnapshot.Read(Build.BuildPath, Build.ExecutablePath, Platform.ToString())));
		}

		/// <summary>Staging manifests every staged package holds; the DebugFiles manifest is checked when present (staging skips it with -NoDebugInfo)</summary>
		internal static readonly string[] RequiredManifestNames = { StagedPackageSnapshot.NonUFSManifestName, StagedPackageSnapshot.UFSManifestName };

		/// <summary>
		/// Container files staging adds to the UFS manifest besides the paks it builds: with -generatepatch, the release's signature and
		/// IoStore files it copies into Content/Paks next to the patch (CopyBuildToStagingDirectory.Automation.cs CreatePaks, IncludedExtensions)
		/// </summary>
		internal static readonly string[] ListedReleaseContainerExtensions = { ".sig", ".utoc", ".ucas", ".uondemandtoc", ".umeta" };

		/// <summary>Pak and IoStore container files</summary>
		internal static readonly string[] ContainerExtensions = { ".pak", ".utoc", ".ucas" };

		/// <summary>Cap on file names in one message; the count is always given</summary>
		internal const int FilesToList = 20;

		/// <summary>
		/// Decides whether a staged package is complete. Pure: reads only the snapshot.
		/// </summary>
		public static PackageCheckResult Evaluate(StagedPackageSnapshot Snapshot)
		{
			PackageCheckResult Result = new PackageCheckResult();
			if (!Snapshot.StageDirExists)
			{
				Result.AddFailure("Package output check: {Dir} does not exist", Snapshot.StageDir);
				return Result;
			}

			Dictionary<string, long> StagedFiles = Snapshot.Files;

			// With -pak the UFS manifest is still written but its files are packed instead of copied (CopyUsingStagingManifest).
			// A package counts as packed when it holds a game pak or IoStore container (an IoStore-only package has no .pak). The crash
			// reporter's own pak is written outside the manifests (CopyBuildToStagingDirectory.Automation.cs CreatePakForCrashReporter)
			// and says nothing about the game's containers, so it doesn't count.
			List<string> StagedContainers = StagedFiles.Keys.Where(IsContainerFile).Where(StagedFile => !IsCrashReporterFile(StagedFile)).OrderBy(Name => Name, StringComparer.OrdinalIgnoreCase).ToList();
			bool bPacked = StagedContainers.Count > 0;

			List<string> ExpectedFiles = new List<string> { Snapshot.ExecutablePath };
			List<string> ExpectedDebugFiles = new List<string>();
			string ManifestSuffix = "_" + Snapshot.PlatformName + ".txt";
			string UFSManifestPrefix = "Manifest_" + StagedPackageSnapshot.UFSManifestName + "_";
			string DebugManifestPrefix = "Manifest_" + StagedPackageSnapshot.DebugManifestName + "_";

			if (Snapshot.ManifestsInDebugDir)
			{
				Result.AddInfo("Package output check: no manifests in {Dir}; reading {Count} from the separate debug stage folder {DebugDir}",
					Snapshot.StageDir, Snapshot.Manifests.Count + Snapshot.UnreadableManifests.Count, Snapshot.ManifestDir);
			}

			// A manifest the host can't read shows nothing about the package, like a folder that can't be listed (ReadPackageOutput)
			if (Snapshot.UnreadableManifests.Count > 0)
			{
				throw new PackageVerifierException("Package output check: could not read " + string.Join("; ", Snapshot.UnreadableManifests
					.OrderBy(Pair => Pair.Key, StringComparer.OrdinalIgnoreCase).Select(Pair => $"{Pair.Key} in {Snapshot.ManifestDir}: {Pair.Value}")));
			}

			foreach (string RequiredName in RequiredManifestNames)
			{
				string RequiredManifest = "Manifest_" + RequiredName + ManifestSuffix;
				if (!Snapshot.Manifests.ContainsKey(RequiredManifest))
				{
					Result.AddFailure("Package output check: {File} is missing from {Dir}", RequiredManifest, Snapshot.ManifestDir);
				}
			}

			foreach (KeyValuePair<string, List<string>> Manifest in Snapshot.Manifests.OrderBy(Pair => Pair.Key, StringComparer.OrdinalIgnoreCase))
			{
				string ManifestName = Manifest.Key;
				List<string> ListedFiles = Manifest.Value;
				if (ListedFiles.Count == 0)
				{
					Result.AddFailure("Package output check: {File} lists no files", ManifestName);
				}
				else if (bPacked && ManifestName.StartsWith(UFSManifestPrefix, StringComparison.OrdinalIgnoreCase))
				{
					// The loose files are packed, but staging adds each pak it builds to this same list, and with -generatepatch the release
					// containers it copies next to the patch (CopyBuildToStagingDirectory.Automation.cs CreatePaks, FilesToStage.UFSFiles.Add),
					// so the containers it lists must still be staged. The IoStore files of the containers this stage built aren't listed;
					// they are checked on disk below.
					List<string> ListedContainers = ListedFiles.Where(IsListedContainer).ToList();
					if (ListedContainers.Count > 0)
					{
						Result.AddInfo("Package output check: {File} lists {Count} files, packed; {Containers} listed container files expected", ManifestName, ListedFiles.Count, ListedContainers.Count);
						ExpectedFiles.AddRange(ListedContainers);
					}
					else
					{
						EvaluatePackedOutsideStage(Result, ManifestName, ListedFiles, StagedFiles, StagedContainers);
					}
				}
				else if (Snapshot.ManifestsInDebugDir && ManifestName.StartsWith(DebugManifestPrefix, StringComparison.OrdinalIgnoreCase))
				{
					// Staging copies the debug files to the DebugStageDirectory (CopyOrWriteManifestFilesToStageDir), here the separate debug folder
					Result.AddInfo("Package output check: {File} lists {Count} files, in {DebugDir}", ManifestName, ListedFiles.Count, Snapshot.ManifestDir);
					ExpectedDebugFiles.AddRange(ListedFiles);
				}
				else
				{
					Result.AddInfo("Package output check: {File} lists {Count} files", ManifestName, ListedFiles.Count);
					ExpectedFiles.AddRange(ListedFiles);
				}
			}

			List<string> MissingDebugFiles = ExpectedDebugFiles.Where(ExpectedFile => !Snapshot.DebugDirFiles.Contains(ExpectedFile)).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
			if (MissingDebugFiles.Count > 0)
			{
				Result.AddFailure("Package output check: {Count} listed debug files are missing from {Dir}. First {Shown}: {Files}",
					MissingDebugFiles.Count, Snapshot.ManifestDir, Math.Min(MissingDebugFiles.Count, FilesToList), string.Join(", ", MissingDebugFiles.Take(FilesToList)));
			}

			List<string> MissingFiles = ExpectedFiles.Where(ExpectedFile => !StagedFiles.ContainsKey(ExpectedFile)).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
			if (MissingFiles.Count == 0)
			{
				Result.AddInfo("Package output check: client executable {Exe} and all {Count} listed files are staged", Snapshot.ExecutablePath, ExpectedFiles.Distinct(StringComparer.OrdinalIgnoreCase).Count());
			}
			else
			{
				Result.AddFailure("Package output check: {Count} expected files are missing from {Dir}. First {Shown}: {Files}",
					MissingFiles.Count, Snapshot.StageDir, Math.Min(MissingFiles.Count, FilesToList), string.Join(", ", MissingFiles.Take(FilesToList)));
			}

			if (bPacked)
			{
				EvaluateStagedContainers(Result, StagedFiles, StagedContainers);
			}

			return Result;
		}

		/// <summary>
		/// A packed package whose UFS manifest lists no containers: either this stage didn't build them (-skippak, -PrePak, IoStore
		/// containers without a pak), so every listed file is packed and none is loose, or the package is loose and the containers are
		/// left over from an earlier stage (cleaning keeps Paks folders), so every listed file is loose. A mix of both is a broken stage.
		/// </summary>
		private static void EvaluatePackedOutsideStage(PackageCheckResult Result, string ManifestName, List<string> ListedFiles, Dictionary<string, long> StagedFiles, List<string> StagedContainers)
		{
			int LooseCount = ListedFiles.Count(Name => StagedFiles.ContainsKey(Name));
			if (LooseCount == ListedFiles.Count)
			{
				// The game mounts what it finds in Content/Paks, so a leftover main container would run the old content instead of
				// the loose files just staged. Staging keeps old containers with -NoCleanStage, and -SkipPak keeps the Paks folders
				// (CopyBuildToStagingDirectory.Automation.cs, the stage directory clean).
				List<string> LeftoverGameContainers = StagedContainers.Where(IsMainGameContainer).ToList();
				if (LeftoverGameContainers.Count > 0)
				{
					Result.AddFailure("Package output check: {File} lists {Count} files, all staged loose, but the main game container is also staged and the game would run it instead: {Files}",
						ManifestName, ListedFiles.Count, string.Join(", ", LeftoverGameContainers.Take(FilesToList)));
				}
				else
				{
					Result.AddWarning("Package output check: {File} lists {Count} files, all staged loose, but {Containers} other containers are also staged (left over from an earlier stage?): {Files}",
						ManifestName, ListedFiles.Count, StagedContainers.Count, string.Join(", ", StagedContainers.Take(FilesToList)));
				}
			}
			else if (LooseCount == 0)
			{
				// The packed files must be somewhere: require the main game container (<Project>-<Platform> or pakchunk0-<Platform>).
				List<string> GameContainers = StagedContainers.Where(IsMainGameContainer).ToList();
				Result.AddInfo("Package output check: {File} lists {Count} files, none loose and no containers listed (packed outside this stage); {Game} main game containers on disk",
					ManifestName, ListedFiles.Count, GameContainers.Count);
				if (GameContainers.Count == 0)
				{
					Result.AddFailure("Package output check: {File} lists no containers, none of its files are staged loose, and there is no <Project>-<Platform> or pakchunk0 container", ManifestName);
				}
			}
			else
			{
				Result.AddFailure("Package output check: {File} lists no containers and only {Loose} of its {Count} files are staged loose", ManifestName, LooseCount, ListedFiles.Count);
			}
		}

		/// <summary>
		/// Checks the containers on disk, which the manifests don't list: no .pak or .utoc is empty, every IoStore table of contents
		/// (.utoc) has its data file (.ucas) and the other way round, and an IoStore package has the global container and the game's
		/// own main container (the UFS manifest lists only the .pak, so nothing else asks for the game's .utoc).
		/// </summary>
		private static void EvaluateStagedContainers(PackageCheckResult Result, Dictionary<string, long> StagedFiles, List<string> StagedContainers)
		{
			bool bContainersOk = true;

			// A .pak or .utoc always has a header; a .ucas may be empty when its container has no data in this segment, so it isn't checked.
			List<string> EmptyContainers = StagedContainers.Where(Container => !Container.EndsWith(".ucas", StringComparison.OrdinalIgnoreCase) && StagedFiles[Container] == 0).ToList();
			if (EmptyContainers.Count > 0)
			{
				bContainersOk = false;
				Result.AddFailure("Package output check: {Count} .pak or .utoc files are empty: {Files}", EmptyContainers.Count, string.Join(", ", EmptyContainers.Take(FilesToList)));
			}

			HashSet<string> Containers = new HashSet<string>(StagedContainers, StringComparer.OrdinalIgnoreCase);
			List<string> IoStoreFiles = StagedContainers.Where(IsIoStoreFile).ToList();
			List<string> UnpairedFiles = IoStoreFiles.Where(IoStoreFile => !Containers.Contains(GetIoStorePartner(IoStoreFile))).ToList();
			if (UnpairedFiles.Count > 0)
			{
				bContainersOk = false;
				Result.AddFailure("Package output check: {Count} IoStore containers are missing their .utoc or .ucas partner: {Files}", UnpairedFiles.Count, string.Join(", ", UnpairedFiles.Take(FilesToList)));
			}

			// UAT writes the global container to the project's Content/Paks (CopyBuildToStagingDirectory.Automation.cs, GlobalContainerOutputRelativeLocation)
			// and the game mounts it only from there
			if (IoStoreFiles.Count > 0 && !IoStoreFiles.Any(IsGlobalContainer))
			{
				bContainersOk = false;
				Result.AddFailure("Package output check: the package has IoStore containers but no <Project>/Content/Paks/global.utoc");
			}

			if (IoStoreFiles.Count > 0 && !IoStoreFiles.Where(IsTocFile).Any(IsMainGameContainer))
			{
				bContainersOk = false;
				Result.AddFailure("Package output check: the package has IoStore containers but no <Project>-<Platform> or pakchunk0 .utoc");
			}

			if (bContainersOk)
			{
				Result.AddInfo("Package output check: {Count} container files staged ({IoStore} IoStore), none empty, IoStore pairs, global and main game containers present", StagedContainers.Count, IoStoreFiles.Count);
			}
		}

		/// <summary>
		/// A container file staging lists in the UFS manifest: any listed .pak, and the release's other container files only in a
		/// Content/Paks folder, so a cooked file that happens to share one of those extensions elsewhere isn't taken for one
		/// </summary>
		internal static bool IsListedContainer(string StagedPath)
		{
			return StagedPath.EndsWith(".pak", StringComparison.OrdinalIgnoreCase)
				|| (StagedPath.Contains("/Content/Paks/", StringComparison.OrdinalIgnoreCase)
					&& ListedReleaseContainerExtensions.Any(Extension => StagedPath.EndsWith(Extension, StringComparison.OrdinalIgnoreCase)));
		}

		/// <summary>
		/// A pak or IoStore container in a Content/Paks folder, where staging writes the game's containers. Other .pak files a plugin
		/// ships as plain data elsewhere in the package don't make it a packed build.
		/// </summary>
		internal static bool IsContainerFile(string StagedPath)
		{
			return StagedPath.Contains("/Content/Paks/", StringComparison.OrdinalIgnoreCase)
				&& ContainerExtensions.Any(Extension => StagedPath.EndsWith(Extension, StringComparison.OrdinalIgnoreCase));
		}

		/// <summary>
		/// The container that holds the game's main chunk, directly in &lt;Project&gt;/Content/Paks: &lt;Project&gt;-&lt;Platform&gt;.* when chunking is off,
		/// pakchunk0-&lt;Platform&gt;.* when it is on. Engine and plugin Paks folders and patch paks (_P) don't count. The project name is taken
		/// from the container's own top folder, not the executable path: a Blueprint-only project runs Engine/Binaries/.../UnrealGame.exe,
		/// while UAT still names its pak after the project (CopyBuildToStagingDirectory.Automation.cs, SC.ShortProjectName).
		/// </summary>
		internal static bool IsMainGameContainer(string StagedPath)
		{
			string FileName = GetProjectPaksFileName(StagedPath);
			if (FileName == null)
			{
				return false;
			}
			// Patch containers end in _P (CopyBuildToStagingDirectory.Automation.cs); their IoStore data partitions add _s<N> after it.
			if (Regex.Replace(Path.GetFileNameWithoutExtension(FileName), @"_s\d+$", "").EndsWith("_P", StringComparison.OrdinalIgnoreCase))
			{
				return false;
			}
			return FileName.StartsWith(StagedPath.Split('/')[0] + "-", StringComparison.OrdinalIgnoreCase) || FileName.StartsWith("pakchunk0-", StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>The global IoStore container, directly in &lt;Project&gt;/Content/Paks</summary>
		internal static bool IsGlobalContainer(string StagedPath)
		{
			return string.Equals(GetProjectPaksFileName(StagedPath), "global.utoc", StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// The file name of a file directly in &lt;Project&gt;/Content/Paks (not the Engine's or a plugin's Paks folder), else null
		/// </summary>
		private static string GetProjectPaksFileName(string StagedPath)
		{
			string[] Parts = StagedPath.Split('/');
			if (Parts.Length != 4 || Parts[0].Equals("Engine", StringComparison.OrdinalIgnoreCase)
				|| !Parts[1].Equals("Content", StringComparison.OrdinalIgnoreCase) || !Parts[2].Equals("Paks", StringComparison.OrdinalIgnoreCase))
			{
				return null;
			}
			return Parts[3];
		}

		/// <summary>
		/// The other half of an IoStore container: X.utoc pairs with X.ucas, and every data partition X.ucas, X_s1.ucas, X_s2.ucas...
		/// pairs with X.utoc (partitions, named _s&lt;N&gt;, are written when MaxIoStorePartitionSizeMB is set)
		/// </summary>
		internal static string GetIoStorePartner(string StagedPath)
		{
			if (IsTocFile(StagedPath))
			{
				return Path.ChangeExtension(StagedPath, ".ucas");
			}
			string WithoutExtension = StagedPath.Substring(0, StagedPath.Length - ".ucas".Length);
			return Regex.Replace(WithoutExtension, @"_s\d+$", "") + ".utoc";
		}

		private static bool IsTocFile(string StagedPath)
		{
			return StagedPath.EndsWith(".utoc", StringComparison.OrdinalIgnoreCase);
		}

		private static bool IsIoStoreFile(string StagedPath)
		{
			return IsTocFile(StagedPath) || StagedPath.EndsWith(".ucas", StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Files under the crash reporter's program folder (Engine/Programs/CrashReportClient/...), staged for every package
		/// </summary>
		private static bool IsCrashReporterFile(string StagedPath)
		{
			return StagedPath.Contains("/Programs/CrashReportClient/", StringComparison.OrdinalIgnoreCase);
		}
	}
}
