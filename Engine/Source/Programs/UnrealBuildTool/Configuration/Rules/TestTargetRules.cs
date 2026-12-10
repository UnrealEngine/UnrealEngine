// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Diagnostics.CodeAnalysis;
using System.Reflection;
using System.Runtime.CompilerServices;
using UnrealBuildBase;

#pragma warning disable IDE1006, SA1305 // Rules classes are used by Build.cs and Target.cs files, so their names can't change

namespace UnrealBuildTool
{
	/// <summary>
	/// Delegate for platform-specific TestTargetRules customization.
	/// </summary>
	/// <param name="rules">The TestTargetRules instance to customize</param>
	/// <param name="targetInfo">Target information for the build</param>
	/// <param name="logger">Logger for logging messages</param>
	public delegate void TestTargetRulesCustomizationDelegate(TestTargetRules rules, TargetInfo targetInfo, ILogger logger);

	/// <summary>
	/// TargetRules extension for low level tests.
	/// </summary>
	public class TestTargetRules : TargetRules
	{
		/// <summary>
		/// Platform-specific customization delegates registered by platform extensions.
		/// </summary>
		private static readonly Dictionary<UnrealTargetPlatform, TestTargetRulesCustomizationDelegate> s_platformCustomizations = [];

		/// <summary>
		/// Tracks whether platform extensions have been initialized.
		/// </summary>
		private static bool s_platformExtensionsInitialized = false;

		/// <summary>
		/// Register a platform-specific customization delegate.
		/// This should be called from static constructors in platform-specific extension classes.
		/// </summary>
		/// <param name="platform">The platform to register customization for</param>
		/// <param name="customization">The customization delegate to invoke</param>
		public static void RegisterPlatformCustomization(UnrealTargetPlatform platform, TestTargetRulesCustomizationDelegate customization)
		{
			s_platformCustomizations[platform] = customization;
		}

		/// <summary>
		/// Initialize platform extensions by triggering static constructors of extension classes.
		/// This ensures all platform-specific customizations are registered before use.
		/// </summary>
		private static void InitializePlatformExtensions()
		{
			if (s_platformExtensionsInitialized)
			{
				return;
			}

			// Find all types ending with "TestTargetRulesExtension" and trigger their static constructors
			foreach (Type type in Assembly.GetExecutingAssembly().GetTypes())
			{
				if (type.Name.EndsWith("TestTargetRulesExtension", StringComparison.InvariantCultureIgnoreCase) && type.IsClass && type.IsAbstract && type.IsSealed)
				{
					// Touch the type to trigger its static constructor
					RuntimeHelpers.RunClassConstructor(type.TypeHandle);
				}
			}

			s_platformExtensionsInitialized = true;
		}

		/// <summary>
		/// Keeps track if low level tests executable must build with the Editor.
		/// </summary>
		[Obsolete("Deprecated in UE6.0 - bTestsRequireEditor is ignored. Set bCompileAgainstEditor in the test target instead.")]
		public static bool bTestsRequireEditor
		{
			get => false;
			set { }
		}

		/// <summary>
		/// Keeps track if low level tests executable must build with the Engine.
		/// </summary>
		[Obsolete("Deprecated in UE6.0 - bTestsRequireEngine is ignored. Set bCompileAgainstEngine in the test target instead.")]
		public static bool bTestsRequireEngine
		{
			get => false;
			set { }
		}

		/// <summary>
		/// Keeps track if low level tests executable must build with the ApplicationCore.
		/// </summary>
		[Obsolete("Deprecated in UE6.0 - bTestsRequireApplicationCore is ignored. Set bCompileAgainstApplicationCore in the test target instead.")]
		public static bool bTestsRequireApplicationCore
		{
			get => false;
			set { }
		}

		/// <summary>
		/// Keeps track if low level tests executable must build with the CoreUObject.
		/// </summary>
		[Obsolete("Deprecated in UE6.0 - bTestsRequireCoreUObject is ignored. Set bCompileAgainstCoreUObject in the test target instead.")]
		public static bool bTestsRequireCoreUObject
		{
			get => false;
			set { }
		}

		/// <summary>
		/// Associated tested target of this test target, if defined.
		/// </summary>
		public TargetRules? TestedTarget { get; private set; }

