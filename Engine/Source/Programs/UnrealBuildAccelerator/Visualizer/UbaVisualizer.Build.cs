// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class UbaVisualizer : ModuleRules
{
	public UbaVisualizer(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivatePCHHeaderFile = "../Core/Public/UbaCorePch.h";

		bRequiresPlatformSDK = true;

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
		StaticAnalyzerDisabledCheckers.Clear();

		PrivateDependencyModuleNames.AddRange(new string[] {
			"UbaCommon",
		});

		if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			PublicFrameworks.AddRange([
				"Cocoa",
				"AppKit"
			]);
		}

		if (Target.Platform == UnrealTargetPlatform.Linux)
		{
			// Linux-only SDK preparation. Windows keeps its original dependency
			// graph, renderer, compiler options and link inputs.
			string Script = System.IO.Path.Combine(ModuleDirectory, "PrepareLinuxSdk.sh");
			string Sdk = System.IO.Path.GetFullPath(System.IO.Path.Combine(ModuleDirectory, "../../../../Intermediate/Build/UbaVisualizerLinuxSdk"));
			ExternalDependencies.Add(Script);
			string[] Libraries = { "wayland-client", "wayland-egl", "wayland-cursor", "EGL", "GL", "freetype", "xkbcommon" };
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64)
			{
				string Distro = System.Environment.GetEnvironmentVariable("UBA_VISUALIZER_WSL_DISTRO") ?? "";
				string RunWsl(params string[] Arguments)
				{
					var All = new System.Collections.Generic.List<string>();
					if (Distro.Length != 0) { All.Add("--distribution"); All.Add(Distro); }
					All.Add("--exec");
					All.AddRange(Arguments);
					return RunSdkTool("wsl.exe", All.ToArray());
				}
				string WslScript = RunWsl("wslpath", "-a", Script).Trim();
				string WslSdk = RunWsl("wslpath", "-a", Sdk).Trim();
				RunWsl("bash", WslScript, WslSdk);
			}
			else
			{
				RunSdkTool("bash", new[] { Script, Sdk });
			}
			PublicSystemIncludePaths.Add(System.IO.Path.Combine(Sdk, "include"));
			PublicSystemIncludePaths.Add(System.IO.Path.Combine(Sdk, "include/freetype2"));
			PrivateIncludePaths.Add(System.IO.Path.Combine(Sdk, "protocols"));
			foreach (string Library in Libraries)
			{
				PublicAdditionalLibraries.Add(System.IO.Path.Combine(Sdk, "lib/lib" + Library + ".so"));
			}
			// Link-time SDK copies are not packaged. Their SONAMEs resolve to the
			// target distro's own libraries, including that distro's transitive deps.
		}
	}

	private static string RunSdkTool(string Tool, string[] Arguments)
	{
		var Start = new System.Diagnostics.ProcessStartInfo(Tool)
		{
			UseShellExecute = false,
			CreateNoWindow = true,
			RedirectStandardOutput = true,
			RedirectStandardError = true
		};
		foreach (string Argument in Arguments) Start.ArgumentList.Add(Argument);
		using var Process = System.Diagnostics.Process.Start(Start);
		if (Process == null) throw new BuildException("Unable to launch Linux visualizer SDK preparation: " + Tool);
		var Error = Process.StandardError.ReadToEndAsync();
		string Output = Process.StandardOutput.ReadToEnd();
		Process.WaitForExit();
		if (Process.ExitCode != 0)
			throw new BuildException("Linux visualizer SDK preparation failed:\n" + Output + Error.GetAwaiter().GetResult());
		return Output;
	}
}
