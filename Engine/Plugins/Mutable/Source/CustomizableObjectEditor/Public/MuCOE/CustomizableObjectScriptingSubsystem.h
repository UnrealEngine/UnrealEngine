// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Math/Vector2D.h"
#include "Templates/UniquePtr.h"
#include "ToolsetCore/ToolsetProvider.h"

#include "MuCOE/CustomizableObjectScriptingTypes.h"

#include "CustomizableObjectScriptingSubsystem.generated.h"

#define UE_API CUSTOMIZABLEOBJECTEDITOR_API

class UCustomizableObject;
namespace UE::Toolset { class FToolsetRegistration; }

// Functions are PythonCallable, callable as unreal.CustomizableObjectScriptingSubsystem, and AICallable: the subsystem is
// also the AI agent toolset (MCP), registered with the toolset registry when it is loaded, with tools dispatched on the
// subsystem instance. The registry converts arguments and results to and from JSON. mutable.ScriptingToolset.Enable turns the
// toolset off; Python can still call the functions.

/**
 * Creates, edits, inspects and compiles Customizable Objects and their graphs.
 *
 * A Customizable Object graph flows into its base Object node, which cannot be removed: component nodes link to its
 * Components pin. A child Customizable Object is attached to a Group node of its parent's graph.
 *
 * Workflow: GetGraphInfo, GetNodeTypeInfo for a node type's pins and property names, AddNode, SetNodeProperties, AddLink,
 * CompileCustomizableObject.
 * Use the recommended node types (ListNodeTypes with bOnlyRecommended), those the graph editor's context menu offers. Some
 * are one type with a property preset: a switch is a UCONodeSwitch with a PinType, a boolean AND or OR a UCONodeBoolLogicOp
 * with an Operation.
 *
 * Nodes and pins are addressed by name, as the functions return them:
 * - Node: the node's name, e.g. "CustomizableObjectNodeObject_0", not its title
 * - Pin:  "NodeName.PinName", e.g. "CustomizableObjectNodeObject_0.Components"; the pin's display name is also accepted.
 *         When a node has several pins of one direction with the same name, each is "NodeName.PinName#N", N counting from
 *         0 in the node's pin order; the unnumbered name is then rejected as ambiguous. Returned pin paths are numbered so.
 *         An input and an output pin can have the same path: functions taking a pin of either direction then need its Direction.
 * A pin's settings and editing options are in its node's PinDetails (FCustomizableObjectScriptingNodeInfo::PinDetails).
 *
 * Node types are node class names from ListNodeTypes, e.g. "UCustomizableObjectNodeFloatParameter".
 * Values are in Unreal text export format, e.g. "0.5", "(R=1,G=0,B=0,A=1)" or "/Game/Meshes/SKM_Body.SKM_Body".
 * Asset paths may be content browser virtual paths (e.g. "/All/Game/...").
 * The object's own settings (compile options...) are GetCustomizableObjectInfo's Properties, set with SetCustomizableObjectProperties.
 * UV layouts are read with GetLayoutInfo and GetLayoutUVInfo, and edited with SetLayoutProperties and the layout block functions.
 * As in the content browser, objects in folders the user cannot see are not found, read-only folders cannot be edited, and an
 * object cannot reference an asset the project's asset reference policy refuses (e.g. free content referencing paid content).
 *
 * Every change is one undo step. Errors raise, with a message starting with "[Code:Argument]". Assets are not saved.
 */
