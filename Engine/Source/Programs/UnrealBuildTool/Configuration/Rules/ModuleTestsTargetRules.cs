// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool
{
	/// <summary>
	/// The target -Mode=Test builds tests for when it is given a module name instead of a target name.
	/// The tests in the module's Tests folder become the modular program [Module]Tests, without a target file or a host module.
	/// Every such program is built the same way, so they all share the binaries of the modules they depend on. See TestTargetRules.ModuleTestsFamily.
	/// A module outside the engine gets its own build environment instead, so its program runs from its project's binaries.
	/// A platform that only links monolithic gets one monolithic program per module instead.
	/// </summary>
	public sealed class ModuleTestsTargetRules : TargetRules
	{
		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="target">Target whose name is the tested module</param>
		public ModuleTestsTargetRules(TargetInfo target) : base(target)
		{
			Type = TargetType.Program;
			// No target file sets these, and a project module has no engine defaults to fall back on.
			DefaultBuildSettings = BuildSettingsVersion.Latest;
			IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
			LinkType = UEBuildPlatform.PlatformRequiresMonolithicBuilds(target.Platform) ? TargetLinkType.Monolithic : TargetLinkType.Modular;
			LaunchModuleName = target.Name;
			bCompileAgainstEngine = false;
		}

		/// <inheritdoc/>
		public override void PrepareTargetForTests(TestTargetRules testTarget)
		{
			// The same for every module, or the binaries could not be shared. Tests start what they need themselves.
			testTarget.bCompileAgainstCoreUObject = true;
			testTarget.bCompileAgainstApplicationCore = true;
			testTarget.bBuildRequiresCookedData = false;
			testTarget.bWithOwnTestInitialization = true;
		}
	}
}
