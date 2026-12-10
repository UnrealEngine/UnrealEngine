// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Immutable;
using EpicGames.Core;

namespace UnrealBuildTool;

/// <summary>
/// Order in which a project target matrix visits configurations, platforms and targets, outermost first
/// </summary>
internal enum ProjectTargetMatrixOrder
{
	/// <summary>
	/// Configuration, then platform, then target
	/// </summary>
	ConfigurationPlatformTarget,

	/// <summary>
	/// Platform, then configuration, then target
	/// </summary>
	PlatformConfigurationTarget,

	/// <summary>
	/// Target, then platform, then configuration
	/// </summary>
	TargetPlatformConfiguration,

	/// <summary>
	/// Target, then configuration, then platform
	/// </summary>
	TargetConfigurationPlatform,
}

/// <summary>
/// A configuration, platform and target of a project target matrix
/// </summary>
/// <param name="Configuration">The configuration</param>
/// <param name="Platform">The platform</param>
/// <param name="Target">The target</param>
internal readonly record struct ProjectTargetMatrixEntry(UnrealTargetConfiguration Configuration, UnrealTargetPlatform Platform, ProjectTarget Target);

/// <summary>
/// The choices of a project generator for its matrix of configurations, platforms and targets
/// </summary>
internal sealed record ProjectTargetMatrixPolicy
{
	/// <summary>
	/// The order of the entries
	/// </summary>
	public ProjectTargetMatrixOrder Order { get; init; }

	/// <summary>
	/// Gets the platforms of a target, or null for every platform. The target-platform-configuration and target-configuration-platform orders visit them in this order; the other orders skip a target on the platforms it does not return.
	/// </summary>
	public Func<ProjectTarget, IEnumerable<UnrealTargetPlatform>>? TargetPlatforms { get; init; }

	/// <summary>
	/// Whether configurations and platforms must be valid for code projects of the installed engine
	/// </summary>
	public bool CheckInstalledPlatformInfo { get; init; }

	/// <summary>
	/// Whether a platform needs a build platform with valid SDKs before its targets are checked
	/// </summary>
	public bool CheckSdk { get; init; }

	/// <summary>
	/// Whether each entry must pass <see cref="ProjectTargetMatrix.IsValidPlatformAndConfiguration"/>
	/// </summary>
	public bool CheckPlatformAndConfiguration { get; init; }

	/// <summary>
	/// Whether editor targets are limited to the host platform without Test and Shipping, and program targets to the host platform in Debug and Development
	/// </summary>
	public bool HostOnlyEditorsAndPrograms { get; init; }

	/// <summary>
	/// The target types to include, or empty for every type
	/// </summary>
	public ImmutableHashSet<TargetType> TargetTypes { get; init; } = [];

	/// <summary>
	/// Returns whether a platform is included, or null to include every platform
	/// </summary>
	public Func<UnrealTargetPlatform, bool>? PlatformFilter { get; init; }

	/// <summary>
	/// Returns whether a configuration is included, or null to include every configuration
	/// </summary>
	public Func<UnrealTargetConfiguration, bool>? ConfigurationFilter { get; init; }

	/// <summary>
	/// Returns whether an entry is skipped, or null to skip none
	/// </summary>
	public Func<UnrealTargetConfiguration, UnrealTargetPlatform, ProjectTarget, bool>? Skip { get; init; }

	/// <summary>
	/// The configurations of a Visual Studio project
	/// </summary>
	public static ProjectTargetMatrixPolicy VCProject { get; } = new()
	{
		Order = ProjectTargetMatrixOrder.ConfigurationPlatformTarget,
		CheckInstalledPlatformInfo = true,
		CheckSdk = true,
		CheckPlatformAndConfiguration = true,
	};

	/// <summary>
	/// The configurations of a Visual Studio solution and of the Rider root.json: <see cref="VCProject"/> without the separate SDK check, which the solution never made. The entries are the same, because <see cref="ProjectTargetMatrix.IsValidPlatformAndConfiguration"/> checks the SDK of every entry.
	/// </summary>
	public static ProjectTargetMatrixPolicy VCSolution { get; } = VCProject with { CheckSdk = false };

