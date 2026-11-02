// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 (TRIM-4a, TRIM-5): opt-in size options for a target. Nothing here changes a target that does not ask for it.

using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	public abstract partial class TargetRules
	{
		/// <summary>
		/// UE59 TRIM-4a: when true, a plugin in <see cref="DisablePlugins"/> stays disabled even when another enabled plugin's
		/// descriptor lists it as a dependency (the default <see cref="ShouldIgnorePluginDependency"/> drops that dependency, and
		/// GAP-36 keeps the run-time plugin manager in step). Without it UBT re-enables such a plugin ("is being enabled but
		/// found in DisablePlugins list") and its modules are built and linked. A module of a dropped plugin that a Build.cs still
		/// links is reported by UBT (the "denied but linked" warning). Default false: 5.8's behaviour.
		/// </summary>
		[CommandLine("-DisabledPluginsOverrideDependencies")]
		public bool bDisabledPluginsOverrideDependencies { get; set; } = false;

		/// <summary>
		/// UE59 TRIM-3a: write what the trim skill's code attribution needs next to the binary: on Windows the linker map
		/// (sets <see cref="bCreateMapFile"/>), on HTML5 the wasm-ld map (<c>&lt;Target&gt;.wasm-ld.map</c>) and the symbol map in every
		/// configuration. Inspect with <c>SizeToolset/Skills/unreal-trim/scripts/trim_code.py</c>. Default false.
		/// </summary>
		[CommandLine("-WriteSizeReport")]
		public bool bWriteSizeReport
		{
			get => bWriteSizeReportPrivate;
			set
			{
				bWriteSizeReportPrivate = value;
				if (value)
				{
					bCreateMapFile = true;
				}
			}
		}
		private bool bWriteSizeReportPrivate;

		/// <summary>
		/// UE59 TRIM: leave the engine's automation-test suite modules that runtime modules pull in for developer builds
		/// (MassEntityTestSuite, and through it AITestSuite) out of this target. Default false: 5.8 builds them into every
		/// non-Shipping game; the trim profiles set it for game targets. Their tests are then not available in the game.
		/// </summary>
		[CommandLine("-ExcludeEngineTestModules")]
		public bool bExcludeEngineTestModules { get; set; } = false;

		/// <summary>
		/// UE59 TRIM-5: the trim profiles applied to this target by <see cref="ApplyTrimProfile(string)"/>, in order.
		/// </summary>
		public List<string> AppliedTrimProfiles { get; } = [];

		/// <summary>
		/// Default dependency filter: drops a dependency on a plugin in <see cref="DisablePlugins"/> when
		/// <see cref="bDisabledPluginsOverrideDependencies"/> is set (UE59 TRIM-4a); otherwise keeps every dependency (5.8).
		/// Targets that override this keep their own rule (call the base to keep this one too).
		/// </summary>
		public virtual bool ShouldIgnorePluginDependency(PluginInfo parentInfo, PluginReferenceDescriptor descriptor)
		{
			if (!bDisabledPluginsOverrideDependencies || descriptor == null)
			{
				return false;
			}
			return DisablePlugins.Contains(descriptor.Name, StringComparer.OrdinalIgnoreCase)
				|| ProjectDisabledPlugins().Contains(descriptor.Name);
		}

		/// <summary>
		/// R4 T4: plugins the .uproject disables ("Enabled": false), read once
		/// </summary>
		private HashSet<string> ProjectDisabledPlugins()
		{
			if (ProjectDisabledPluginsCache == null)
			{
				ProjectDisabledPluginsCache = new(StringComparer.OrdinalIgnoreCase);
				if (ProjectFile != null && FileReference.Exists(ProjectFile))
				{
					try
					{
						ProjectDescriptor Project = ProjectDescriptor.FromFile(ProjectFile);
						foreach (PluginReferenceDescriptor Reference in Project.Plugins ?? [])
						{
							if (!Reference.bEnabled)
							{
								ProjectDisabledPluginsCache.Add(Reference.Name);
							}
						}
					}
					catch (Exception Ex)
					{
						throw new BuildException(Ex, "bDisabledPluginsOverrideDependencies: cannot read {0}: {1}", ProjectFile, Ex.Message);
					}
				}
			}
			return ProjectDisabledPluginsCache;
		}
		private HashSet<string>? ProjectDisabledPluginsCache;

		/// <summary>
		/// UE59 TRIM-5: applies a trim profile (<c>Engine/Config/TrimProfiles/&lt;Name&gt;.json</c>, or a project's
		/// <c>Config/TrimProfiles/&lt;Name&gt;.json</c>, which wins) to this target: plugin defaults, target switches and
		/// definitions for a client-only game. Call it from the Target.cs constructor after setting Type; every value it sets can
		/// be overridden on the next line. A profile names TargetRules members: booleans, strings, enums by name, and string lists
		/// (appended); "Shipping" holds members applied only to Shipping, "Platforms": { "HTML5": { ... } } per platform. An
		/// unknown member name is an error, so a typo never passes silently. Switches that need a unique build environment are
		/// skipped (with a warning) on an installed engine.
		/// </summary>
		/// <param name="ProfileName">Profile name, e.g. "WebMinimal" or "DesktopMinimal"</param>
		public void ApplyTrimProfile(string ProfileName)
		{
			FileReference? ProfileFile = null;
			List<FileReference> Candidates = [];
			if (ProjectFile != null)
			{
				Candidates.Add(FileReference.Combine(ProjectFile.Directory, "Config", "TrimProfiles", ProfileName + ".json"));
			}
			Candidates.Add(FileReference.Combine(Unreal.EngineDirectory, "Config", "TrimProfiles", ProfileName + ".json"));
			ProfileFile = Candidates.FirstOrDefault(FileReference.Exists);
			if (ProfileFile == null)
			{
				throw new BuildException("Trim profile '{0}' not found (looked for {1})", ProfileName, String.Join(", ", Candidates.Select(x => x.FullName)));
			}

			using JsonDocument Document = JsonDocument.Parse(System.IO.File.ReadAllText(ProfileFile.FullName),
				new JsonDocumentOptions { CommentHandling = JsonCommentHandling.Skip, AllowTrailingCommas = true });
			JsonElement Root = Document.RootElement;
			bool bUnique = !bIsEngineInstalled;
			if (bUnique)
			{
				BuildEnvironment = TargetBuildEnvironment.Unique; // the switches differ from the engine's defaults
			}
			// R4 T5: least specific first: the root, the platform, the root's Shipping block, the platform's Shipping block
			bool bShipping = Configuration == UnrealTargetConfiguration.Shipping;
			JsonElement ThisPlatform = default;
			bool bHasPlatform = Root.TryGetProperty("Platforms", out JsonElement Platforms) && Platforms.TryGetProperty(Platform.ToString(), out ThisPlatform);
			ApplyTrimProfileMembers(Root, ProfileFile, bUnique);
			if (bHasPlatform)
			{
				ApplyTrimProfileMembers(ThisPlatform, ProfileFile, bUnique);
			}
			if (bShipping && Root.TryGetProperty("Shipping", out JsonElement Shipping))
			{
				ApplyTrimProfileMembers(Shipping, ProfileFile, bUnique);
			}
			if (bShipping && bHasPlatform && ThisPlatform.TryGetProperty("Shipping", out JsonElement PlatformShipping))
			{
				ApplyTrimProfileMembers(PlatformShipping, ProfileFile, bUnique);
			}
			AppliedTrimProfiles.Add(ProfileName);
		}

		private void ApplyTrimProfileMembers(JsonElement Object, FileReference ProfileFile, bool bUnique)
		{
			foreach (JsonProperty Entry in Object.EnumerateObject())
			{
				string Name = Entry.Name;
				if (Name == "Shipping" || Name == "Platforms" || Name.StartsWith("//", StringComparison.Ordinal) || Name == "Description")
				{
					continue;
				}
				MemberInfo? Member;
				try
				{
					Member = (MemberInfo?)GetType().GetProperty(Name, BindingFlags.Public | BindingFlags.Instance)
						?? GetType().GetField(Name, BindingFlags.Public | BindingFlags.Instance);
				}
				catch (AmbiguousMatchException)
				{
					// a member re-declared with `new` in a derived class: take the most derived one
					Member = GetType().GetProperties(BindingFlags.Public | BindingFlags.Instance).Where(x => x.Name == Name)
						.OrderByDescending(x => Depth(x.DeclaringType)).FirstOrDefault();
				}
				if (Member == null)
				{
					throw new BuildException("Trim profile {0}: '{1}' is not a TargetRules member", ProfileFile, Name);
				}
				if (!bUnique && Member.GetCustomAttribute<RequiresUniqueBuildEnvironmentAttribute>() != null)
				{
					Logger?.LogWarning("Trim profile {File}: '{Member}' skipped (needs a unique build environment; this engine is installed)", ProfileFile, Name);
					continue;
				}
				try
				{
					ApplyTrimProfileMember(Member, Entry, Name, ProfileFile);
				}
				catch (BuildException)
				{
					throw;
				}
				catch (Exception Ex)
				{
					throw new BuildException(Ex, "Trim profile {0}: '{1}' = {2}: {3}", ProfileFile, Name, Entry.Value.GetRawText(), Ex.Message);
				}
			}
		}

		private static int Depth(Type? T)
		{
			int N = 0;
			for (; T != null; T = T.BaseType)
			{
				N++;
			}
			return N;
		}

		private void ApplyTrimProfileMember(MemberInfo Member, JsonProperty Entry, string Name, FileReference ProfileFile)
		{
			{
				Type MemberType = Member is PropertyInfo Property ? Property.PropertyType : ((FieldInfo)Member).FieldType;
				object? Current = Member is PropertyInfo P ? P.GetValue(this) : ((FieldInfo)Member).GetValue(this);
				if (Entry.Value.ValueKind == JsonValueKind.Array)
				{
					IEnumerable<string> Items = Entry.Value.EnumerateArray().Select(x => x.GetString() ?? "");
					if (Current is IList List && !MemberType.IsArray)
					{
						foreach (string Item in Items)
						{
							if (!List.Contains(Item))
							{
								List.Add(Item);
							}
						}
						return;
					}
					if (MemberType == typeof(string[]))
					{
						SetTrimMember(Member, ((string[]?)Current ?? []).Concat(Items).Distinct().ToArray());
						return;
					}
					throw new BuildException("Trim profile {0}: '{1}' is not a list", ProfileFile, Name);
				}
				Type ValueType = Nullable.GetUnderlyingType(MemberType) ?? MemberType;
				object Value;
				if (ValueType == typeof(bool))
				{
					Value = Entry.Value.GetBoolean();
				}
				else if (ValueType == typeof(int))
				{
					Value = Entry.Value.GetInt32();
				}
				else if (ValueType == typeof(string))
				{
					Value = Entry.Value.GetString() ?? "";
				}
				else if (ValueType.IsEnum)
				{
					Value = Enum.Parse(ValueType, Entry.Value.GetString() ?? "", true);
				}
				else
				{
					throw new BuildException("Trim profile {0}: '{1}' has a type the profile cannot set ({2})", ProfileFile, Name, ValueType.Name);
				}
				SetTrimMember(Member, Value);
			}
		}

		private void SetTrimMember(MemberInfo Member, object Value)
		{
			if (Member is PropertyInfo Property)
			{
				if (!Property.CanWrite)
				{
					throw new BuildException("Trim profile: '{0}' is read-only", Property.Name);
				}
				Property.SetValue(this, Value);
			}
			else
			{
				((FieldInfo)Member).SetValue(this, Value);
			}
		}
	}

	public partial class ReadOnlyTargetRules
	{
#pragma warning disable CS1591
		public bool bDisabledPluginsOverrideDependencies => Inner.bDisabledPluginsOverrideDependencies;
		public bool bWriteSizeReport => Inner.bWriteSizeReport;
		public bool bExcludeEngineTestModules => Inner.bExcludeEngineTestModules;
		public IReadOnlyList<string> AppliedTrimProfiles => Inner.AppliedTrimProfiles;
#pragma warning restore CS1591
	}
}
