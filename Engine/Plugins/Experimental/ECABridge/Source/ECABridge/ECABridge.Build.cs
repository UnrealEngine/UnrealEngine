// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class ECABridge : ModuleRules
{
	public ECABridge(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp23;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "EngineSettings", "Json", "JsonUtilities",
			"HTTPServer",  // For MCP HTTP/SSE server
			"Sockets",     // For ISocketSubsystem
			"Networking"   // For networking utilities
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			// Editor core
			"UnrealEd",
			// Gameplay tags (for FGameplayTag::StaticStruct in get_referencers)
			"GameplayTags",
			
			// MetaSound
			"MetasoundEngine", "MetasoundEditor", "MetasoundFrontend", "MetasoundGraphCore", "MetasoundStandardNodes", "AudioExtensions",
			
			// Mesh import/manipulation
			"MeshDescription", "StaticMeshDescription",
			// GeometryScript - Modern procedural mesh API
			"GeometryCore", "GeometryFramework", "GeometryScriptingCore", "DynamicMesh", "MeshConversion",
			// Modeling tools subdivision
			"ModelingComponentsEditorOnly", "ModelingOperators",
			// ProceduralMeshComponent - Runtime procedural meshes
			"ProceduralMeshComponent",
			
			// Niagara FX
			"Niagara", "NiagaraCore", "NiagaraEditor", "NiagaraShader",
			"EditorSubsystem", "EditorFramework", "LevelEditor",
			
			// UI/Slate
			"Slate", "SlateCore", "UMG", "UMGEditor", "PropertyEditor", "InputCore",
			// MVVM ViewModel binding
			"ModelViewViewModel", "ModelViewViewModelBlueprint", "ModelViewViewModelEditor",
			"FieldNotification",  // MVVM runtime property enumeration
			"SourceControl",      // Blueprint diff against depot
			
			// Blueprint manipulation
			"BlueprintGraph", "Kismet", "KismetCompiler", "GraphEditor",
			
			// Asset management
			"AssetTools", "AssetRegistry", "ContentBrowser", "EditorScriptingUtilities",  // For EditorAssetLibrary
			"MaterialEditor",            // For material editing utilities
			"DataTableEditor",           // For DataTable editor UI refresh (BroadcastPostChange)
			
			"MovieScene",                 // For UWidgetAnimation / UMovieScene in create_widget_animation
			"DataValidation",             // For UEditorValidatorSubsystem in validate_assets

			// UE AI modules
			"AIModule",                  // For Behavior Tree and Blackboard asset access
			"StateTreeModule",           // For UStateTree and StateTree types
			"StateTreeEditorModule",     // For UStateTreeEditorData, UStateTreeState, editor node types
			
			// Additional utilities
			"Projects", "DeveloperSettings", "ToolMenus",

			// Image processing
			"ImageWrapper",
			
			// Interchange framework for FBX import
			"InterchangeCore",
			"InterchangeEngine",
			
			// Rendering (for thumbnail generation)
			"RenderCore",
			"RHI"
		});

		// DataValidation include path - non-unity builds require explicit path for plugin-to-plugin includes
		string DataValidationPath = System.IO.Path.Combine(EngineDirectory, "Plugins", "Editor", "DataValidation", "Source", "DataValidation", "Public");
		PrivateIncludePaths.Add(DataValidationPath);

		// ModelViewViewModelBlueprint include path - UBT doesn't resolve it via PrivateDependencyModuleNames
		// when the plugin is EnabledByDefault=false, so add it explicitly.
		string MVVMBlueprintPath = System.IO.Path.Combine(EngineDirectory, "Plugins", "Runtime", "ModelViewViewModel", "Source", "ModelViewViewModelBlueprint", "Public");
		PrivateIncludePaths.Add(MVVMBlueprintPath);

		// ToolsetRegistry integration is optional (bidirectional: expose ECA commands as toolset + consume toolsets via MCP)
		bool bHasToolsetRegistry = Directory.Exists(Path.Combine(EngineDirectory, "Plugins", "Experimental", "ToolsetRegistry", "Source"));
		if (bHasToolsetRegistry)
		{
			PrivateDependencyModuleNames.Add("ToolsetRegistry");
			PublicDefinitions.Add("WITH_TOOLSET_REGISTRY=1");
		}
		else
		{
			PublicDefinitions.Add("WITH_TOOLSET_REGISTRY=0");
		}
	}
}