	/// <summary>
	/// The build configurations of an Xcode project
	/// </summary>
	public static ProjectTargetMatrixPolicy Xcode { get; } = VCProject with { PlatformFilter = platform => platform.IsInGroup(UnrealPlatformGroup.Apple) };

	/// <summary>
	/// The build configurations of a legacy Xcode project
	/// </summary>
	public static ProjectTargetMatrixPolicy XcodeLegacy { get; } = VCProject with { PlatformFilter = platform => platform == UnrealTargetPlatform.Mac || platform == UnrealTargetPlatform.IOS || platform == UnrealTargetPlatform.TVOS };

	/// <summary>
	/// The project files of Rider
	/// </summary>
	/// <param name="targetTypes">The target types to include, or empty for every type</param>
	/// <returns>The policy</returns>
	public static ProjectTargetMatrixPolicy Rider(IEnumerable<TargetType> targetTypes) => new()
	{
		Order = ProjectTargetMatrixOrder.PlatformConfigurationTarget,
		TargetPlatforms = target => target.SupportedPlatforms,
		HostOnlyEditorsAndPrograms = true,
		TargetTypes = [.. targetTypes],
	};

	/// <summary>
	/// The target files of a Visual Studio workspace
	/// </summary>
	/// <param name="targetTypes">The target types to include, or empty for every type</param>
	/// <param name="skip">Returns whether an entry is skipped</param>
	/// <returns>The policy</returns>
	public static ProjectTargetMatrixPolicy VSWorkspace(IEnumerable<TargetType> targetTypes, Func<UnrealTargetConfiguration, UnrealTargetPlatform, ProjectTarget, bool> skip) => Rider(targetTypes) with
	{
		Order = ProjectTargetMatrixOrder.ConfigurationPlatformTarget,
		Skip = skip,
	};

	/// <summary>
	/// The build products of a Visual Studio Code workspace, on the platforms of each target's rules
	/// </summary>
	/// <param name="hostPlatform">The host platform. Win64 is removed from the platforms of a target on other hosts.</param>
	/// <returns>The policy</returns>
	public static ProjectTargetMatrixPolicy VSCode(UnrealTargetPlatform hostPlatform) => new()
	{
		Order = ProjectTargetMatrixOrder.TargetPlatformConfiguration,
		TargetPlatforms = target => GetVSCodePlatforms(target, hostPlatform),
		CheckSdk = true,
		CheckPlatformAndConfiguration = true,
	};

	/// <summary>
	/// The build targets of KDevelop and QMake: each target in Development and in each other configuration of code projects of the installed engine
	/// </summary>
	public static ProjectTargetMatrixPolicy CustomTargets { get; } = new()
	{
		Order = ProjectTargetMatrixOrder.TargetConfigurationPlatform,
		ConfigurationFilter = configuration => configuration == UnrealTargetConfiguration.Development || InstalledPlatformInfo.IsValidConfiguration(configuration, EProjectType.Code),
	};

	/// <summary>
	/// The build targets of CMake: <see cref="CustomTargets"/> with the target exclusions of the generator
	/// </summary>
	/// <param name="skip">Returns whether an entry is skipped</param>
	/// <returns>The policy</returns>
	public static ProjectTargetMatrixPolicy CMake(Func<UnrealTargetConfiguration, UnrealTargetPlatform, ProjectTarget, bool> skip) => CustomTargets with { Skip = skip };

	/// <summary>
	/// The rules of a Makefile: each target on its supported and extra supported platforms in name order, in the configurations that the installed engine supports for its type and platform
	/// </summary>
	public static ProjectTargetMatrixPolicy Makefile { get; } = new()
	{
		Order = ProjectTargetMatrixOrder.TargetPlatformConfiguration,
		TargetPlatforms = target => target.SupportedPlatforms.Concat(target.ExtraSupportedPlatforms).Distinct().OrderBy(x => x.ToString()),
		Skip = (configuration, platform, target) => !InstalledPlatformInfo.IsValid(target.TargetRules?.Type ?? throw new BuildException("Target {0} has no rules", target.Name), platform, configuration, EProjectType.Code, InstalledPlatformState.Supported),
	};