		/// <summary>
		/// Whether this target builds the tests of one module, named on the command line instead of a target.
		/// </summary>
		public bool ModuleTestsTarget => TestedTarget is ModuleTestsTargetRules;

		/// <summary>
		/// Name the binaries a module tests target shares are built under, or null when it shares none: a monolithic one is built under its own name.
		/// The targets of a family build every shared module the same way, so there is one family per setting that changes that:
		/// test mode turns bCompileAgainstEngine on when the tested module depends on Engine, and bCompileAgainstEditor on when it is editor code.
		/// </summary>
		public string? ModuleTestsFamily => !ModuleTestsTarget || LinkType == TargetLinkType.Monolithic ? null : bCompileAgainstEngine ? "EngineModuleTests" : bCompileAgainstEditor ? "EditorModuleTests" : "ModuleTests";

		/// <summary>
		/// Test target override for bCompileAgainstApplicationCore.
		/// It is set to true if there is any reference to ApplicationCore in the dependency graph.
		/// </summary>
		[CommandLine("-CompileAgainstApplicationCore")]
		public override bool bCompileAgainstApplicationCore { get; set; }

		/// <summary>
		/// Test target override for bCompileAgainstCoreUObject.
		/// It is set to true if there is any reference to CoreUObject in the dependency graph.
		/// </summary>
		[CommandLine("-CompileAgainstCoreUObject")]
		public override bool bCompileAgainstCoreUObject { get; set; }

		/// <summary>
		/// Test target override for bCompileAgainstEngine.
		/// It is set to true if there is any reference to Engine in the dependency graph.
		/// </summary>
		[CommandLine("-CompileAgainstEngine")]
		public override bool bCompileAgainstEngine { get; set; }

		/// <summary>
		/// Test target override for bCompileAgainstEditor.
		/// It is set to true if there is any reference to UnrealEd in the dependency graph.
		/// </summary>
		[CommandLine("-CompileAgainstEditor")]
		public override bool bCompileAgainstEditor { get; set; }

		/// <summary>
		/// Whether to stub the platform file.
		/// </summary>
		public bool bUsePlatformFileStub
		{
			get => UsePlatformFileStubPrivate;
			set
			{
				UsePlatformFileStubPrivate = value;
				GlobalDefinitions.Remove("UE_LLT_USE_PLATFORM_FILE_STUB=0");
				GlobalDefinitions.Remove("UE_LLT_USE_PLATFORM_FILE_STUB=1");
				GlobalDefinitions.Add($"UE_LLT_USE_PLATFORM_FILE_STUB={Convert.ToInt32(UsePlatformFileStubPrivate)}");
			}
		}
		private bool UsePlatformFileStubPrivate { get; set; }

		/// <summary>
		/// Whether to mock engine default instances for materials, AI controller etc.
		/// </summary>
		public bool bMockEngineDefaults
		{
			get => MockEngineDefaultsPrivate;
			set
			{
				MockEngineDefaultsPrivate = value;
				GlobalDefinitions.Remove("UE_LLT_WITH_MOCK_ENGINE_DEFAULTS=0");
				GlobalDefinitions.Remove("UE_LLT_WITH_MOCK_ENGINE_DEFAULTS=1");
				GlobalDefinitions.Add($"UE_LLT_WITH_MOCK_ENGINE_DEFAULTS={Convert.ToInt32(MockEngineDefaultsPrivate)}");
			}
		}
		private bool MockEngineDefaultsPrivate { get; set; }
		

		/// <summary>
		/// For implicit tests, don't use the common initialization code in TestSetup/ImplicitTests.cpp
		/// Instead set this flag to true and provide it via PrepareTargetForTests on the target under test.
		/// </summary>
		public bool bWithOwnTestInitialization
		{
			get => WithOwnTestInitializationPrivate;
			set
			{
				WithOwnTestInitializationPrivate = value;
				GlobalDefinitions.Remove("UE_LLT_WITH_OWN_TEST_INITIALIZATION=0");
				GlobalDefinitions.Remove("UE_LLT_WITH_OWN_TEST_INITIALIZATION=1");
				GlobalDefinitions.Add($"UE_LLT_WITH_OWN_TEST_INITIALIZATION={Convert.ToInt32(WithOwnTestInitializationPrivate)}");
			}
		}
		private bool WithOwnTestInitializationPrivate { get; set; }

