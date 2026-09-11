// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool;

/// <summary>
/// The AutoRTFM settings for one module, reached through ModuleRules.AutoRTFM.
/// See Engine/Source/Runtime/AutoRTFM/Documentation/ModuleDefaults.md.
/// </summary>
public class AutoRTFMModuleSettings
{
	/// <summary>
	/// The mode that applies wherever nothing declares one, which is a module whose .Build.cs leaves
	/// DefaultMode alone.
	/// </summary>
	public const AutoRTFMMode GlobalDefaultMode = AutoRTFMMode.Enabled;

	/// <summary>
	/// The mode declarations in this module default to, and with it whether the module is instrumented.
	/// Defaults to Uninstrumented when no server target can be deduced for the module, and to
	/// GlobalDefaultMode otherwise.
	/// </summary>
	public AutoRTFMMode DefaultMode
	{
		get => DefaultModePrivate ?? DeduceDefaultMode();
		set => DefaultModePrivate = value;
	}

	/// <summary>
	/// AutoRTFM external open -> closed mapping files
	/// </summary>
	public List<string> ExternalMappingFiles = [];

	internal AutoRTFMModuleSettings(ModuleRules rules) => Rules = rules;

	private readonly ModuleRules Rules;
	private AutoRTFMMode? DefaultModePrivate;

	/// <summary>
	/// A module that cannot reach a server target is not built into one, so it has never run inside a
	/// transaction and is left uninstrumented until someone says otherwise.
	/// </summary>
	private AutoRTFMMode DeduceDefaultMode()
	{
		HashSet<TargetType>? supportedTargetTypes = ModuleRules.GetSupportedTargetTypesByAttribute(Rules.GetType());
		if (supportedTargetTypes != null && !supportedTargetTypes.Contains(TargetType.Server))
		{
			return AutoRTFMMode.Uninstrumented;
		}

		ModuleDescriptor? descriptor = Rules.Plugin?.Descriptor.Modules?.FirstOrDefault(x => x.Name == Rules.Name);
		switch (descriptor?.Type)
		{
			case ModuleHostType.Editor:
			case ModuleHostType.EditorAndProgram:
			case ModuleHostType.EditorNoCommandlet:
			case ModuleHostType.UncookedOnly:
				return AutoRTFMMode.Uninstrumented;
		}

		if (descriptor?.TargetAllowList?.Any() == true && !descriptor.TargetAllowList.Contains(TargetType.Server))
		{
			return AutoRTFMMode.Uninstrumented;
		}

		if (descriptor?.TargetDenyList?.Contains(TargetType.Server) == true)
		{
			return AutoRTFMMode.Uninstrumented;
		}

		return GlobalDefaultMode;
	}
}