	/// <summary>
	/// The build matrix of a CodeLite workspace: each configuration of code projects of the installed engine, then each target. The workspace has no platform axis, so callers pass the host platform alone.
	/// </summary>
	public static ProjectTargetMatrixPolicy CodeLiteWorkspace { get; } = new()
	{
		Order = ProjectTargetMatrixOrder.ConfigurationPlatformTarget,
		ConfigurationFilter = configuration => InstalledPlatformInfo.IsValidConfiguration(configuration, EProjectType.Code),
	};

	/// <summary>
	/// Checks a configuration before its platforms and targets
	/// </summary>
	/// <param name="configuration">The configuration</param>
	/// <returns>True if the configuration is valid</returns>
	public bool IsValidConfiguration(UnrealTargetConfiguration configuration)
	{
		return (!CheckInstalledPlatformInfo || InstalledPlatformInfo.IsValidConfiguration(configuration, EProjectType.Code)) && (ConfigurationFilter == null || ConfigurationFilter(configuration));
	}

	/// <summary>
	/// Checks a platform before its targets
	/// </summary>
	/// <param name="platform">The platform</param>
	/// <returns>True if the platform is valid</returns>
	public bool IsValidPlatform(UnrealTargetPlatform platform)
	{
		if (CheckInstalledPlatformInfo && !InstalledPlatformInfo.IsValidPlatform(platform, EProjectType.Code))
		{
			return false;
		}
		if (PlatformFilter != null && !PlatformFilter(platform))
		{
			return false;
		}
		if (CheckSdk && !(UEBuildPlatform.TryGetBuildPlatform(platform, out UEBuildPlatform? buildPlatform) && buildPlatform.HasRequiredSDKsInstalled() == SDKStatus.Valid))
		{
			return false;
		}
		return true;
	}

	/// <summary>
	/// Checks a target in a configuration and platform that passed their checks
	/// </summary>
	/// <param name="configuration">The configuration</param>
	/// <param name="platform">The platform</param>
	/// <param name="target">The target</param>
	/// <returns>True if the entry is included</returns>
	public bool IsValidTarget(UnrealTargetConfiguration configuration, UnrealTargetPlatform platform, ProjectTarget target)
	{
		return (TargetPlatforms == null || TargetPlatforms(target).Contains(platform)) && IsValidTargetOnPlatform(configuration, platform, target);
	}

	/// <summary>
	/// Gets the platforms to visit for a target in the target-platform-configuration and target-configuration-platform orders
	/// </summary>
	/// <param name="target">The target</param>
	/// <param name="platforms">The platforms of the matrix</param>
	/// <returns>The platforms of the target that are in the matrix, in the order of <see cref="TargetPlatforms"/></returns>
	public IEnumerable<UnrealTargetPlatform> GetPlatforms(ProjectTarget target, IReadOnlyList<UnrealTargetPlatform> platforms)
	{
		return TargetPlatforms == null ? platforms : TargetPlatforms(target).Where(platforms.Contains);
	}

	/// <summary>
	/// Checks a target on a platform that is one of the target's platforms
	/// </summary>
	/// <param name="configuration">The configuration</param>
	/// <param name="platform">The platform</param>
	/// <param name="target">The target</param>
	/// <returns>True if the entry is included</returns>
	public bool IsValidTargetOnPlatform(UnrealTargetConfiguration configuration, UnrealTargetPlatform platform, ProjectTarget target)
	{
		if (!TargetTypes.IsEmpty || HostOnlyEditorsAndPrograms)
		{
			TargetType targetType = target.TargetRules?.Type ?? throw new BuildException("Target {0} has no rules", target.Name);
			if (!TargetTypes.IsEmpty && !TargetTypes.Contains(targetType))
			{
				return false;
			}
			if (HostOnlyEditorsAndPrograms && !IsHostTargetIncluded(targetType, configuration, platform))
			{
				return false;
			}
		}
		if (Skip != null && Skip(configuration, platform, target))
		{
			return false;
		}
		return !CheckPlatformAndConfiguration || ProjectTargetMatrix.IsValidPlatformAndConfiguration(target, platform, configuration);
	}