		/// <summary>
		/// Automatically inject UE_MODULE_NAME as a tag on all test cases.
		/// This allows filtering tests by module name (e.g., "UnrealEditorTests.exe [Core]").
		/// Enabled by default. Set to false to disable automatic module tagging.
		/// </summary>
		public bool bWithModuleTags
		{
			get => WithModuleTagsPrivate;
			set
			{
				WithModuleTagsPrivate = value;
				GlobalDefinitions.Remove("UE_LLT_WITH_MODULE_TAGS=0");
				GlobalDefinitions.Remove("UE_LLT_WITH_MODULE_TAGS=1");
				GlobalDefinitions.Add($"UE_LLT_WITH_MODULE_TAGS={Convert.ToInt32(WithModuleTagsPrivate)}");
			}
		}
		private bool WithModuleTagsPrivate { get; set; } = true;

		/// <summary>
		/// Test metadata, set only if it can't be set through the main TestModuleRules derived class.
		/// </summary>
		[SuppressMessage("Usage", "CA2211:Non-constant fields should not be visible", Justification = "Rules API assigned by Target.cs files and read by TestMode through reflection")]
		protected static TestModuleRules.Metadata TestMetadata = new();

		/// <summary>
		/// Constructor that explicit targets can inherit from.
		/// </summary>
		/// <param name="target"></param>
		public TestTargetRules(TargetInfo target) : base(target)
		{
			SetupCommonProperties(target);

			ExeBinariesSubFolder = LaunchModuleName = Name + (ExplicitTestsTarget ? String.Empty : "Tests");

			if (ExplicitTestsTarget)
			{
				bBuildInSolutionByDefault = true;
				if (ProjectFile != null)
				{
					DirectoryReference samplesDirectory = DirectoryReference.Combine(Unreal.RootDirectory, "Samples");
					if (!ProjectFile.IsUnderDirectory(Unreal.EngineDirectory))
					{
						if (ProjectFile.IsUnderDirectory(samplesDirectory))
						{
							SolutionDirectory = Path.Combine("Samples", ProjectFile.Directory.GetDirectoryName(), "LowLevelTests");
						}
						else
						{
							SolutionDirectory = Path.Combine("Games", ProjectFile.Directory.GetDirectoryName(), "LowLevelTests");
						}
					}
					else
					{
						SolutionDirectory = "Programs/LowLevelTests";
					}
				}
				else
				{
					SolutionDirectory = "Programs/LowLevelTests";
				}
			}

			if (target.Platform == UnrealTargetPlatform.Win64)
			{
				string outputName = target.Name;
				if (target.Configuration != UndecoratedConfiguration)
				{
					outputName = outputName + "-" + target.Platform + "-" + target.Configuration;
				}
				if (File != null)
				{
					PostBuildSteps.Add($"echo > \"$(BinaryDir)\\{outputName}.exe.is_unreal_test\"");
				}
			}
		}

		/// <summary>
		/// Constructs a valid TestTargetRules instance from an existent TargetRules instance.
		/// </summary>
		public static TestTargetRules Create(TargetRules rules, TargetInfo targetInfo)
		{
			Type testTargetRulesType = typeof(TestTargetRules);
			TestTargetRules testRules = (TestTargetRules)RuntimeHelpers.GetUninitializedObject(testTargetRulesType);

			// Initialize the logger before calling the constructor
			testRules.Logger = rules.Logger;

			ConstructorInfo? constructor = testTargetRulesType.GetConstructor([typeof(TargetRules), typeof(TargetInfo)])
				?? throw new BuildException("No constructor found on {0} which takes first argument of type TargetRules and second of type TargetInfo.", testTargetRulesType.Name);
			try
			{
				constructor.Invoke(testRules, [rules, targetInfo]);
				CppCompileWarnings.ApplyTargetDefaults(testRules.CppCompileWarningSettings);
			}
			catch (Exception ex)
			{
				throw new BuildException(ex, "Unable to instantiate instance of '{0}' object type from compiled assembly '{1}'.  Unreal Build Tool creates an instance of your module's 'Rules' object in order to find out about your module's requirements.  The CLR exception details may provide more information:  {2}", testTargetRulesType.Name, Path.GetFileNameWithoutExtension(testTargetRulesType.Assembly?.Location), ex.ToString());
			}

			return testRules;
		}