UCLASS(MinimalAPI)
class UCustomizableObjectScriptingSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	UE_API UCustomizableObjectScriptingSubsystem();
	UE_API virtual ~UCustomizableObjectScriptingSubsystem() override;

	//~ Begin UEditorSubsystem Interface
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	//~ End UEditorSubsystem Interface

	/** Registers or unregisters the class as a toolset. Python can call the functions either way. */
	UE_API void SetToolsetEnabled(bool bEnabled);

	//~ Begin IToolsetProvider Interface
	virtual bool UsesInstanceDispatch() const override
	{
		return true;
	}
	UE_API virtual UObject* ResolveToolDispatchTarget() const override;
	UE_API virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End IToolsetProvider Interface

	// Assets

	/**
	 * Creates a Customizable Object asset, with a graph holding its base Object node.
	 * @param AssetPath Path of the new asset, e.g. "/Game/Characters/CO_Character".
	 * @param ParentObject Customizable Object the new one is a child of. Null or left out for a root object.
	 * @param ParentGroupNode Name, or group name, of a Group node of ParentObject's graph. Required if ParentObject is set.
	 * @param bMakeUniqueName If an asset exists at AssetPath, create the new one next to it with a free name, as the content browser
	 *                        makes it (e.g. "CO_Character1"), rather than fail.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API UCustomizableObject* CreateCustomizableObject(const FString& AssetPath, UCustomizableObject* ParentObject = nullptr, const FString& ParentGroupNode = TEXT(""), bool bMakeUniqueName = false);

	/**
	 * Deletes a Customizable Object asset. Refuses, listing them, while other assets reference it (e.g. a child object, an
	 * External Pin reading it or an instance), saved or not: unlike the content browser's Force Delete, it never clears them.
	 * @param AssetPath Path of the asset, e.g. "/Game/Characters/CO_Character". Virtual paths are accepted.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void DeleteCustomizableObject(const FString& AssetPath);

	/**
	 * Makes a Customizable Object a child of another one, attached to a Group node of the parent, or a root object again.
	 * @param Object The Customizable Object to attach to a parent, or to make a root object.
	 * @param ParentObject Null or left out to make Object a root object.
	 * @param ParentGroupNode Name, or group name, of a Group node of ParentObject's graph. Ignored if ParentObject is null.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetParentObject(UCustomizableObject* Object, UCustomizableObject* ParentObject = nullptr, const FString& ParentGroupNode = TEXT(""));

	/**
	 * Returns the parent of a Customizable Object, its own settings (Properties: compile options...) and, once it is
	 * compiled, its components, parameters and states with their runtime parameters and settings (mesh and texture
	 * streaming, live update mode, forced parameter values). States are set in the States property of the base Object node;
	 * without any, the object has one state, "Default".
	 * @param Object The Customizable Object to read.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingObjectInfo GetCustomizableObjectInfo(UCustomizableObject* Object);

	/**
	 * Sets settings of a Customizable Object itself, as listed in its info's Properties, as the Customizable Object editor's
	 * details panel sets them, as one undo step: e.g. compile options such as bUseLegacyLayouts, or MeshCompileType with the
	 * WorkingSet it uses. Root-only settings (most compile options) cannot be set on a child object, whose compilation
	 * uses its root's. Nothing is set if any setting cannot be.
	 * @param Object The Customizable Object to edit.
	 * @param Properties Setting name to value, in the format of SetNodeProperties, e.g. MeshCompileType "Full".
	 * @return The object info, with its updated settings.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingObjectInfo SetCustomizableObjectProperties(UCustomizableObject* Object, const TMap<FString, FString>& Properties);

	/**
	 * Compiles a Customizable Object synchronously, and returns the compiler's errors and warnings. Compile the root
	 * object to validate the whole hierarchy.
	 * @param Object The Customizable Object to compile.
	 * @param bGatherReferences Gather the asset references the object uses. Modifies the object.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingCompileResult CompileCustomizableObject(UCustomizableObject* Object, bool bGatherReferences);

	// Discovery

	/**
	 * Lists the node types that can be added, without their pins and properties (see GetNodeTypeInfo).
	 * @param Filter Case-insensitive text matched against the type, display name and category. Empty lists everything.
	 * @param bOnlyRecommended Only list the node types recommended for new graphs: those the graph editor's context menu offers
	 *                         that are neither experimental nor deprecated (the menu shows those too, with a badge). Others are
	 *                         legacy types kept to load old graphs, or nodes the editor creates itself. Some menu entries are one
	 *                         type with a property preset, e.g. UCONodeSwitch with a PinType.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TArray<FCustomizableObjectScriptingNodeTypeInfo> ListNodeTypes(const FString& Filter, bool bOnlyRecommended);

	/**
	 * Returns a node type with the pins and settable properties of a new node of that type.
	 * @param NodeType Node type from ListNodeTypes, e.g. "UCustomizableObjectNodeFloatParameter".
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingNodeTypeInfo GetNodeTypeInfo(const FString& NodeType);

	// Graph

	/**
	 * Returns the nodes of a Customizable Object graph, with their pins, and its links.
	 * @param Object The Customizable Object to read.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingGraphInfo GetGraphInfo(UCustomizableObject* Object);

	// Nodes

	/**
	 * Returns a node with its pins, their links, and its settable properties.
	 * @param Object The Customizable Object to read.
	 * @param NodeName Name of a node of Object, as GetGraphInfo returns it (e.g. "CustomizableObjectNodeFloatParameter_0"), not its title.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingNodeInfo GetNodeInfo(UCustomizableObject* Object, const FString& NodeName);

	/**
	 * Adds a node.
	 * @param Object The Customizable Object to edit.
	 * @param NodeType Node type from ListNodeTypes, e.g. "UCustomizableObjectNodeFloatParameter".
	 * @param Properties Property name to value, set before the node builds its pins (e.g. a switch's pin type), as the
	 *                   graph editor's context menu does. Nothing is added if any property cannot be set.
	 *                   A value cannot reference an object private to another package (e.g. a subobject of another
	 *                   Customizable Object), as the object could not be saved then, nor an asset the project's asset
	 *                   reference policy does not let Object reference, as the editor's asset pickers would not offer it.
	 * @param Position Graph editor position, layout only.
	 * @return The node, with its pins and properties.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingNodeInfo AddNode(UCustomizableObject* Object, const FString& NodeType, const TMap<FString, FString>& Properties, FVector2D Position);

	/**
	 * Sets properties of a node, as listed in its Properties, as one undo step. The node updates as when the details
	 * panel edits them, then rebuilds its pins from them, keeping its links where the pins remain. Values are set in the
	 * order the node type declares its properties, and each one keeps the value given, even if setting a later one changes
	 * it (e.g. a projector's ProjectorBone resets its DefaultValue). Nothing is set if any property cannot be.
	 * Also sets the settings of a comment box: NodeWidth, NodeHeight (at least 1), CommentColor, FontSize (1 to 1000),
	 * bCommentBubbleVisible_InDetailsPanel ("Show Bubble When Zoomed"), bColorCommentBubble ("Color Bubble"), MoveMode
	 * (GroupMovement moves the nodes inside the box with it, NoGroupMovement does not) and NodeDetails (its tooltip).
	 * @param Object The Customizable Object to edit.
	 * @param NodeName Name of a node or comment box of Object, as GetGraphInfo returns it.
	 * @param Properties Property name to value. A partial struct value (e.g. "(R=1)") only sets the fields it lists.
	 *                   A value cannot reference an object private to another package, as for AddNode.
	 * @return The node, with its updated pins.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingNodeInfo SetNodeProperties(UCustomizableObject* Object, const FString& NodeName, const TMap<FString, FString>& Properties);

	/**
	 * Moves a node in the graph editor.
	 * @param Object The Customizable Object to edit.
	 * @param NodeName Name of a node or comment box of Object, as GetGraphInfo returns it.
	 * @param Position Graph editor position, layout only.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetNodePosition(UCustomizableObject* Object, const FString& NodeName, FVector2D Position);

	/**
	 * Sets the comment of a node: the text of a comment box, or the comment bubble shown above any other node.
	 * @param Object The Customizable Object to edit.
	 * @param NodeName Name of a node or comment box of Object, as GetGraphInfo returns it.
	 * @param Comment An empty comment removes the bubble.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetNodeComment(UCustomizableObject* Object, const FString& NodeName, const FString& Comment);

	/**
	 * Adds a comment box: a frame with a title, to group and describe the nodes inside it. It has no pins. Its other
	 * settings (font size, bubble, move mode...) start as the graph editor's preferences set them; read them in its
	 * Properties and change them, or its size and color, with SetNodeProperties. Move it with SetNodePosition, retitle it
	 * with SetNodeComment, remove it with RemoveNodes.
	 * @param Object The Customizable Object to edit.
	 * @param Comment Title of the box.
	 * @param Position Graph editor position of its top left corner, layout only. To frame nodes, start about 50 above and
	 *                 to the left of them.
	 * @param Size Width and height, at least 1. The graph editor makes 400 x 100 boxes.
	 * @param Color The graph editor's default is white: (R=1,G=1,B=1,A=1).
	 * @return The comment box, with its properties.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingNodeInfo AddComment(UCustomizableObject* Object, const FString& Comment, FVector2D Position, FVector2D Size, FLinearColor Color);

	/**
	 * Removes nodes and comment boxes, and their links, as the graph editor's Delete command does, as one undo step. Nothing
	 * is removed if any node is not found or cannot be removed (bCanDelete false, e.g. the base Object node).
	 * @param Object The Customizable Object to edit.
	 * @param NodeNames Names of nodes or comment boxes of Object, as GetGraphInfo returns them.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void RemoveNodes(UCustomizableObject* Object, const TArray<FString>& NodeNames);

	// Pins

	/**
	 * Adds a pin to a node that has an "Add pin" button in the graph editor (bCanAddPin), as pressing it does: e.g. a LOD
	 * input of a Skeletal Mesh Make node, or a morph input of a Mesh Morph Stack Definition node.
	 * @param Object The Customizable Object to edit.
	 * @param NodeName Name of a node of Object with bCanAddPin.
	 * @return The pins added.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API TArray<FCustomizableObjectScriptingPinInfo> AddPin(UCustomizableObject* Object, const FString& NodeName);

	/**
	 * Removes a pin the node allows to remove (bCanRemove), as the graph editor's "Remove pin" menu entry does: usually a
	 * pin added with AddPin. Some nodes keep at least one such pin, or refuse to remove a linked pin: remove the link first.
	 * @param Object The Customizable Object to edit.
	 * @param PinPath Path of an input or output pin.
	 * @param Direction "Input" or "Output". Required when the node has an input and an output pin of that name, which is
	 *                  rejected as ambiguous otherwise; empty to find the pin in either direction.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void RemovePin(UCustomizableObject* Object, const FString& PinPath, const FString& Direction = TEXT(""));

	/**
	 * Sets the name typed in a pin's name box in the graph editor (EditableName), for pins that have one (bCanRename): e.g.
	 * the morph a Mesh Morph Stack Definition input applies. Its pin path does not change.
	 * @param Object The Customizable Object to edit.
	 * @param PinPath Path of an input or output pin.
	 * @param Name The name to type in the pin's name box.
	 * @param Direction "Input" or "Output". Required when the node has an input and an output pin of that name, which is
	 *                  rejected as ambiguous otherwise; empty to find the pin in either direction.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetPinName(UCustomizableObject* Object, const FString& PinPath, const FString& Name, const FString& Direction = TEXT(""));

	/**
	 * Sets settings of a pin, as listed in its Properties (in its node's PinDetails), as the node's Pin Viewer edits them, as one undo step: e.g. the
	 * PinMode of a Mesh Section's texture pin ("Mutable" when Mutable must modify the texture, as images projected or added
	 * by modifiers need), its UVLayoutMode or its ReferenceTexture. Some settings cannot change while the pin is linked
	 * (e.g. PinMode): set them before linking. The node may rebuild its pins. Nothing is set if any setting cannot be.
	 * @param Object The Customizable Object to edit.
	 * @param PinPath Path of an input or output pin of Object: "NodeName.PinName".
	 * @param Properties Setting name to value, in the format of SetNodeProperties.
	 * @param Direction "Input" or "Output", as for SetPinName.
	 * @return The node, with its rebuilt pins.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingNodeInfo SetPinProperties(UCustomizableObject* Object, const FString& PinPath, const TMap<FString, FString>& Properties, const FString& Direction = TEXT(""));

	/**
	 * Changes the type or subtype of a pin, as the "Pin Type" and "Pin Subtype" entries of the pin's context menu in the graph
	 * editor do, for pins with AllowedPinTypes or AllowedPinSubTypes: e.g. a parameter pin of a Material Modify node (Float, Color,
	 * Texture or Passthrough Texture), a layer pin of a Texture Layer node, or a material slot pin of a Skeletal Mesh Component
	 * node (Overlay or Override). As in the graph editor, a linked pin cannot change its type, but can change its subtype. The
	 * node rebuilds its pins, as one undo step: the pin may get other settings and another path. Nothing is set if any value
	 * cannot be.
	 * @param Object The Customizable Object to edit.
	 * @param PinPath Path of an input or output pin of Object: "NodeName.PinName".
	 * @param PinType One of the pin's AllowedPinTypes, or None to keep its type.
	 * @param PinSubType One of the pin's AllowedPinSubTypes, or None to keep its subtype. Checked against the pin before its
	 *                   type changes.
	 * @param Direction "Input" or "Output", as for SetPinName.
	 * @return The node, with its rebuilt pins.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingNodeInfo SetPinType(UCustomizableObject* Object, const FString& PinPath, FName PinType, FName PinSubType = NAME_None, const FString& Direction = TEXT(""));

	/**
	 * Hides or shows a pin, as the visibility box of the node's Pin Viewer does. Only unlinked pins of nodes with a Pin
	 * Viewer can be hidden, and some nodes keep some pins visible; any pin can be shown.
	 * @param Object The Customizable Object to edit.
	 * @param PinPath Path of an input or output pin of Object: "NodeName.PinName".
	 * @param bHidden True to hide the pin, false to show it.
	 * @param Direction "Input" or "Output", as for SetPinName.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetPinHidden(UCustomizableObject* Object, const FString& PinPath, bool bHidden, const FString& Direction = TEXT(""));

	/**
	 * Sets settings of a UV layout (its Properties), as its layout editor does, as one undo step: a mesh pin's layout, or a
	 * node's own (e.g. the blocks an Edit Mesh Section patches; none on a new node). A new mesh pin layout is 4x4 with one
	 * block covering it. Grid sizes are powers of two up to 128; with the Fixed PackingStrategy, GridSize is at most
	 * MaxGridSize. A new GridSize scales the blocks to keep covering the same UVs; one that would make two blocks without a
	 * mask overlap that did not before is refused, as only the first would get the vertices of the shared cells. Blocks are
	 * edited with the block functions. Nothing is set if any setting cannot be.
	 * @param Object The Customizable Object to edit.
	 * @param NodeNameOrPinPath The node, for its own layouts, or the path of a mesh pin.
	 * @param LayoutIndex From 0 to the node's or the pin's NumLayouts - 1.
	 * @param Properties Setting name to value, as for SetNodeProperties, e.g. GridSize "(X=8,Y=8)".
	 * @param Direction "Input" or "Output", for a pin path, as for SetPinName.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetLayoutProperties(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const TMap<FString, FString>& Properties, const FString& Direction = TEXT(""));

	/**
	 * Returns a UV layout: its settings and its blocks, with the Ids the block functions take.
	 * @param Object The Customizable Object to read.
	 * @param NodeNameOrPinPath The node or the mesh pin, as for SetLayoutProperties.
	 * @param LayoutIndex From 0 to the node's or the pin's NumLayouts - 1.
	 * @param Direction "Input" or "Output", for a pin path, as for SetPinName.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingLayoutInfo GetLayoutInfo(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const FString& Direction = TEXT(""));

	/**
	 * Returns what a UV layout's layout editor shows of its mesh: the grid cells its UVs fall in, those no block covers, and
	 * the automatic blocks. Loads the mesh if needed.
	 * @param Object The Customizable Object to read.
	 * @param NodeNameOrPinPath The node or the mesh pin, as for SetLayoutProperties.
	 * @param LayoutIndex From 0 to the node's or the pin's NumLayouts - 1.
	 * @param Direction "Input" or "Output", for a pin path, as for SetPinName.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingLayoutUVInfo GetLayoutUVInfo(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const FString& Direction = TEXT(""));

	/**
	 * Adds the automatic blocks (GetLayoutUVInfo's AutomaticBlocks) to a UV layout's blocks, as the layout editor's Consolidate
	 * Blocks does, as one undo step, so that they can be edited. Compiling makes them anyway. Every block gets a new Id. Needs
	 * a mesh (a modifier's layout has none), the Rectangles AutomaticBlocksStrategy and a PackingStrategy other than Overlay.
	 * @param Object The Customizable Object to edit.
	 * @param NodeNameOrPinPath The node or the mesh pin, as for SetLayoutProperties.
	 * @param LayoutIndex From 0 to the node's or the pin's NumLayouts - 1.
	 * @param Direction "Input" or "Output", for a pin path, as for SetPinName.
	 * @return The layout's blocks, the added ones last.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API TArray<FCustomizableObjectScriptingLayoutBlockInfo> AddAutomaticLayoutBlocks(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const FString& Direction = TEXT(""));

	/**
	 * Adds a block to a UV layout, with a new Id, as the layout editor's Add Block does, as one undo step. Not for an Overlay
	 * layout. Nothing is added if any value cannot be set.
	 * @param Object The Customizable Object to edit.
	 * @param NodeNameOrPinPath The node or the mesh pin, as for SetLayoutProperties.
	 * @param LayoutIndex From 0 to the node's or the pin's NumLayouts - 1.
	 * @param Min Top left cell.
	 * @param Max Bottom right corner, excluded: Min (0,0) and Max (2,1) is two cells.
	 * @param Properties Its other fields, as for SetLayoutBlockProperties, e.g. Priority "1". Empty for the defaults.
	 * @param Direction "Input" or "Output", for a pin path, as for SetPinName.
	 * @return The new block.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingLayoutBlockInfo AddLayoutBlock(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, FIntPoint Min, FIntPoint Max, const TMap<FString, FString>& Properties, const FString& Direction = TEXT(""));

	/**
	 * Removes blocks of a UV layout, as the layout editor's Delete does, as one undo step. Not for an Overlay layout. Nothing
	 * is removed if any block is not found.
	 * @param Object The Customizable Object to edit.
	 * @param NodeNameOrPinPath The node or the mesh pin, as for SetLayoutProperties.
	 * @param LayoutIndex From 0 to the node's or the pin's NumLayouts - 1.
	 * @param BlockIds The Ids of the blocks.
	 * @param Direction "Input" or "Output", for a pin path, as for SetPinName.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void RemoveLayoutBlocks(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const TArray<FString>& BlockIds, const FString& Direction = TEXT(""));

	/**
	 * Sets the same field values on blocks of a UV layout, as the layout editor does on the selected blocks, as one undo step,
	 * keeping their Ids. A value can give only some fields: e.g. Max "(X=2)" keeps each block's Max.Y. Not for an Overlay
	 * layout. Nothing is set if any block is not found or any value cannot be set.
	 * @param Object The Customizable Object to edit.
	 * @param NodeNameOrPinPath The node or the mesh pin, as for SetLayoutProperties.
	 * @param LayoutIndex From 0 to the node's or the pin's NumLayouts - 1.
	 * @param BlockIds The Ids of the blocks.
	 * @param Properties Field name to value (the block's Properties), e.g. Max "(X=4,Y=2)" or Priority "1".
	 * @param Direction "Input" or "Output", for a pin path, as for SetPinName.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetLayoutBlockProperties(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const TArray<FString>& BlockIds, const TMap<FString, FString>& Properties, const FString& Direction = TEXT(""));

	/**
	 * Sets the Expose Pin node an External Pin node takes its value from, as its details panel does: the External Pin's
	 * output then carries what is linked to the Expose Pin's input, in the same or another object. Both nodes must have the
	 * same PinType. The node info of an External Pin reports its current source.
	 * @param Object The Customizable Object to edit.
	 * @param NodeName An External Pin node (UCustomizableObjectNodeExternalPin) of Object.
	 * @param SourceObject The object of the Expose Pin node; it can be Object.
	 * @param ExposePinNodeName An Expose Pin node (UCustomizableObjectNodeExposePin) of SourceObject. Empty to only set the
	 *                          object, without an Expose Pin, as choosing the object in the details panel does.
	 * @return The External Pin node.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingNodeInfo SetExternalPinSource(UCustomizableObject* Object, const FString& NodeName, UCustomizableObject* SourceObject, const FString& ExposePinNodeName);

	// Links

	/**
	 * Links an output pin to an input pin, as the graph editor does. An input pin that is not an array loses its previous link.
	 * A hidden pin (e.g. a material parameter of a Mesh Section node, hidden until used) is shown, as a linked pin cannot be hidden.
	 * @param Object The Customizable Object to edit.
	 * @param OutputPinPath Path of an output pin of Object: "NodeName.PinName".
	 * @param InputPinPath Path of an input pin of Object: "NodeName.PinName".
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void AddLink(UCustomizableObject* Object, const FString& OutputPinPath, const FString& InputPinPath);

	/**
	 * Removes the link between an output pin and an input pin, also of an orphaned pin (see PinDetails' bIsOrphaned).
	 * @param Object The Customizable Object to edit.
	 * @param OutputPinPath Path of the linked output pin: "NodeName.PinName".
	 * @param InputPinPath Path of the linked input pin: "NodeName.PinName".
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void RemoveLink(UCustomizableObject* Object, const FString& OutputPinPath, const FString& InputPinPath);

	/**
	 * Removes every link of a pin, as the graph editor's "Break All Pin Links" menu entry does, also of an orphaned pin (see
	 * PinDetails' bIsOrphaned).
	 * @param Object The Customizable Object to edit.
	 * @param PinPath Path of an input or output pin of Object: "NodeName.PinName".
	 * @param Direction "Input" or "Output", as for SetPinName.
	 * @return Number of links removed; 0 if the pin had none.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API int32 RemoveAllLinks(UCustomizableObject* Object, const FString& PinPath, const FString& Direction = TEXT(""));

private:
	/** While set, registers the class as a toolset whenever the toolset registry is loaded. */
	TUniquePtr<UE::Toolset::FToolsetRegistration> ToolsetRegistration;
};

#undef UE_API
