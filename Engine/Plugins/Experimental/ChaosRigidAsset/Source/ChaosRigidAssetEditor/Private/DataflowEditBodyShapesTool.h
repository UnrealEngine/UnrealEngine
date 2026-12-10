// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "DataflowEditorTools/DataflowEditorToolBuilder.h"
#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"
#include "Math/Transform.h"
#include "Mechanics/CollisionPrimitivesMechanic.h"
#include "PhysicsAssetDataflowState.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/ShapeElem.h"
#include "RigidAssetShapeOverride.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

#include "DataflowEditBodyShapesTool.generated.h"

class FPhysicsDataCollection;
class UDataflowContextObject;
class UDataflowEditBodyShapesTool;
class UMaterialInterface;
class UPreviewGeometry;
class USkeletalMesh;
class UWorld;
struct FDataflowEditBodyShapes;
struct FPhysicsAssetDataflowState;

namespace UE::Dataflow
{
	class FContext;
}

/**
 * Opens up the mechanic's selection and gizmo placement.
 *
 * UCollisionPrimitivesMechanic broadcasts that the selection changed but keeps the selection itself
 * protected, and the tool needs it to show the selected element's dimensions and to reset it.
 */
UCLASS()
class UDataflowCollisionPrimitivesMechanic : public UCollisionPrimitivesMechanic
{
	GENERATED_BODY()

public:

	const TSet<int32>& GetSelectedPrimitiveIDs() const
	{
		return SelectedPrimitiveIDs;
	}

	/**
	 * Resync everything after the aggregate has been edited from outside the mechanic.
	 *
	 * UpdateDrawables alone is not enough: it re-seats the gizmo and recolours the lines, but leaves
	 * the line positions and the hit-test curves on the geometry they were built from, so picking
	 * would keep answering with the old shapes.
	 */
	void RefreshFromEditedGeometry()
	{
		RebuildDrawables(/*bRegenerateCurveLists*/ true);
		UpdateDrawables();
	}
};

/**
 * Dimensions of the selected collision element. Only the fields its type uses are shown.
 */
UCLASS()
class UDataflowEditBodyShapesToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	UPROPERTY(VisibleAnywhere, Category = "Selected Shape")
	FName BoneName;

	/** Drives which dimensions below are shown, so it is the type that must be kept current. */
	UPROPERTY(VisibleAnywhere, Category = "Selected Shape")
	TEnumAsByte<EAggCollisionShape::Type> ShapeType = EAggCollisionShape::Unknown;

	UPROPERTY(EditAnywhere, Category = "Selected Shape", meta = (Units = cm, ClampMin = "0.01",
		EditCondition = "ShapeType == EAggCollisionShape::Sphere || ShapeType == EAggCollisionShape::Sphyl", EditConditionHides))
	float Radius = 0.0f;

	/** Length of the capsule's straight section, excluding the two caps, matching FKSphylElem. */
	UPROPERTY(EditAnywhere, Category = "Selected Shape", meta = (Units = cm, ClampMin = "0.0",
		EditCondition = "ShapeType == EAggCollisionShape::Sphyl", EditConditionHides))
	float Length = 0.0f;

	/** Full side lengths of the box, not half-extents, matching FKBoxElem. */
	UPROPERTY(EditAnywhere, Category = "Selected Shape", meta = (Units = cm, ClampMin = "0.01",
		EditCondition = "ShapeType == EAggCollisionShape::Box", EditConditionHides))
	FVector Dimensions = FVector::ZeroVector;

	/**
	 * Click anywhere on a shape to select it. Turn this off to pick strictly by the drawn outline,
	 * which is the way to reach a shape buried inside another.
	 */
	UPROPERTY(EditAnywhere, Category = "Selection")
	bool bSelectThroughSurface = true;

	/** Put the selected elements back to the shapes their generator produced. */
	UFUNCTION(CallInEditor, Category = "Edits")
	void ResetSelected();

	/** Drop every override on this node. */
	UFUNCTION(CallInEditor, Category = "Edits")
	void ResetAll();

	TWeakObjectPtr<UDataflowEditBodyShapesTool> ToolWeak;
};

UCLASS()
class UDataflowEditBodyShapesToolBuilder : public UInteractiveToolBuilder, public IDataflowEditorToolBuilder
{
	GENERATED_BODY()

protected:

	//~ Begin IDataflowEditorToolBuilder
	virtual void GetSupportedConstructionViewModes(const UDataflowContextObject& ContextObject,
		TArray<const UE::Dataflow::IDataflowConstructionViewMode*>& Modes) const override;

	/** The shapes are picked against the shaded surface; wireframe only clutters it. */
	virtual bool CanSetConstructionViewWireframeActive() const override { return false; }

	/**
	 * The node's own render would otherwise sit in the viewport at the pre-edit positions, arguing
	 * with the geometry being dragged. The tool puts up its own mesh and shapes instead.
	 */
	virtual bool ShouldHideConstructionSceneComponents() const override { return true; }
	//~ End IDataflowEditorToolBuilder

	//~ Begin UInteractiveToolBuilder
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	//~ End UInteractiveToolBuilder
};