		/// <summary>
		/// Constructor for TestTargetRules based on existing target a.k.a Implicit test target.
		/// TestTargetRules is setup as a program and is linked monolithically.
		/// It removes a lot of default compilation behavior in order to produce a minimal test environment.
		/// </summary>
		public TestTargetRules(TargetRules testedTarget, TargetInfo target) : base(target)
		{
			if (testedTarget is TestTargetRules)
			{
				throw new BuildException("TestedTarget can't be of type TestTargetRules.");
			}

			TestedTarget = testedTarget;

			TargetFiles = testedTarget.TargetFiles;

			Name = testedTarget.Name + "Tests";

			// Module tests run beside the binaries they share
			ExeBinariesSubFolder = ModuleTestsTarget ? String.Empty : Name;
			TargetSourceFile = File = testedTarget.File;
			if (testedTarget.LaunchModuleName != null)
			{
				LaunchModuleName = testedTarget.LaunchModuleName + "Tests";
			}

			ManifestFileNames.Clear();
			ManifestFileNames.AddRange(testedTarget.ManifestFileNames);

			WindowsPlatform = testedTarget.WindowsPlatform;

			SetupCommonProperties(target);
			SetupImplicitTestProperties(testedTarget);
		}

		private void SetupCommonProperties(TargetInfo target)
		{
			bool requestModularLinking = false;

			if (target.Arguments != null)
			{
				string? selectedModules, exclusiveTestModules;
				if (target.Arguments.TryGetValue("-SelectModules=", out selectedModules))
				{
					ExclusiveTestModuleNames = SelectedTestModuleNames = [.. selectedModules.Split(',')];
				}
				if (target.Arguments.TryGetValue("-ExclusiveTestModules=", out exclusiveTestModules))
				{
					ExclusiveTestModuleNames = [.. exclusiveTestModules.Split(',')];
				}
				if (target.Arguments.HasOption("-Modular"))
				{
					requestModularLinking = true;
				}
			}

			IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

			bIsTestTargetOverride = true;
			bForceIncludeTestsFolder = true;

			VSTestRunSettingsFile = FileReference.Combine(Unreal.EngineDirectory, "Source", "Programs", "LowLevelTests", "vstest.runsettings");

			DefaultBuildSettings = BuildSettingsVersion.Latest;

			Type = TargetType.Program;

			if (ModuleTestsTarget)
			{
				// Only the launch module holds tests: no other module compiles its Tests folder
				ExclusiveTestModuleNames = [LaunchModuleName!];
				LinkType = TestedTarget!.LinkType;
			}
			else if (requestModularLinking)
			{
				LinkType = TargetLinkType.Modular;
				bMergeModules = true;
			}
			else
			{
				LinkType = TargetLinkType.Monolithic;
			}

			bBuildInSolutionByDefault = false;

			bDeployAfterCompile = true;
			bIsBuildingConsoleApplication = true;

			// Disabling default true flags that aren't necessary for tests

			// Lean and Mean mode
			bBuildDeveloperTools = false;

			// No localization
			bCompileICU = false;

			// No need for shaders by default
			bForceBuildShaderFormats = false;

			bCompileCEF3 = false;

			// No mixing with Functional Test framework
			bForceDisableAutomationTests = true;

			bDebugBuildsActuallyUseDebugCRT = true;

			// Allow logging in shipping
			bUseLoggingInShipping = true;

			// Allow exception handling
			bForceEnableExceptions = true;

			bBuildWithEditorOnlyData = false;
			bBuildRequiresCookedData = true;
			bBuildDeveloperTools = false;

			bUsePlatformFileStub = (Platform == UnrealTargetPlatform.Android);

			// Useful for debugging test failures
			if (target.Configuration == UnrealTargetConfiguration.Debug)
			{
				bDebugBuildsActuallyUseDebugCRT = true;
			}

			if (!ExplicitTestsTarget && TestedTarget != null)
			{
				GlobalDefinitions.AddRange(TestedTarget.GlobalDefinitions);
				if (TestedTarget.Type == TargetType.Editor)
				{
					GlobalDefinitions.Add("ALLOW_OTHER_PLATFORM_CONFIG=1");
				}
			}

			GlobalDefinitions.Add("AUTOSDKS_ENABLED=0");
			GlobalDefinitions.Add("STATS=0");
			GlobalDefinitions.Add("TEST_FOR_VALID_FILE_SYSTEM_MEMORY=0");
			if (target.Platform != UnrealTargetPlatform.Android && target.Platform != UnrealTargetPlatform.IOS)
			{
				GlobalDefinitions.Add("USE_NULL_RHI=1");
			}

			// LLT Globals
			GlobalDefinitions.Add("UE_LLT_WITH_MOCK_ENGINE_DEFAULTS=0");
			GlobalDefinitions.Add("UE_LLT_WITH_OWN_TEST_INITIALIZATION=0");
			GlobalDefinitions.Add("UE_LLT_WITH_MODULE_TAGS=1");

			// Platform specific setup
			if (target.Platform == UnrealTargetPlatform.Android)
			{
				UndecoratedConfiguration = target.Configuration;

				GlobalDefinitions.Add("USE_ANDROID_INPUT=0");
				GlobalDefinitions.Add("USE_ANDROID_OPENGL=0");
				GlobalDefinitions.Add("USE_ANDROID_LAUNCH=0");

				bUseAndroidJni = false;

				// Addresses linker errors when building LowLevelTests for Android
				// TODO: This should be written to the intermediate directory, somewhere else not when TargetRules are being created
				string intermediatePath = Path.Combine(Unreal.EngineDirectory.FullName, "Intermediate", "Android");
				FileReference versionScriptFile = new(Path.Combine(intermediatePath, $"LLTWorkaroundScript-{Name}.ldscript"));
				string symbolsLinkScriptContent = @"{
					global: _Znwm*; _Znam*; _ZdlPv*; _ZdaPv*;
					global: LowLevelTestsMain;
					global: JNI_OnLoad;
					global: Java_com_epicgames_unreal_tests_TestActivity_runTests;
					*VM*;
					*AndroidPath*;
					*Catch*;
					local: *;
				};";
				if (!Directory.Exists(intermediatePath))
				{
					Directory.CreateDirectory(intermediatePath);
				}
				FileReference.WriteAllTextIfDifferent(versionScriptFile, symbolsLinkScriptContent);
				AdditionalLinkerArguments = " -Wl,--version-script=\"" + versionScriptFile + "\"";
			}
			else if (target.Platform == UnrealTargetPlatform.IOS)
			{
				bIsBuildingConsoleApplication = false;
			}