	/// <summary>
	/// Applies the host platform rule for editor and program targets
	/// </summary>
	/// <param name="targetType">The type of the target</param>
	/// <param name="configuration">The configuration</param>
	/// <param name="platform">The platform</param>
	/// <returns>False for a program outside Debug and Development or an editor in Test or Shipping, or either on another platform than the host</returns>
	static bool IsHostTargetIncluded(TargetType targetType, UnrealTargetConfiguration configuration, UnrealTargetPlatform platform)
	{
		if (targetType == TargetType.Program)
		{
			return BuildHostPlatform.Current.Platform == platform && (configuration == UnrealTargetConfiguration.Development || configuration == UnrealTargetConfiguration.Debug);
		}
		if (targetType == TargetType.Editor)
		{
			return BuildHostPlatform.Current.Platform == platform && configuration != UnrealTargetConfiguration.Test && configuration != UnrealTargetConfiguration.Shipping;
		}
		return true;
	}

	/// <summary>
	/// Gets the platforms of a target's rules for Visual Studio Code
	/// </summary>
	/// <param name="target">The target</param>
	/// <param name="hostPlatform">The host platform</param>
	/// <returns>The supported platforms of the rules, without Win64 on other hosts than Win64</returns>
	static List<UnrealTargetPlatform> GetVSCodePlatforms(ProjectTarget target, UnrealTargetPlatform hostPlatform)
	{
		List<UnrealTargetPlatform> platforms = [.. target.TargetRules?.GetSupportedPlatforms() ?? []];
		if (hostPlatform != UnrealTargetPlatform.Win64)
		{
			platforms.Remove(UnrealTargetPlatform.Win64);
		}
		return platforms;
	}
}

/// <summary>
/// Builds the matrix of configurations, platforms and targets of a project generator
/// </summary>
internal static class ProjectTargetMatrix
{
	/// <summary>
	/// Every configuration but Unknown and Development in enum order, then Development
	/// </summary>
	public static IReadOnlyList<UnrealTargetConfiguration> DevelopmentLastConfigurations { get; } = [.. Enum.GetValues<UnrealTargetConfiguration>().Where(configuration => configuration != UnrealTargetConfiguration.Unknown && configuration != UnrealTargetConfiguration.Development), UnrealTargetConfiguration.Development];

	/// <summary>
	/// Enumerates the entries of the matrix that pass the checks of a policy, in the order of the policy
	/// </summary>
	/// <param name="policy">The policy of the generator</param>
	/// <param name="configurations">The configurations</param>
	/// <param name="platforms">The platforms</param>
	/// <param name="targets">The targets</param>
	/// <returns>The included entries</returns>
	public static IEnumerable<ProjectTargetMatrixEntry> Enumerate(ProjectTargetMatrixPolicy policy, IReadOnlyList<UnrealTargetConfiguration> configurations, IReadOnlyList<UnrealTargetPlatform> platforms, IReadOnlyList<ProjectTarget> targets)
	{
		switch (policy.Order)
		{
			case ProjectTargetMatrixOrder.ConfigurationPlatformTarget:
				foreach (UnrealTargetConfiguration configuration in configurations.Where(policy.IsValidConfiguration))
				{
					foreach (UnrealTargetPlatform platform in platforms.Where(policy.IsValidPlatform))
					{
						foreach (ProjectTarget target in targets.Where(target => policy.IsValidTarget(configuration, platform, target)))
						{
							yield return new ProjectTargetMatrixEntry(configuration, platform, target);
						}
					}
				}
				break;
			case ProjectTargetMatrixOrder.PlatformConfigurationTarget:
				foreach (UnrealTargetPlatform platform in platforms.Where(policy.IsValidPlatform))
				{
					foreach (UnrealTargetConfiguration configuration in configurations.Where(policy.IsValidConfiguration))
					{
						foreach (ProjectTarget target in targets.Where(target => policy.IsValidTarget(configuration, platform, target)))
						{
							yield return new ProjectTargetMatrixEntry(configuration, platform, target);
						}
					}
				}
				break;
			case ProjectTargetMatrixOrder.TargetPlatformConfiguration:
				foreach (ProjectTarget target in targets)
				{
					foreach (UnrealTargetPlatform platform in policy.GetPlatforms(target, platforms).Where(policy.IsValidPlatform))
					{
						foreach (UnrealTargetConfiguration configuration in configurations.Where(configuration => policy.IsValidConfiguration(configuration) && policy.IsValidTargetOnPlatform(configuration, platform, target)))
						{
							yield return new ProjectTargetMatrixEntry(configuration, platform, target);
						}
					}
				}
				break;
			case ProjectTargetMatrixOrder.TargetConfigurationPlatform:
				foreach (ProjectTarget target in targets)
				{
					foreach (UnrealTargetConfiguration configuration in configurations.Where(policy.IsValidConfiguration))
					{
						foreach (UnrealTargetPlatform platform in policy.GetPlatforms(target, platforms).Where(platform => policy.IsValidPlatform(platform) && policy.IsValidTargetOnPlatform(configuration, platform, target)))
						{
							yield return new ProjectTargetMatrixEntry(configuration, platform, target);
						}
					}
				}
				break;
		}
	}

