// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Editor.h"
#include "MuCOE/CustomizableObjectScriptingSubsystem.h"
#include "ToolsetRegistry/AgentSkill.h"

#include "MutableAgentSkills.generated.h"

/**
 * Teaches an AI agent to author Customizable Object graphs with the CustomizableObjectEditor.CustomizableObjectScriptingSubsystem
 * toolset. The toolset description already gives the conventions; this adds what is only worth loading for the task:
 * a step-by-step recipe, the pitfalls, and the node types by category. Agents find it through ListSkills and load it
 * with GetSkills.
 */
UCLASS()
class UMutableGraphEditingSkill : public UAgentSkill
{
	GENERATED_BODY()

public:
	UMutableGraphEditingSkill()
	{
		Description = TEXT("Creating, deleting or editing a Mutable Customizable Object (CO) and its graph: nodes, pins, parameters, UV layouts, child objects and compilation; Macro Libraries; and instances: setting their parameters, updating and baking them.");
	}

protected:
	virtual FString GeneratePrompt_Implementation(const FString& InitialInstructions) const override
	{
		FString Prompt;
		Prompt += TEXT("You are helping the user build and edit Unreal Engine Mutable Customizable Objects with the tools of the ");
		Prompt += TEXT("CustomizableObjectEditor.CustomizableObjectScriptingSubsystem toolset. Read its description for the naming and value conventions.\n\n");

		Prompt += TEXT("Recipe for a basic object:\n");
		Prompt += TEXT("  1. CreateCustomizableObject(AssetPath, ParentObject = null, ParentGroupNode = \"\", bMakeUniqueName = true).\n");
		Prompt += TEXT("  2. GetGraphInfo(Object): the node that cannot be deleted is the base Object node; note its Components input pin path.\n");
		Prompt += TEXT("  3. AddNode a component node (e.g. UCONodeComponentSkeletalMesh) and AddLink its output pin whose PinType matches to the Components pin.\n");
		Prompt += TEXT("     To let users pick the component's mesh, add a UCustomizableObjectNodeSkeletalMeshParameter (ParameterName, DefaultValue and\n");
		Prompt += TEXT("     ReferenceValue set to a skeletal mesh) and link its \"Passthrough Skeletal Mesh\" output, not its \"Skeletal Mesh\" one, to the\n");
		Prompt += TEXT("     component's \"Passthrough Skeletal Mesh\" input.\n");
		Prompt += TEXT("  4. Add Mesh Section nodes for the component's materials, then parameter nodes (Enum, Float, Color, Texture...) and link them in,\n");
		Prompt += TEXT("     often through Switch nodes driven by an Enum parameter.\n");
		Prompt += TEXT("  5. CompileCustomizableObject(Object): fix each reported error and compile again until the result is Success or Warnings.\n");
		Prompt += TEXT("  6. GetCustomizableObjectInfo(Object) lists the parameters and states the compiled object exposes.\n");
		Prompt += TEXT("A child object (e.g. an optional piece of clothing) is created with ParentObject and the name, or group name, of a Group node of the parent.\n\n");

		Prompt += TEXT("Recipe for an instance:\n");
		Prompt += TEXT("  1. CreateCustomizableObjectInstance(AssetPath, Object, bMakeUniqueName = true).\n");
		Prompt += TEXT("  2. GetCustomizableObjectInstanceInfo(Instance) lists its parameters and values (the object must be compiled to list them all).\n");
		Prompt += TEXT("  3. Set values with the typed functions (SetFloatParameter, SetEnumParameter...) and SetInstanceState. They do not update the instance.\n");
		Prompt += TEXT("  4. UpdateCustomizableObjectInstance(Instance), once after all the changes: its result lists the generated components and\n");
		Prompt += TEXT("     the parameters that had an effect (RelevantParameters).\n");
		Prompt += TEXT("  5. To see it on a mesh in a level, ApplyInstanceToSkeletalMeshComponent(Instance, ComponentName, Component).\n");
		Prompt += TEXT("ExportInstanceParameters / ImportInstanceParameters copy all the values as text, also to an instance of another object.\n");
		Prompt += TEXT("When runtime customization is not needed, or to use Mutable in the editor as a tool to generate skeletal meshes,\n");
		Prompt += TEXT("BakeCustomizableObjectInstance turns an instance into regular assets (skeletal meshes, materials, textures); it saves them.\n\n");

		Prompt += TEXT("Pitfalls:\n");
		Prompt += TEXT("  - Take property names from GetNodeTypeInfo, never from memory: many come from base classes (parameter nodes use ParameterName, not Name).\n");
		Prompt += TEXT("  - Values are export text strings; a whole value must parse (\"0.5\", not \"half\" or \"0.5 cm\"). Read them back with GetNodeInfo.\n");
		Prompt += TEXT("  - Setting some properties (a mesh, a switch's type) rebuilds the node's pins: call GetNodeInfo again before linking.\n");
		Prompt += TEXT("  - GetGraphInfo lists each pin's path, type and links only. Its settings and editing options (Properties, AllowedPinTypes,\n");
		Prompt += TEXT("    bIsHidden, bCanRename, bCanRemove, NumLayouts...) are in the node's PinDetails, which GetNodeInfo returns.\n");
		Prompt += TEXT("  - Pins can have settings (a pin's Properties, set with SetPinProperties) and be hidden (SetPinHidden). A Mesh Section texture\n");
		Prompt += TEXT("    only receives images from projections or modifiers (e.g. an Extend Mesh Section's) if its pin's PinMode is Mutable, or\n");
		Prompt += TEXT("    Default with the node's TextureParametersMode Mutable; otherwise the compiler drops them, and their parameters, silently.\n");
		Prompt += TEXT("    Set PinMode before linking the pin: it cannot change on a linked pin.\n");
		Prompt += TEXT("  - UV layouts: a mesh pin's layouts (NumLayouts, one per UV channel) set how its textures are packed. An Edit Mesh Section's or Remove\n");
		Prompt += TEXT("    Mesh Blocks' own layout (LayoutIndex 0) selects what it patches or removes; a new one has no blocks, so it does nothing.\n");
		Prompt += TEXT("    Blocks are rectangles of grid cells (Min included, Max excluded, (0,0) top left). Read a layout with GetLayoutInfo and the\n");
		Prompt += TEXT("    cells its UVs fall in with GetLayoutUVInfo (UnassignedCells: those no block covers), then edit blocks by Id with\n");
		Prompt += TEXT("    AddLayoutBlock, SetLayoutBlockProperties and RemoveLayoutBlocks. Set GridSize and strategies with SetLayoutProperties.\n");
		Prompt += TEXT("  - Compile options are settings of the object itself (GetCustomizableObjectInfo Properties, SetCustomizableObjectProperties):\n");
		Prompt += TEXT("    most are set on the root object, which its children compile with (e.g. bUseLegacyLayouts changes how textures are\n");
		Prompt += TEXT("    packed); a child sets MeshCompileType and the WorkingSet of objects to compile with it.\n");
		Prompt += TEXT("  - Set a node type's preset (the toolset description lists them, e.g. a switch's PinType) in AddNode's Properties.\n");
		Prompt += TEXT("    Do not use the legacy type-specific switches (e.g. UCustomizableObjectNodeFloatSwitch) for new graphs.\n");
		Prompt += TEXT("  - A property with bIsReadOnly is disabled in the details panel, often by another value (e.g. a reshape node's bone\n");
		Prompt += TEXT("    settings need bReshapePose): set it in the same call as the values that enable it. To copy a node, copy the\n");
		Prompt += TEXT("    properties with bIsModified: the others already have a new node's values.\n");
		Prompt += TEXT("  - Errors list the valid alternatives: use them to correct the call instead of guessing.\n");
		Prompt += TEXT("  - Instance values are not checked against the object: a wrong parameter name or type is only a warning when updating.\n");
		Prompt += TEXT("    Take names, types and enum options from GetCustomizableObjectInfo.\n");
		Prompt += TEXT("  - Layout: the graph flows right to left from its root. Use AddNode's Position, or SetNodePosition once the links exist.\n");
		Prompt += TEXT("    (A node is about 70 units tall plus 26 per visible pin; Y grows downwards.)\n");
		Prompt += TEXT("    - The base Object node is the rightmost node; never place a node to its right. Its inputs (components, Group nodes)\n");
		Prompt += TEXT("      go one column to its left, stacked top to bottom, the first one level with the base node's top.\n");
		Prompt += TEXT("    - Each component owns a horizontal band: its Y is the top of the band. Every node that feeds only that component is\n");
		Prompt += TEXT("      placed at or below the component's Y and above the next component; never above it. The main chain (object make,\n");
		Prompt += TEXT("      mesh make, mesh section, mesh) runs as a straight row level with the component; its other inputs (e.g. an overlay\n");
		Prompt += TEXT("      material parameter) go below that row, level with the pin they feed. The next component goes just below the lowest\n");
		Prompt += TEXT("      node of this band (about a 50 unit gap), so bands do not overlap and leave no empty space.\n");
		Prompt += TEXT("    - A node feeding several components does not belong to a band and does not make bands taller: put it left of its\n");
		Prompt += TEXT("      leftmost consumer, level with the pin it feeds on its topmost consumer.\n");
		Prompt += TEXT("    - Put each node left of the node it feeds, with a clear gap of about 120 units between its right edge and the\n");
		Prompt += TEXT("      consumer's left edge, using the widest node of its column. Widths at zoom 1:1: Skeletal Mesh Component 350 (so\n");
		Prompt += TEXT("      components go about 470 left of the base node), Skeletal Mesh Object Make 315, Material Parameter 275, Mesh\n");
		Prompt += TEXT("      Section 225, Switch 180, Enum Parameter 240, Color constant 75; a Skeletal Mesh Parameter is about 430, as its\n");
		Prompt += TEXT("      pins are named after the mesh's sections. Nodes at the same step of the chain line up in one column across bands\n");
		Prompt += TEXT("      (all mesh sections at the same X).\n");
		Prompt += TEXT("    - Stack the leaf inputs of a node (constants, parameters, textures) in one column with the same X, in the order of\n");
		Prompt += TEXT("      the pins they feed, each just below the previous one (a 10-20 unit gap).\n");
		Prompt += TEXT("  - Some pins are not created by properties but added by hand: on a node with bCanAddPin, AddPin adds one as its \"Add pin\"\n");
		Prompt += TEXT("    button does (e.g. LOD 1 of a Skeletal Mesh Make, each morph input of a Mesh Morph Stack Definition). A pin with\n");
		Prompt += TEXT("    bCanRename has a name box: set it with SetPinName (e.g. the morph a morph input applies). RemovePin removes pins\n");
		Prompt += TEXT("    with bCanRemove.\n");
		Prompt += TEXT("  - An External Pin node takes its value from an Expose Pin node of the same or another object: set its PinType, then\n");
		Prompt += TEXT("    its source with SetExternalPinSource. Its node info reports the source (ExternalPinSourceObject/Node).\n");
		Prompt += TEXT("  - Comments: frame a group of related nodes (e.g. one component's band) with AddComment, starting about 50 above and to\n");
		Prompt += TEXT("    the left of them, and explain a single node with SetNodeComment. Comment boxes are not UCustomizableObjectNode types:\n");
		Prompt += TEXT("    AddNode does not create them. Change a box's size (NodeWidth, NodeHeight), color, font size, bubble or move mode\n");
		Prompt += TEXT("    with SetNodeProperties, like any node's properties.\n");
		Prompt += TEXT("  - Macro Libraries hold macros: reusable graphs whose inputs and outputs (variables) are the pins of the Macro Instance\n");
		Prompt += TEXT("    nodes that use them. Create one with CreateMacroLibrary, read it with GetMacroLibraryInfo, and edit its macros by Name\n");
		Prompt += TEXT("    with AddMacro, RemoveMacro and SetMacroProperties, and their variables with AddMacroVariable, RemoveMacroVariable and\n");
		Prompt += TEXT("    SetMacroVariableProperties. Names are unique: a macro's within its library, a variable's among its macro's inputs, or\n");
		Prompt += TEXT("    among its outputs. A variable's pin type is one of those the errors list (e.g. \"mesh\").\n");
		Prompt += TEXT("    Edit a macro's graph with the same graph functions, passing the macro (GetMacro) instead\n");
		Prompt += TEXT("    of an object: its Inputs and Outputs nodes, which cannot be removed, have a pin for each variable.\n");
		Prompt += TEXT("    Refer to a macro by its Name, as a Macro Instance's ParentMacro too; the Macro handle is only for the graph functions.\n");
		Prompt += TEXT("  - Nothing is saved, except by BakeCustomizableObjectInstance: tell the user to save the assets when the work is done.\n\n");

		Prompt += TEXT("Node types the graph editor's context menu offers, by menu category:\n");
		if (UCustomizableObjectScriptingSubsystem* Scripting = GEditor ? GEditor->GetEditorSubsystem<UCustomizableObjectScriptingSubsystem>() : nullptr)
		{
			TMap<FString, TArray<FString>> TypesByCategory;
			TArray<FString> NotInMenu;
			for (const FCustomizableObjectScriptingNodeTypeInfo& NodeType : Scripting->ListNodeTypes(FString(), /*bOnlyRecommended*/ false))
			{
				if (NodeType.bIsExperimental || NodeType.bIsDeprecated)
				{
					continue;
				}

				if (!NodeType.bIsInContextMenu)
				{
					NotInMenu.Add(NodeType.NodeType);
					continue;
				}

				TypesByCategory.FindOrAdd(NodeType.Category.IsEmpty() ? TEXT("(menu root)") : NodeType.Category)
					.Add(FString::Printf(TEXT("%s (%s)"), *NodeType.NodeType, *NodeType.DisplayName));
			}
			TypesByCategory.KeySort(TLess<FString>());
			for (const TPair<FString, TArray<FString>>& Category : TypesByCategory)
			{
				Prompt += FString::Printf(TEXT("  %s: %s\n"), *Category.Key, *FString::Join(Category.Value, TEXT(", ")));
			}
			Prompt += TEXT("Not in the context menu, legacy types kept to load old graphs or nodes the editor creates itself; only expect them in existing graphs:\n  ");
			Prompt += FString::Join(NotInMenu, TEXT(", "));
			Prompt += TEXT("\n");
		}

		Prompt += TEXT("\n");
		Prompt += InitialInstructions;
		return Prompt;
	}
};
