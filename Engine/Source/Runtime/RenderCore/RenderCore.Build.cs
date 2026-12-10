// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildBase;
using UnrealBuildTool;
using System;

[FileSetWatch("ShaderCacheCode", "Public/Shader*.h", "Public/Shader*.inl")]
[FileSetWatch("ShaderCacheCode", "Private/Shader*.cpp")]
[FileSetWatch("ShaderCacheCode", "Public/GlobalShader.h")]
[FileSetWatch("ShaderCacheCode", "Private/GlobalShader.cpp")]
[FileSetWatch("ShaderCacheCode", "Public/VertexFactory.h")]
[FileSetWatch("ShaderCacheCode", "Private/VertexFactory.cpp")]
public class RenderCore : ModuleRules
{
	public RenderCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(new string[] { "RHI", "CoreUObject" });

		PrivateIncludePathModuleNames.AddRange(new string[] { "Shaders", "TargetPlatform" });
		PrivateIncludePathModuleNames.Add("MaterialShaderQualitySettings");

		// JSON is used for the asset info in the shader library and dumping out frames.
		PrivateDependencyModuleNames.Add("Json");

		PrivateDependencyModuleNames.Add("BuildSettings");

		if (Target.bBuildEditor == true)
		{
			DynamicallyLoadedModuleNames.Add("TargetPlatform");
			PrivateIncludePathModuleNames.Add("IoStoreUtilities");
		}

		// A monolithic editor has no module manifests, so the module source hashes compared with ShaderCompileWorker come from its target receipt
		bool bReadsTargetReceipt = Target.bBuildEditor && Target.LinkType == TargetLinkType.Monolithic;
		PrivateDefinitions.Add($"UE_SHADER_COMPILE_WORKER_UTIL_READS_TARGET_RECEIPT={(bReadsTargetReceipt ? 1 : 0)}");
		if (bReadsTargetReceipt)
		{
			PrivateDependencyModuleNames.Add("DesktopPlatform");
		}
		// shader runtime usage visualization requires ability to create images - it is only used in non-editor desktop development targets
		// UE_BUILD_DEVELOPMENT is also defined for DebugGame
		else if (Target.Type != TargetType.Program && (Target.Configuration == UnrealTargetConfiguration.Development || Target.Configuration == UnrealTargetConfiguration.DebugGame) && Array.IndexOf(Utils.GetPlatformsInClass(UnrealPlatformClass.Desktop), Target.Platform) >= 0)
		{
			PrivateDependencyModuleNames.Add("ImageWrapper");
		}

		// Copy the GPUDumpViewer's source code for the r.DumpGPU command.
		if (Target.Configuration != UnrealTargetConfiguration.Shipping)
		{
			RuntimeDependencies.Add(Path.Combine(Unreal.EngineDirectory.ToString(), "Extras/GPUDumpViewer/..."), StagedFileType.DebugNonUFS);
		}

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"ShaderRuntime",
			"OodleDataCompression",
			"Projects",
			"ApplicationCore",
			"TraceLog",
			"StateStream",
		});
		
		PublicIncludePathModuleNames.AddRange(new string[] { "RHI" });

		if (Target.bBuildEditor == true)
		{
			PrivateDependencyModuleNames.Add("DerivedDataCache");
			PrivateDependencyModuleNames.Add("FileUtilities");
		}
		else
		{
			PrivateIncludePathModuleNames.Add("DerivedDataCache");
		}

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Windows)
			|| Target.IsInPlatformGroup(UnrealPlatformGroup.Android)
			|| Target.IsInPlatformGroup(UnrealPlatformGroup.Linux))
		{
			// For IOpenGLDynamicRHI::RHIGenerateMips
			PublicIncludePathModuleNames.Add("OpenGLDrv");
		}

		if (Target.Configuration != UnrealTargetConfiguration.Shipping)
		{
			PrivateDefinitions.Add("ALLOW_SHADERMAP_TRACKING=1");
		}
    }
}