	/// <summary>
	/// Checks whether a target supports a platform and configuration, and the configuration and the SDK of the platform are enabled for project generation
	/// </summary>
	/// <param name="projectTarget">The target to check</param>
	/// <param name="platform">Platform</param>
	/// <param name="configuration">Configuration</param>
	/// <returns>True if this is a valid combination for this project, otherwise false</returns>
	public static bool IsValidPlatformAndConfiguration(Project projectTarget, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration)
	{
		if (!ProjectFileGenerator.IncludeTestAndShippingConfigs)
		{
			if (configuration == UnrealTargetConfiguration.Test || configuration == UnrealTargetConfiguration.Shipping)
			{
				return false;
			}
		}

		if (!ProjectFileGenerator.IncludeDebugConfigs)
		{
			if (configuration == UnrealTargetConfiguration.Debug || configuration == UnrealTargetConfiguration.DebugGame)
			{
				return false;
			}
		}

		if (!ProjectFileGenerator.IncludeDevelopmentConfigs)
		{
			if (configuration == UnrealTargetConfiguration.Development)
			{
				return false;
			}
		}

		UEBuildPlatform? buildPlatform;
		if (!UEBuildPlatform.TryGetBuildPlatform(platform, out buildPlatform))
		{
			return false;
		}

		if (buildPlatform.HasRequiredSDKsInstalled() != SDKStatus.Valid)
		{
			return false;
		}

		List<UnrealTargetConfiguration> supportedConfigurations = [];
		List<UnrealTargetPlatform> supportedPlatforms = [];
		if (projectTarget.TargetRules != null)
		{
			supportedPlatforms.AddRange(projectTarget.SupportedPlatforms);
			supportedConfigurations.AddRange(projectTarget.TargetRules.GetSupportedConfigurations());
		}

		// Add all of the extra platforms/configurations for this target
		{
			foreach (UnrealTargetPlatform extraPlatform in projectTarget.ExtraSupportedPlatforms)
			{
				if (!supportedPlatforms.Contains(extraPlatform))
				{
					supportedPlatforms.Add(extraPlatform);
				}
			}
			foreach (UnrealTargetConfiguration extraConfig in projectTarget.ExtraSupportedConfigurations)
			{
				if (!supportedConfigurations.Contains(extraConfig))
				{
					supportedConfigurations.Add(extraConfig);
				}
			}
		}

		// Only build for supported platforms
		if (supportedPlatforms.Contains(platform) == false)
		{
			return false;
		}

		// Only build for supported configurations
		if (supportedConfigurations.Contains(configuration) == false)
		{
			return false;
		}

		return true;
	}
}