/**
 * Select and manipulate the collision shapes of an Edit Body Shapes node, Physics Asset Editor style.
 *
 * Every body in the incoming state is flattened into one component-space aggregate so that
 * UCollisionPrimitivesMechanic, which drives a single aggregate, can edit the whole asset at once.
 * On accept, the elements that no longer match the generated ones become overrides on the node.
 */
UCLASS()
class UDataflowEditBodyShapesTool : public UInteractiveTool
{
	GENERATED_BODY()

public:

	void Initialize(UDataflowContextObject* InContextObject, UWorld* InWorld);

	/** Restore the elements selected in the viewport to their generated shapes. */
	void ResetSelectedShapes();

	/** Restore every element to its generated shape, discarding all overrides. */
	void ResetAllShapes();

	/** Push the dimensions in the property panel onto the selected element. */
	void ApplyEditedDimensions();

private:

	//~ Begin UInteractiveTool
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI) override;
	virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;

	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override;
	//~ End UInteractiveTool

	/** One element of the flattened aggregate, and the body element it stands for. */
	struct FFlatShape
	{
		FName BoneName;
		TEnumAsByte<EAggCollisionShape::Type> ShapeType = EAggCollisionShape::Unknown;

		/** Index among the source body's elements of this type. */
		int32 ShapeIndex = 0;

		/** Index among the flattened aggregate's elements of this type, which is where it now lives. */
		int32 FlatTypeIndex = 0;

		/** Component-space transform of the owning bone, divided back out when overrides are gathered. */
		FTransform BoneTransform = FTransform::Identity;
	};

	/**
	 * Flatten GeneratedState into GeneratedGeometry and FlatShapes.
	 * Returns false when there is nothing editable, which is what stops the tool from starting.
	 */
	bool BuildGeneratedGeometry();

	/**
	 * The elements that no longer match their generated shape, keyed back to their bodies.
	 * Overrides whose element has disappeared upstream are dropped rather than carried over, and
	 * counted in OutNumPruned so the user is told rather than quietly losing them.
	 */
	TArray<FRigidAssetShapeOverride> GatherOverrides(int32& OutNumPruned) const;

	/** Whether anything in the edited aggregate differs from the generated one. */
	bool HasEdits() const;

	void RefreshSelectedShapeProperties();

	/**
	 * Stand up the tool's own view of the asset: the skeletal mesh for context, and a translucent
	 * solid per shape. The construction scene's components are hidden for the life of the tool, so
	 * without these the viewport would show nothing but wireframe.
	 */
	void BuildPreviewGeometry(USkeletalMesh* Mesh);

	/**
	 * Rebuild every shape's solid.
	 *
	 * Rebuilding only the dragged shapes would be cheaper, but the conversion numbers the shapes it
	 * is given rather than the ones in the aggregate, so a filtered pass writes the moved geometry
	 * over an unrelated shape's triangle set.
	 */
	void RefreshPreviewSolids();

	/** The aggregate the mechanic owns and mutates, in component space. */
	FKAggregateGeom& GetEditedGeometry() const;

	/** The one selected element, or INDEX_NONE when the selection is empty or multiple. */
	int32 GetSoleSelectedPrimitive() const;

	FDataflowEditBodyShapes* GetNode() const;
	UE::Dataflow::FContext* GetDataflowContext() const;

	TWeakObjectPtr<UDataflowContextObject> ContextObjectWeak;

	/** Scope the mechanic's preview geometry lives in. Comes from the tool builder state. */
	TWeakObjectPtr<UWorld> WorldWeak;

	UPROPERTY()
	TObjectPtr<UDataflowEditBodyShapesToolProperties> Properties;

	UPROPERTY()
	TObjectPtr<UDataflowCollisionPrimitivesMechanic> PrimitivesMechanic;

	/** Holds the tool's own mesh and solid shapes. Must be Disconnect()ed before it is collected. */
	UPROPERTY()
	TObjectPtr<UPreviewGeometry> PreviewGeometry;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> SolidShapeMaterial;

	TSharedPtr<FPhysicsDataCollection> PhysicsData;

	/** The flattened aggregate as the generators produced it, before any override. */
	FKAggregateGeom GeneratedGeometry;

	/**
	 * The incoming state, kept so overrides the tool could not flatten can still be checked against
	 * the bodies they name. Copy-on-write, so holding it is cheap.
	 */
	FPhysicsAssetDataflowState GeneratedState;

	/** Parallel to the mechanic's primitive IDs. */
	TArray<FFlatShape> FlatShapes;

	/**
	 * The node's overrides as the tool found them.
	 * Accept rebuilds the whole array, so anything this tool cannot represent - a skipped scaled
	 * bone, an element type it does not flatten - has to be carried across from here or it is lost.
	 */
	TArray<FRigidAssetShapeOverride> ExistingOverrides;

	/**
	 * Flattened shapes the user explicitly reset.
	 * Needed because "matches the generated shape" alone cannot tell a reset from an override that
	 * merely happens to agree with the generator right now; the latter must stay frozen.
	 */
	TSet<int32> ResetShapes;

	/** Whether anything has been moved or resized since the tool opened. Gates Accept. */
	bool bGeometryEdited = false;
};
