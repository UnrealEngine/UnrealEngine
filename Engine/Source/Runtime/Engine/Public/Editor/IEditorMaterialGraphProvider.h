// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "MaterialValueType.h"
#include "UObject/NameTypes.h"

#if WITH_EDITOR

class UClass;
class UEdGraph;
class UEdGraphNode;
class UEdGraphPin;
class UMaterial;
class UMaterialFunction;
class UMaterialExpression;
struct FGraphActionMenuBuilder;
struct FLinearColor;
class FText;

/** Engine-side identifiers for the UMaterialGraphSchema::PSC_* pin sub-category FNames. */
enum class EMaterialGraphPinSubCategory : uint8
{
	None,
	Red,
	RGB,
	RGBA,
	RG,
	Int,
	Byte,
	Bool,
	Name,
	Vector4,
};

/**
 * Editor-side material-graph operations callable from the runtime Engine module
 * (used by UMaterialExpression / UMaterialFunction edit-time code).
 */
class IEditorMaterialGraphProvider
{
public:
	virtual ~IEditorMaterialGraphProvider() = default;

	/** Maps an Engine pin sub-category id to the matching UMaterialGraphSchema::PSC_* FName. */
	virtual FName GetPinSubCategory(EMaterialGraphPinSubCategory InSubCategory) const = 0;

	/** UMaterialExpression::RefreshNode body: propagate change / clear visualization cache / update material+detail view (or mark dirty). */
	virtual void RefreshMaterialGraphNode(UEdGraphNode* GraphNode, bool bUpdatePreview) const = 0;

	/** CastChecked<UMaterialGraphNode>(GraphNode)->RecreateAndLinkNode(). */
	virtual void RecreateAndLinkMaterialGraphNode(UEdGraphNode* GraphNode) const = 0;

	/** Whether GraphNode IsA UMaterialGraphNode with at least one connected output pin. */
	virtual bool MaterialGraphNodeHasConnectedOutputs(const UEdGraphNode* GraphNode) const = 0;

	/** Sets UMaterialGraphNode_Comment::CommentColor. */
	virtual void SetMaterialCommentNodeColor(UEdGraphNode* GraphNode, const FLinearColor& InColor) const = 0;

	/** Sets UMaterialGraphNode_Comment::FontSize. */
	virtual void SetMaterialCommentNodeFontSize(UEdGraphNode* GraphNode, int32 InFontSize) const = 0;

	/** Sets UMaterialGraphNode_Comment::bColorCommentBubble. */
	virtual void SetMaterialCommentNodeColorBubble(UEdGraphNode* GraphNode, bool bInColorBubble) const = 0;

	/** Sets UMaterialGraphNode_Comment bubble-visible/pinned trio from a single flag. */
	virtual void SetMaterialCommentNodeBubbleVisible(UEdGraphNode* GraphNode, bool bInVisible) const = 0;

	/** Sets UMaterialGraphNode_Comment::MoveMode to GroupMovement (true) or NoGroupMovement (false). */
	virtual void SetMaterialCommentNodeGroupMode(UEdGraphNode* GraphNode, bool bInGroupMode) const = 0;

	/** Sets UMaterialGraphNode_Comment::bLocked. */
	virtual void SetMaterialCommentNodeLocked(UEdGraphNode* GraphNode, bool bInLocked) const = 0;

	/** Renames a UMaterialGraphNode_Composite::BoundGraph to NewName if it differs (no-op for non-composite nodes). */
	virtual void RenameMaterialCompositeBoundGraph(UEdGraphNode* GraphNode, const FString& NewName) const = 0;

	/** Material->MaterialGraph->Modify/LinkGraphNodesFromMaterial/LinkMaterialExpressionsFromGraph. */
	virtual void RelinkMaterialGraphForMaterial(UMaterial* Material) const = 0;

	/** Material->MaterialGraph->Modify() (no-op if the material has no graph). */
	virtual void ModifyMaterialGraph(UMaterial* Material) const = 0;

	/** Material->MaterialGraph->RebuildGraph() (no-op if the material has no graph). */
	virtual void RebuildMaterialGraph(UMaterial* Material) const = 0;

	/** Material->MaterialGraph->MarkPackageDirty() (no-op if the material has no graph). */
	virtual void MarkMaterialGraphPackageDirty(UMaterial* Material) const = 0;

	/** UMaterialFunction::MaterialGraph->NotifyGraphChanged(). */
	virtual void NotifyMaterialFunctionGraphChanged(UMaterialFunction* MaterialFunction) const = 0;

	/**
	 * Builds + registers a FMaterialGraphSchemaAction_NewNode (MaterialExpressionClass + PostCreationDelegate)
	 * into the given action menu builder. Used by UMaterialExpressionConvert::RegisterAdditionalMenuActions.
	 */
	virtual void AddMaterialNewNodeAction(
		FGraphActionMenuBuilder& ActionMenuBuilder,
		const FText& Category,
		const FText& MenuDesc,
		const FText& Tooltip,
		const FText& Keywords,
		UClass* MaterialExpressionClass,
		TDelegate<void(UMaterialExpression*)> PostCreationDelegate) const = 0;

	/** Returns the material value type of a pin on a material graph node, such as the pin being dragged when the context menu opens. */
	virtual EMaterialValueType GetMaterialPinValueType(UEdGraphPin const* MaterialPin) const = 0;
};

extern ENGINE_API IEditorMaterialGraphProvider* GEditorMaterialGraphProvider;

#endif // WITH_EDITOR
