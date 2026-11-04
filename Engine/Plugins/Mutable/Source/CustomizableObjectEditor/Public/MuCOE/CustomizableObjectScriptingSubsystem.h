// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "MuCO/CustomizableObjectInstance.h"
#include "MuCO/CustomizableObjectParameterTypeDefinitions.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/Function.h"
#include "Templates/SubclassOf.h"
#include "Templates/UniquePtr.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MuCOE/CustomizableObjectScriptingTypes.h"

#include "CustomizableObjectScriptingSubsystem.generated.h"

#define UE_API CUSTOMIZABLEOBJECTEDITOR_API

class UAnimInstance;
class UCustomizableObject;
class UCustomizableObjectInstance;
class UMaterialInterface;
class USkeletalMesh;
class UTexture;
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
 *
 * Node types are node class names from ListNodeTypes, e.g. "UCustomizableObjectNodeFloatParameter".
 * Values are in Unreal text export format, e.g. "0.5", "(R=1,G=0,B=0,A=1)" or "/Game/Meshes/SKM_Body.SKM_Body".
 * Asset paths may be content browser virtual paths (e.g. "/All/Game/...").
 * The object's own settings (compile options...) are GetCustomizableObjectInfo's Properties, set with SetCustomizableObjectProperties.
 * As in the content browser, objects in folders the user cannot see are not found, read-only folders cannot be edited, and an
 * object cannot reference an asset the project's asset reference policy refuses (e.g. free content referencing paid content).
 *
 * Instances: CreateCustomizableObjectInstance, then, once its object is compiled, GetCustomizableObjectInstanceInfo for its
 * parameters and their values, the typed Set...Parameter functions (SetFloatParameter, SetEnumParameter...), and
 * UpdateCustomizableObjectInstance followed by GetCustomizableObjectInstanceUpdateStatus to generate it.
 *
 * BakeCustomizableObjectInstance turns an instance into regular assets (meshes, materials, textures), which it saves.
 *
 * Every change is one undo step. Errors raise, with a message starting with "[Code:Argument]". Assets are not saved, except
 * by BakeCustomizableObjectInstance.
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
	 * compiled, its components, parameters (with their types, values and default values) and states with their runtime parameters and settings (mesh and texture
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
	 * Sets settings of a pin, as listed in its Properties, as the node's Pin Viewer edits them, as one undo step: e.g. the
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
	 * Sets settings of a UV layout, as listed in its Properties, as the node's layout editor edits them, as one undo step: the
	 * layouts of a mesh pin (Skeletal Mesh, Skeletal Mesh Parameter and Table nodes), or a node's own layout (the blocks an
	 * Edit Mesh Section patches or a Remove Mesh Blocks removes, which select nothing on a new node). Grid sizes are powers of
	 * two up to 128, GridSize at most MaxGridSize with the Fixed PackingStrategy, and blocks are rectangles of grid cells inside
	 * GridSize. A block given without an Id gets a new one. Nothing is set if any setting cannot be.
	 * @param Object The Customizable Object to edit.
	 * @param NodeNameOrPinPath The node, for its own layouts, or the path of a mesh pin, for the pin's layouts.
	 * @param LayoutIndex The layout's Index in the node's or the pin's Layouts.
	 * @param Properties Setting name to value, in the format of SetNodeProperties, e.g. GridSize "(X=8,Y=8)" or Blocks
	 *                   "((Min=(X=0,Y=0),Max=(X=4,Y=2)),(Min=(X=4,Y=0),Max=(X=8,Y=8),Priority=1))".
	 * @param Direction "Input" or "Output", for a pin path, as for SetPinName.
	 * @return The node.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingNodeInfo SetLayout(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const TMap<FString, FString>& Properties, const FString& Direction = TEXT(""));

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
	 * Removes the link between an output pin and an input pin.
	 * @param Object The Customizable Object to edit.
	 * @param OutputPinPath Path of the linked output pin: "NodeName.PinName".
	 * @param InputPinPath Path of the linked input pin: "NodeName.PinName".
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void RemoveLink(UCustomizableObject* Object, const FString& OutputPinPath, const FString& InputPinPath);

	/**
	 * Removes every link of a pin, as the graph editor's "Break All Pin Links" menu entry does.
	 * @param Object The Customizable Object to edit.
	 * @param PinPath Path of an input or output pin of Object: "NodeName.PinName".
	 * @param Direction "Input" or "Output", as for SetPinName.
	 * @return Number of links removed; 0 if the pin had none.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API int32 RemoveAllLinks(UCustomizableObject* Object, const FString& PinPath, const FString& Direction = TEXT(""));

	// Instances

	/**
	 * Creates a Customizable Object instance asset, as the Customizable Object's "Create New Instance" menu entry does. Its
	 * parameters can be read and set once Object is compiled.
	 * @param AssetPath Path of the new asset, e.g. "/Game/Characters/CO_Character_Inst".
	 * @param Object The Customizable Object the instance is of. It does not need to be compiled.
	 * @param bMakeUniqueName If an asset exists at AssetPath, create the new one next to it with a free name, as for CreateCustomizableObject.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API UCustomizableObjectInstance* CreateCustomizableObjectInstance(const FString& AssetPath, UCustomizableObject* Object, bool bMakeUniqueName = false);

	/**
	 * Deletes a Customizable Object instance asset. Refuses, listing them, while other assets reference it, as DeleteCustomizableObject does.
	 * @param AssetPath Path of the asset, e.g. "/Game/Characters/CO_Character_Inst". Virtual paths are accepted.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void DeleteCustomizableObjectInstance(const FString& AssetPath);

	/**
	 * Makes an instance an instance of another Customizable Object. Parameters the objects share keep their values; others
	 * take the new object's defaults once it is compiled.
	 * @param Instance The instance to edit.
	 * @param Object The Customizable Object the instance is to be of.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetInstanceCustomizableObject(UCustomizableObjectInstance* Instance, UCustomizableObject* Object);

	/**
	 * Returns the object of an instance and, once that is compiled, its current state and its parameters with their values.
	 * Their types, values and defaults are the object's: see GetCustomizableObjectInfo. Which parameters have an effect is
	 * known once the instance is updated: see GetCustomizableObjectInstanceUpdateResult.
	 * @param Instance The instance to read.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingInstanceInfo GetCustomizableObjectInstanceInfo(UCustomizableObjectInstance* Instance);

	/**
	 * Sets the state of an instance, as the instance editor's state selector does. Its object must be compiled.
	 * @param Instance The instance to edit.
	 * @param State A state of the instance's object, as GetCustomizableObjectInfo lists them.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetInstanceState(UCustomizableObjectInstance* Instance, const FString& State);

	/**
	 * Sets parameters of an instance back to their object's defaults, as the instance editor's reset buttons do, as one undo
	 * step. Its object must be compiled. Nothing is reset if any parameter is not found.
	 * @param Instance The instance to edit.
	 * @param ParameterNames Parameters to reset. Empty resets all of them.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void ResetInstanceParameters(UCustomizableObjectInstance* Instance, const TArray<FString>& ParameterNames);

	/**
	 * Sets random values to the Float (between 0 and 1, whatever the parameter's range), Bool, enum and Color parameters of an
	 * instance. Others keep their values. Its object must be compiled.
	 * @param Instance The instance to edit.
	 * @param Seed The same seed gives the same values for the same compiled object.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void RandomizeInstanceParameters(UCustomizableObjectInstance* Instance, int32 Seed);

	/**
	 * Starts generating the meshes, materials and textures of an instance from its parameters, and returns at once: poll
	 * GetCustomizableObjectInstanceUpdateStatus until its Status is no longer "Updating", then read
	 * GetCustomizableObjectInstanceUpdateResult. An update Mutable discards (e.g. mutable.GenerateInstancesWithinRange set, for an
	 * instance no component uses) leaves the Status "NotUpdated", without a result.
	 * The editor makes progress between calls.
	 * Its object must be compiled. The Set...Parameter functions also start an update, as the instance editor does.
	 * What is generated is transient: it is not saved with the instance.
	 * @param Instance The instance to update.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void UpdateCustomizableObjectInstance(UCustomizableObjectInstance* Instance);

	/**
	 * Returns whether an instance was updated, or is updating.
	 * @param Instance The instance to read.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingInstanceUpdateStatus GetCustomizableObjectInstanceUpdateStatus(UCustomizableObjectInstance* Instance);

	/**
	 * Returns the result of the last update of an instance, the components it generated (their meshes, materials and
	 * Animation Blueprints), and the parameters that had an effect.
	 * @param Instance The instance to read.
	 * @return No value while the instance is updating, or if it was not updated.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<FCustomizableObjectScriptingInstanceResult> GetCustomizableObjectInstanceUpdateResult(UCustomizableObjectInstance* Instance);

	/**
	 * Returns all the parameter values of an instance as text, as the instance editor's "Copy All Parameters" copies them, to
	 * set them back or on another instance with ImportInstanceParameters.
	 * @param Instance The instance to read.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<FString> ExportInstanceParameters(UCustomizableObjectInstance* Instance);

	/**
	 * Sets all the parameter values of an instance from text that ExportInstanceParameters returned, or that the instance
	 * editor's "Copy All Parameters" copied, as one undo step, and starts an update of it. The parameters the text lists are
	 * set, and the state it names; the others keep their values. The instance keeps its object: from an instance of another
	 * object, only the parameters both objects have are set, and the instance keeps its state. Its object must be compiled. Nothing is set if the text cannot be read, or references an asset the instance could not
	 * reference with a Set...Parameter function.
	 * @param Instance The instance to edit.
	 * @param Parameters The text.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void ImportInstanceParameters(UCustomizableObjectInstance* Instance, const FString& Parameters);

	// Instance baking

	/**
	 * Starts baking an instance into regular assets (skeletal meshes, materials, textures...), as the Customizable Object
	 * editor's "Bake Instance" does, and returns at once: poll GetCustomizableObjectInstanceBakeStatus until its Status is
	 * "Baked", then read GetCustomizableObjectInstanceBakeResult. The editor makes progress between calls. The bake compiles
	 * the object with high quality textures and updates a copy of the instance first, which can take a while.
	 * Unlike other functions, it saves the assets it bakes, without asking, overwriting assets of the same name in OutputPath.
	 * The baked assets reference the resources they do not bake (unless bExportAllResources), without the asset reference
	 * policy checks that functions setting a reference apply.
	 * Only one instance bakes at a time: while another one bakes, this raises, and while the editor's "Bake Instance" bakes one,
	 * the bake fails (its result's bSucceeded is false).
	 * @param Instance The instance to bake. The asset is not modified, but if the bake recompiles its object (for high quality
	 *                 textures), the object's instances lose what they generated and must be updated again.
	 * @param OutputPath Folder of the baked assets, e.g. "/Game/Baked". Virtual paths are accepted.
	 * @param BaseName Name part of every baked asset, e.g. "Character" for "SK_Character_Body". Empty for the instance's name.
	 *                 Without characters file names cannot have (e.g. ":" or "/").
	 * @param bExportAllResources Also bake the resources the instance uses unmodified (e.g. a texture Mutable passes through),
	 *                            rather than referencing them.
	 * @param bGenerateConstantMaterialInstances Bake Material Instance Constants rather than the instance's material instances.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void BakeCustomizableObjectInstance(UCustomizableObjectInstance* Instance, const FString& OutputPath, const FString& BaseName = TEXT(""),
		bool bExportAllResources = false, bool bGenerateConstantMaterialInstances = false);

	/**
	 * Returns whether an instance was baked, or is baking.
	 * @param Instance The instance to read.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API FCustomizableObjectScriptingInstanceBakeStatus GetCustomizableObjectInstanceBakeStatus(UCustomizableObjectInstance* Instance);

	/**
	 * Returns the result of the last bake of an instance, and the assets it saved.
	 * @param Instance The instance to read.
	 * @return No value while the instance is baking, or if the subsystem did not bake it.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<FCustomizableObjectScriptingInstanceBakeResult> GetCustomizableObjectInstanceBakeResult(UCustomizableObjectInstance* Instance);

	// Instance parameters
	//
	// Each type has a setter and a getter. The instance's object must be compiled, and the parameter must be of that type, as
	// GetCustomizableObjectInstanceInfo lists it. A getter returns no value (None, or null over the toolset) when it raises:
	// an object parameter's getter returns a null value set for a cleared parameter. A setter is one undo step, and starts an update of the instance, as the
	// instance editor does. An asset value, or an asset a struct value references, cannot be one the project's asset
	// reference policy does not let the instance reference, nor in a folder the user cannot see; null clears an asset value.

	/**
	 * @param Instance The instance to edit.
	 * @param ParameterName A Bool parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetBoolParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, bool Value);

	/**
	 * @param Instance The instance to read.
	 * @param ParameterName A Bool parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<bool> GetBoolParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName);

	/**
	 * @param Instance The instance to edit.
	 * @param ParameterName An Enum parameter.
	 * @param Value One of the parameter's EnumValues. "None" only if it is one of them, as for a One or None group.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetEnumParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, const FString& Value);

	/**
	 * @param Instance The instance to read.
	 * @param ParameterName An Enum parameter.
	 * @return The selected option.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<FString> GetEnumParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName);

	/**
	 * @param Instance The instance to edit.
	 * @param ParameterName A Float parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetFloatParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, float Value);

	/**
	 * @param Instance The instance to read.
	 * @param ParameterName A Float parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<float> GetFloatParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName);

	/**
	 * @param Instance The instance to edit.
	 * @param ParameterName A Color parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetColorParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, FLinearColor Value);

	/**
	 * @param Instance The instance to read.
	 * @param ParameterName A Color parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<FLinearColor> GetColorParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName);

	/**
	 * @param Instance The instance to edit.
	 * @param ParameterName A Transform parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetTransformParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, const FTransform& Value);

	/**
	 * @param Instance The instance to read.
	 * @param ParameterName A Transform parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<FTransform> GetTransformParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName);

	/**
	 * @param Instance The instance to edit.
	 * @param ParameterName A Projector parameter.
	 * @param Value Position, direction, up vector, scale, angle and projection type of the projector.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetProjectorParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, const FCustomizableObjectProjector& Value);

	/**
	 * @param Instance The instance to read.
	 * @param ParameterName A Projector parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<FCustomizableObjectProjector> GetProjectorParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName);

	/**
	 * @param Instance The instance to edit.
	 * @param ParameterName A Texture parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetTextureParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, UTexture* Value);

	/**
	 * @param Instance The instance to read.
	 * @param ParameterName A Texture parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<UTexture*> GetTextureParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName);

	/**
	 * @param Instance The instance to edit.
	 * @param ParameterName A SkeletalMesh parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetSkeletalMeshParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, USkeletalMesh* Value);

	/**
	 * @param Instance The instance to read.
	 * @param ParameterName A SkeletalMesh parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<USkeletalMesh*> GetSkeletalMeshParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName);

	/**
	 * @param Instance The instance to edit.
	 * @param ParameterName A Material parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetMaterialParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, UMaterialInterface* Value);

	/**
	 * @param Instance The instance to read.
	 * @param ParameterName A Material parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<UMaterialInterface*> GetMaterialParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName);

	/**
	 * @param Instance The instance to edit.
	 * @param ParameterName An AnimClass parameter.
	 * @param Value An Animation Blueprint's generated class.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetAnimClassParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, TSubclassOf<UAnimInstance> Value);

	/**
	 * @param Instance The instance to read.
	 * @param ParameterName An AnimClass parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<TSubclassOf<UAnimInstance>> GetAnimClassParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName);

	/**
	 * @param Instance The instance to edit.
	 * @param ParameterName An InstancedStruct parameter (an external type).
	 * @param Value A struct of the parameter's struct type, or of a type derived from it, as its DefaultValue shows it.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetInstancedStructParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, const FInstancedStruct& Value);

	/**
	 * @param Instance The instance to read.
	 * @param ParameterName An InstancedStruct parameter (an external type).
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<FInstancedStruct> GetInstancedStructParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName);

	/**
	 * @param Instance The instance to edit.
	 * @param ParameterName A Primitive parameter.
	 * @param Value A primitive, e.g. an FCustomizableObjectPlane; an FCustomizableObjectEmptyPrimitive for none.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "Mutable")
	UE_API void SetPrimitiveParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, const TInstancedStruct<FCustomizableObjectPrimitive>& Value);

	/**
	 * @param Instance The instance to read.
	 * @param ParameterName A Primitive parameter.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Mutable")
	UE_API TOptional<TInstancedStruct<FCustomizableObjectPrimitive>> GetPrimitiveParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName);

private:
	/**
	 * Makes a change to an instance as one undo step, then starts an update of it if its object is compiled, as the instance
	 * editor does. The instance's last update result is forgotten: its status is then the instance's own.
	 */
	void ApplyInstanceChange(UCustomizableObjectInstance* Instance, const FText& Description, TFunctionRef<void()> Change);

	/** Whether an update of an instance is running or queued, whoever started it. */
	bool IsUpdatePending(const UCustomizableObjectInstance& Instance) const;

	/** The result of the last update of an instance. No value while it is updating, or if it was not updated since it was loaded or its object compiled. */
	TOptional<EUpdateResult> FindLastUpdateResult(const UCustomizableObjectInstance& Instance) const;

	/** Bound to FBakingConfiguration::OnBakeOperationCompletedCallback by BakeCustomizableObjectInstance. Not callable from scripts. */
	UFUNCTION()
	void OnBakeOperationCompleted(const FCustomizableObjectInstanceBakeOutput BakeOperationOutput);

	/** The instance BakeCustomizableObjectInstance is baking, while bIsBaking. */
	TWeakObjectPtr<UCustomizableObjectInstance> BakingInstance;

	bool bIsBaking = false;

	/** The last bake of each instance the subsystem baked. */
	TMap<TWeakObjectPtr<UCustomizableObjectInstance>, FCustomizableObjectScriptingInstanceBakeResult> LastBakeResults;

	/** The last update UpdateCustomizableObjectInstance started for an instance, and its result. Defined in the .cpp. */
	struct FLastUpdate;

	/** Per instance, while its result is not known to be stale. */
	TMap<TWeakObjectPtr<UCustomizableObjectInstance>, TSharedPtr<FLastUpdate>> LastUpdateResults;

	uint32 LastUpdateSerial = 0;

	/** While set, registers the class as a toolset whenever the toolset registry is loaded. */
	TUniquePtr<UE::Toolset::FToolsetRegistration> ToolsetRegistration;
};

#undef UE_API
