// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		get => _defaultModePrivate ?? DeduceDefaultMode();
		set => _defaultModePrivate = value;
	}

#pragma warning disable CA2227 // Collection properties should be read only - preserve user-facing API
	/// <summary>
	/// AutoRTFM external open -> closed mapping files
	/// </summary>
	public List<string> ExternalMappingFiles { get; set; } = [];
#pragma warning restore CA2227

	internal AutoRTFMModuleSettings(ModuleRules rules) => _rules = rules;

	private readonly ModuleRules _rules;
	private AutoRTFMMode? _defaultModePrivate;

	/// <summary>
	/// A module that cannot reach a server target is not built into one, so it has never run inside a
	/// transaction and is left uninstrumented until someone says otherwise.
	/// </summary>
	private AutoRTFMMode DeduceDefaultMode()
	{
		HashSet<TargetType>? supportedTargetTypes = ModuleRules.GetSupportedTargetTypesByAttribute(_rules.GetType());
		if (supportedTargetTypes != null && !supportedTargetTypes.Contains(TargetType.Server))
		{
			return AutoRTFMMode.Uninstrumented;
		}

		ModuleDescriptor? descriptor = _rules._plugin?.Descriptor.Modules?.FirstOrDefault(x => x.Name == _rules.Name);
		switch (descriptor?.Type)
		{
			case ModuleHostType.Editor:
			case ModuleHostType.EditorAndProgram:
			case ModuleHostType.EditorNoCommandlet:
			case ModuleHostType.UncookedOnly:
				return AutoRTFMMode.Uninstrumented;
		}

		if (descriptor?.TargetAllowList is { Length: > 0 } targetAllowList && !targetAllowList.Contains(TargetType.Server))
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