			// Initialize platform extensions (triggers static constructors for registration)
			InitializePlatformExtensions();

			// Apply platform-specific customizations if registered
			if (s_platformCustomizations.TryGetValue(target.Platform, out TestTargetRulesCustomizationDelegate? customization))
			{
				customization(this, target, Logger);
			}
		}

		private void SetupImplicitTestProperties(TargetRules testedTarget)
		{
			testedTarget.PrepareTargetForTests(this);

			bool isEditorPlatform = Utils.GetPlatformsInClass(UnrealPlatformClass.Editor).Contains(testedTarget.Platform);
			bBuildWithEditorOnlyData = isEditorPlatform && (testedTarget.Configuration == UnrealTargetConfiguration.Debug || testedTarget.Configuration == UnrealTargetConfiguration.Development);

			if (!bCompileAgainstEditor)
			{
				bCompileAgainstEditor = bCompileAgainstEngine && bBuildWithEditorOnlyData;
			}
			
			bBuildDeveloperTools = bCompileAgainstEngine;

			// Editor code reads the config of the platforms it builds for; the developer tools themselves need Engine.
			if (bCompileAgainstEditor && !bCompileAgainstEngine)
			{
				GlobalDefinitions.Add("ALLOW_OTHER_PLATFORM_CONFIG=1");
			}

			bUsePlatformFileStub = bCompileAgainstEngine && !bCompileAgainstEditor;
			bMockEngineDefaults = bCompileAgainstEngine && !bCompileAgainstEditor;
			bCompileWithPluginSupport = bCompileAgainstCoreUObject || bCompileAgainstEngine;

			if (bCodeCoverage)
			{
				bCodeCoverageOptimized = bCodeCoverageMethodOnly;
				WindowsPlatform.bStripUnreferencedSymbols = true;
				WindowsPlatform.bMergeIdenticalCOMDATs = false;
			}
		}
	}
}
