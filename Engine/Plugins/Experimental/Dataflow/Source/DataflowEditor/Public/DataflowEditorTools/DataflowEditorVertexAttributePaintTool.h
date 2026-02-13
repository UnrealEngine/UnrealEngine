// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/Platform.h"
#include "UObject/NoExportTypes.h"
#include "BaseTools/BaseBrushTool.h"
#include "BaseTools/MeshSurfacePointMeshEditingTool.h"
#include "Components/DynamicMeshComponent.h"
#include "PropertySets/WeightMapSetProperties.h"

#include "Sculpting/MeshSculptToolBase.h"
#include "Sculpting/MeshBrushOpBase.h"

#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/DynamicMeshOctree3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshChangeTracker.h"
#include "DynamicMesh/MeshNormals.h"
#include "TransformTypes.h"
#include "ToolDataVisualizer.h"
#include "GroupTopology.h"
#include "MeshVertexPaintTool.h"
#include "DataflowEditorTools/DataflowEditorToolBuilder.h"
#include "Curves/LinearColorRamp.h"
#include "DataflowEditorTools/DataflowEditorToolEnums.h"
#include "ToolMeshSelector.h"

#include "Framework/Commands/InputChord.h"

#include "DataflowEditorVertexAttributePaintTool.generated.h"


#define UE_API DATAFLOWEDITOR_API

class IToolsContextTransactionsAPI;
class UMeshElementsVisualizer;
class UDataflowWeightMapSmoothBrushOpProps;
class UDataflowVertexAttributePaintBrushOpProps;
class UDataflowContextObject;
struct FDataflowVertexAttributeEditableNode;
struct FDataflowVertexAttributeProviderNode;
class UDataflowEditorMode;

namespace UE::DataflowEditorVertexAttributePaintTool::Private
{
	class FMeshChange;
}

namespace UE::DataflowEditorVertexAttributePaintTool::CVars
{
	extern bool DataflowEditorUseNewWeightMapTool;
}

namespace UE::Dataflow::Editor
{
	class FVertexAttributePaintToolDetailCustomization;
}

DECLARE_STATS_GROUP(TEXT("Dataflow_VertexAttributePaintTool"), STATGROUP_VertexAttributePaintTool, STATCAT_Advanced);
DECLARE_CYCLE_STAT(TEXT("Dataflow_VertexAttributePaintTool_UpdateROI"), VertexAttributePaintTool_UpdateROI, STATGROUP_VertexAttributePaintTool);
DECLARE_CYCLE_STAT(TEXT("Dataflow_VertexAttributePaintTool_ApplyStamp"), VertexAttributePaintTool_ApplyStamp, STATGROUP_VertexAttributePaintTool);
DECLARE_CYCLE_STAT(TEXT("Dataflow_VertexAttributePaintTool_Tick"), VertexAttributePaintTool_Tick, STATGROUP_VertexAttributePaintTool);
DECLARE_CYCLE_STAT(TEXT("Dataflow_VertexAttributePaintTool_Tick_ApplyStampBlock"), VertexAttributePaintTool_Tick_ApplyStampBlock, STATGROUP_VertexAttributePaintTool);
DECLARE_CYCLE_STAT(TEXT("Dataflow_VertexAttributePaintTool_Tick_UpdateMeshBlock"), VertexAttributePaintTool_Tick_UpdateMeshBlock, STATGROUP_VertexAttributePaintTool);

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Tool Builder
 */
UCLASS(MinimalAPI)
class UDataflowEditorVertexAttributePaintToolBuilder : public UMeshSurfacePointMeshEditingToolBuilder, public IDataflowEditorToolBuilder
{
	GENERATED_BODY()
public:
	void SetFallbackToolBuilder(UMeshSurfacePointMeshEditingToolBuilder* InFallbackToolBuilder) { FallbackToolBuilder = InFallbackToolBuilder; }
	void SetEditorMode(UDataflowEditorMode* InMode) { Mode = InMode; }

private:
	UE_API virtual void GetSupportedConstructionViewModes(const UDataflowContextObject& ContextObject, TArray<const UE::Dataflow::IDataflowConstructionViewMode*>& Modes) const override;
	UE_API virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	UE_API virtual UMeshSurfacePointTool* CreateNewTool(const FToolBuilderState& SceneState) const override;
	virtual bool CanSetConstructionViewWireframeActive() const { return false; }
	UDataflowEditorMode* Mode = nullptr;

	UPROPERTY()
	TObjectPtr<UMeshSurfacePointMeshEditingToolBuilder> FallbackToolBuilder = nullptr;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

USTRUCT()
struct FDataflowEditorVertexAttributePaintToolBrushProperties
{
	GENERATED_BODY()

	UPROPERTY()
	EDataflowEditorToolEditOperation BrushMode = EDataflowEditorToolEditOperation::Replace;

	/** Value to paint on the mesh (dependent on the BrushMode) */
	UPROPERTY()
	float AttributeValue = 1.0;

	/** Area Mode specifies the shape of the brush and which triangles will be included relative to the cursor */
	UPROPERTY(EditAnywhere, Category = Filters, meta = (DisplayName = "Brush Area Mode"))
	EMeshVertexPaintBrushAreaType BrushAreaMode = EMeshVertexPaintBrushAreaType::Connected;

	/** The Region affected by the current operation will be bounded by edge angles larger than this threshold */
	UPROPERTY(EditAnywhere, Category = Filters, meta = (UIMin = "0.0", ClampMin = "0.0", UIMax = "180.0", ClampMax = "180.0"))
	float AngleThreshold = 180.0f;

	/** The Region affected by the current operation will be bounded by UV borders/seams */
	UPROPERTY(EditAnywhere, Category = Filters)
	bool bUVSeams = false;

	/** The Region affected by the current operation will be bounded by Hard Normal edges/seams */
	UPROPERTY(EditAnywhere, Category = Filters)
	bool bNormalSeams = false;

	/** Control which triangles can be affected by the current operation based on visibility. Applied after all other filters. */
	UPROPERTY(EditAnywhere, Category = Filters)
	EDataflowEditorToolVisibilityType VisibilityFilter = EDataflowEditorToolVisibilityType::None;

	/** The weight value at the brush indicator */
	UPROPERTY(VisibleAnywhere, Transient, Category = Query, meta = (NoResetToDefault))
	double ValueAtBrush = 0;

	/** method used for querying the value at brush */
	UPROPERTY(EditAnywhere, Category = Filters)
	EDataflowEditorToolValueQueryType ValueQueryType = EDataflowEditorToolValueQueryType::NearestVertexFast;
};

USTRUCT()
struct FDataflowEditorVertexAttributePaintToolBrushConfig
{
	GENERATED_BODY()

public:
	/** Adaptive size of brush - Relative to the model size */
	UPROPERTY(Config)
	float BrushSize = 0.25f;

	/** Value to paint on the mesh (dependent on the BrushMode) */
	UPROPERTY(Config)
	float Value = 1.0;

	UPROPERTY(Config)
	float Falloff = 0.0;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

USTRUCT()
struct FDataflowEditorVertexAttributePaintToolGradientProperties
{
	GENERATED_BODY()

	// Mesh selection mode (vertex, edge face)
	/** The Gradient upper limit value */
	UPROPERTY(EditAnywhere, Category = Gradient, meta = (UIMin = 0, ClampMin = 0, UIMax = 1, ClampMax = 1))
	double GradientHighValue = 1.0;

	/** The Gradient lower limit value */
	UPROPERTY(EditAnywhere, Category = Gradient, meta = (UIMin = 0, ClampMin = 0, UIMax = 1, ClampMax = 1))
	double GradientLowValue = 0.0;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

USTRUCT()
struct FDataflowEditorVertexAttributePaintToolSelectionProperties
{
	GENERATED_BODY()

	// Mesh selection mode (vertex, edge face)
	UPROPERTY()
	EComponentSelectionMode ComponentSelectionMode = EComponentSelectionMode::Vertices;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

USTRUCT()
struct FDataflowEditorVertexAttributePaintToolDisplayProperties
{
	GENERATED_BODY()

	// Vertex color display mode (Greyscale, Ramp, ... )
	UPROPERTY()
	EDataflowEditorToolColorMode ColorMode = EDataflowEditorToolColorMode::Greyscale;

	// Color ramp to use when the color mode is set to "Ramp"
	UPROPERTY()
	FLinearColorRamp ColorRamp;

	UPROPERTY()
	TArray<FLinearColorRamp> ColorRampPresets;

	// Used by UI customization 
	FLinearColorRamp GreyScaleColorRamp;
	FLinearColorRamp WhiteColorRamp;

	UPROPERTY()
	bool bShowValues = false;

	UPROPERTY()
	bool bShowValuesOnlySelected = false;

	UPROPERTY()
	float MinValue = 0;

	UPROPERTY()
	float MaxValue = 100;

	/** Should mesh boundary edges be shown */
	UPROPERTY()
	bool bShowBorders = true;

	/** Should mesh uv seam edges be shown */
	UPROPERTY()
	bool bShowUVSeams = true;

	/** Should mesh normal seam edges be shown */
	UPROPERTY()
	bool bShowNormalSeams = false;

	/** Should mesh tangent seam edges be shown */
	UPROPERTY()
	bool bShowTangentSeams = true;

	/** Should mesh color seam edges be shown */
	UPROPERTY()
	bool bShowColorSeams = true;

	/** Multiplier on edge thicknesses */
	UPROPERTY()
	float ThicknessScale = 0.5f;

	/** Color of mesh wireframe */
	UPROPERTY()
	FColor WireframeColor = FColor(128, 128, 128);

	/** Color of mesh boundary edges */
	UPROPERTY()
	FColor BoundaryEdgeColor = FColor(164, 73, 164);

	/** Color of mesh UV seam edges */
	UPROPERTY()
	FColor UVSeamColor = FColor(240, 160, 15);

	/** Color of mesh normal seam edges */
	UPROPERTY()
	FColor NormalSeamColor = FColor(128, 128, 240);

	/** Color of mesh tangent seam edges */
	UPROPERTY()
	FColor TangentSeamColor = FColor(64, 240, 240);

	/** Color of mesh color seam edges */
	UPROPERTY()
	FColor ColorSeamColor = FColor(46, 204, 113);

	/** Depth bias used to slightly shift depth of lines */
	UPROPERTY()
	float DepthBias = 0.2;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

USTRUCT()
struct FDataflowEditorVertexAttributePaintToolMirrorProperties
{
	GENERATED_BODY()

	/* if true, the mirror planes will be centered on the bounds of the object */
	UPROPERTY()
	bool bObjectSpace = true;

	/* if true, the mirror planes will be hidden when actively painting */
	UPROPERTY()
	bool bHideOnBrushStroke = false;

	UPROPERTY()
	TEnumAsByte<EAxis::Type> MirrorAxis = EAxis::X;

	UPROPERTY()
	EDataflowEditorToolMirrorDirection MirrorDirection = EDataflowEditorToolMirrorDirection::PositiveToNegative;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

UCLASS(MinimalAPI, config = EditorSettings)
class UDataflowEditorVertexAttributePaintToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

	UE_API UDataflowEditorVertexAttributePaintToolProperties();

public:

	// Edit mode (brush,mesh...)
	UPROPERTY()
	EDataflowEditorToolEditMode EditingMode = EDataflowEditorToolEditMode::Brush;
	
	UPROPERTY(config)
	FDataflowEditorVertexAttributePaintToolBrushProperties BrushProperties;

	UPROPERTY()
	FDataflowEditorVertexAttributePaintToolGradientProperties GradientProperties;

	UPROPERTY()
	FDataflowEditorVertexAttributePaintToolSelectionProperties SelectionProperties;

	UPROPERTY(config)
	FDataflowEditorVertexAttributePaintToolDisplayProperties DisplayProperties;

	UPROPERTY(config)
	FDataflowEditorVertexAttributePaintToolMirrorProperties MirrorProperties;

	const FDataflowEditorVertexAttributePaintToolBrushConfig& GetBrushConfig(EDataflowEditorToolEditOperation BrushMode) const;
	void SetBrushConfig(EDataflowEditorToolEditOperation BrushMode, const FDataflowEditorVertexAttributePaintToolBrushConfig& BrushConfig);

	UPROPERTY(config)
	FDataflowEditorVertexAttributePaintToolBrushConfig BrushConfigAdd;

	UPROPERTY(config)
	FDataflowEditorVertexAttributePaintToolBrushConfig BrushConfigReplace;

	UPROPERTY(config)
	FDataflowEditorVertexAttributePaintToolBrushConfig BrushConfigMultiply;

	UPROPERTY(config)
	FDataflowEditorVertexAttributePaintToolBrushConfig BrushConfigRelax;

	void ResetColorRamp();

private:
	void CreateDefaultColorRamp();

};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

struct FDataflowEditorVertexAttributePaintToolData
{
public:
	void Setup(FDynamicMesh3& InMesh, FDataflowVertexAttributeEditableNode* InNodeToUpdate, TObjectPtr<UDataflowContextObject> InDataflowEditorContextObject);
	void Shutdown();

	void BeginChange(UDynamicMeshComponent* Component);
	TUniquePtr<UE::DataflowEditorVertexAttributePaintTool::Private::FMeshChange> EndChange(UDynamicMeshComponent* Component);
	void CancelChange();

	bool IsValid() const { return (ActiveWeightMap != nullptr); }

	float GetValue(int32 VertexIdx) const;
	float GetAverageValue(const TArray<int32>& Vertices) const;

	// lambda signature : float GetValue(UE::Geometry::FDynamicMeshWeightAttribute& AttributeMap, int32 AttributeIndex)
	template <typename TLambda>
	void SetValue(int32 VertexIdx, TLambda Lambda)
	{
		if (ActiveWeightMap)
		{
			if (bHaveDynamicMeshToWeightConversion)
			{
				for (const int32 Idx : WeightToDynamicMesh[DynamicMeshToWeight[VertexIdx]])
				{
					if (ActiveWeightEditChangeTracker)
					{
						ActiveWeightEditChangeTracker->SaveVertexOneRingTriangles(Idx, true);
					}
					const float Value = Lambda(*ActiveWeightMap, Idx);
					ActiveWeightMap->SetValue(Idx, &Value);
				}
			}
			else
			{
				if (ActiveWeightEditChangeTracker)
				{
					ActiveWeightEditChangeTracker->SaveVertexOneRingTriangles(VertexIdx, true);
				}
				const float Value = Lambda(*ActiveWeightMap, VertexIdx);
				ActiveWeightMap->SetValue(VertexIdx, &Value);
			}
		}
	}

	void UpdateNode(TObjectPtr<UDataflowContextObject> InDataflowEditorContextObject, IToolsContextTransactionsAPI* TransactionAPI);

	bool HaveDynamicMeshToWeightConversion() const { return bHaveDynamicMeshToWeightConversion; }
	const TArray<int32>& GetDynamicMeshToWeight() const { return  DynamicMeshToWeight; }
	const TArray<TArray<int32>>& GetWeightToDynamicMesh() const { return WeightToDynamicMesh; }

private:
	// DynamicMesh might be unwelded mesh, but weights are on the welded mesh.
	bool bHaveDynamicMeshToWeightConversion = false;
	TArray<int32> DynamicMeshToWeight;
	TArray<TArray<int32>> WeightToDynamicMesh;

	// Corresponding node to read from and write back to
	FDataflowVertexAttributeEditableNode* NodeToUpdate = nullptr;

	UE::Geometry::FDynamicMeshWeightAttribute* ActiveWeightMap = nullptr;

	TUniquePtr<UE::Geometry::FDynamicMeshChangeTracker> ActiveWeightEditChangeTracker;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Dataflow Editor tool to paint a vertex attribute as vertex colors
 */
UCLASS(MinimalAPI)
class UDataflowEditorVertexAttributePaintTool : public UMeshSculptToolBase
{
	GENERATED_BODY()

public:
	UE_API virtual void RegisterActions(FInteractiveToolActionSet& ActionSet) override;

	UE_API virtual void Setup() override;
	UE_API virtual void Shutdown(EToolShutdownType ShutdownType) override;
	UE_API virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI) override;
	UE_API virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	UE_API virtual void UpdateMaterialMode(EMeshEditingMaterialModes MaterialMode) override;
	UE_API virtual void OnTick(float DeltaTime) override;

	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	UE_API virtual bool CanAccept() const override;

	UE_API virtual FInputRayHit BeginHoverSequenceHitTest(const FInputDeviceRay& Ray)  override;
	UE_API virtual bool OnUpdateHover(const FInputDeviceRay& DevicePos) override;

	UE_API virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;

	UE_API virtual FBox GetWorldSpaceFocusBox() override;

	UE_API void SetEditingMode(EDataflowEditorToolEditMode Editmode);

	UE_API void SetBrushMode(EDataflowEditorToolEditOperation BrushMode);
	UE_API bool IsInBrushMode() const;

	UE_API void SetBrushAreaMode(EMeshVertexPaintBrushAreaType BrushAreaMode);
	UE_API bool IsVolumetricBrush() const;

	UE_API virtual void CommitResult(UBaseDynamicMeshComponent* Component, bool bModifiedTopology) override;

	UE_API void SetDataflowEditorContextObject(TObjectPtr<UDataflowContextObject> InDataflowEditorContextObject);
	void SetEditorMode(UDataflowEditorMode* InMode) { Mode = InMode; }

	virtual void SetupBrushEditBehaviorSetup(ULocalTwoAxisPropertyEditInputBehavior& OutBehavior) override;

	//~ UObject interface

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

public:
	/** properties of the tool */
	UPROPERTY()
	TObjectPtr<UDataflowEditorVertexAttributePaintToolProperties> ToolProperties;

	UPROPERTY()
	TObjectPtr<UDataflowVertexAttributePaintBrushOpProps> PaintBrushOpProperties;

	UPROPERTY()
	TObjectPtr<UDataflowWeightMapSmoothBrushOpProps> SmoothBrushOpProperties;

	UE_API bool HaveVisibilityFilter() const;
	UE_API void ApplyVisibilityFilter(const TArray<int32>& Vertices, TArray<int32>& VisibleVertices);
	UE_API void ApplyVisibilityFilter(TSet<int32>& Triangles, TArray<int32>& ROIBuffer, TArray<int32>& OutputBuffer);

	using UMeshSculptToolBase::GetCurrentBrushRadius;
	UE_API float GetBrushAdaptiveSize() const;
	UE_API float GetBrushMinRadius() const;
	UE_API float GetBrushMaxRadius() const;
	UE_API void SetBrushRadius(float NewRadius);
	UE_API void SetBrushAdaptiveSize(float AdaptiveSize);

	UE_API float GetBrushFalloff() const;
	UE_API void SetBrushFalloff(float NewFalloff);

	UE_API void SetColorMode(EDataflowEditorToolColorMode NewColorMode);

	UE_API bool HasSelection() const;
	UE_API void GrowSelection() const;
	UE_API void ShrinkSelection() const;
	UE_API void InvertSelection() const;
	UE_API void FloodSelection() const;
	UE_API void SelectBorder() const;
	UE_API void SetComponentSelectionMode(EComponentSelectionMode NewMode);

	UE_API void CopyAverageFromSelectionToClipboard();
	UE_API void PasteValueToSelectionFromClipboard();
	UE_API void PruneSelection(float Threshold);

	// selection operations
	UE_API void ApplyValueToSelection(EDataflowEditorToolEditOperation Operation, float InValue, bool bWithTransaction = true);
	UE_API void MirrorValues();

	UE_API const TArray<int32>& GetSelectedVertices() const;

	UE_API void SetFocusInViewport() const;

public:
	static FInputChord GreyscaleDisplayInputChord;
	static FInputChord ColorMapDisplayInputChord;
	static FInputChord MaterialColorDisplayInputChord;

	static FInputChord VerticesSelectionModeInputChord;
	static FInputChord EdgesSelectionModeInputChord;
	static FInputChord FacesSelectionModeInputChord;

	static FInputChord GrowSelectionInputChord;
	static FInputChord ShrinkSelectionInputChord;
	static FInputChord FloodSelectionInputChord;

	static FInputChord InvertMirrorDirectionInputChord;
	static FInputChord MirrorValuesInputChord;

	static FInputChord CopyAverageValueInputChord;
	static FInputChord PasteAverageValueInputChord;

	static FInputChord ToggleValuePickerInputChord;

protected:
	// UMeshSculptToolBase API
	virtual UBaseDynamicMeshComponent* GetSculptMeshComponent() override;
	virtual FDynamicMesh3* GetBaseMesh()  override { check(false); return nullptr; }
	virtual const FDynamicMesh3* GetBaseMesh() const  override { check(false); return nullptr; }

	UE_API virtual int32 FindHitSculptMeshTriangleConst(const FRay3d& LocalRay) const override;
	UE_API virtual int32 FindHitTargetMeshTriangleConst(const FRay3d& LocalRay) const override;
	UE_API virtual void UpdateHitSculptMeshTriangle(int32 TriangleID, const FRay3d& LocalRay) override;

	UE_API virtual void OnBeginStroke(const FRay& WorldRay) override;
	UE_API virtual void OnEndStroke() override;
	UE_API virtual void OnCancelStroke() override;

	UE_API void OnColorRampChanged(TArray<FRichCurve*> Curves);

	void SaveBrushConfig(EDataflowEditorToolEditOperation BrushMode);
	void LoadBrushConfig(EDataflowEditorToolEditOperation BrushMode);

	virtual bool SharesBrushPropertiesChanges() const override { return false; }
	virtual void InitializeIndicator() override;
	// end UMeshSculptToolBase API


	void EnableValuePicker(bool bEnable);
	bool IsValuePickerEnabled() const;

	void EnableBrushMirroring(bool bEnable);
	bool IsBrushMirroringEnabled() const;

	void SetMirrorPlaneWidgetVisible(bool bVisible);
	bool IsMirrorPlaneWidgetVisible();

	bool IsBrushMirroringInObjectSpace() const;

	void SetMirrorAxis(EAxis::Type InAxis);
	EAxis::Type GetMirrorAxis() const;

	void InitializeMirrorIndicator();
	void UpdateMirrorIndicator();
	void UpdateMirrorPlaneMesh();
	UE::Geometry::FFrame3d ComputeMirroredFrame(const UE::Geometry::FFrame3d& InLocalSpaceFrame) const;
	void OnMirrorCommand();

	void SetMeshSelectionTool(EMeshSelectorTool SelectorTool);
	EMeshSelectorTool GetMeshSelectionTool() const;

protected:

	// 
	// Gradient Support
	//
	FToolDataVisualizer GradientSelectionRenderer;

	UE::Geometry::FGroupTopologySelection LowValueGradientVertexSelection;
	UE::Geometry::FGroupTopologySelection HighValueGradientVertexSelection;

	UE_API void ComputeGradient();
	UE_API void OnSelectionModified();

	//
	// Internals
	//

protected:

	UPROPERTY()
	TObjectPtr<UMeshElementsVisualizer> MeshElementsDisplay = nullptr;

	UPROPERTY()
	TObjectPtr<UDataflowContextObject> DataflowEditorContextObject = nullptr;

	UPROPERTY()
	TObjectPtr<UPreviewMesh> PreviewMesh = nullptr;
	FMeshDescription PreviewMeshDescription;
	UE::Geometry::FAxisAlignedBox3d MeshLocalBounds;

	UPROPERTY()
	TObjectPtr<UToolMeshSelector> MeshSelector = nullptr;

	UPROPERTY()
	TObjectPtr<UBrushStampIndicator> MirrorBrushIndicator = nullptr;

	UPROPERTY()
	TObjectPtr<UPreviewMesh> MirrorBrushIndicatorMesh = nullptr;

	UPROPERTY()
	TObjectPtr<UPreviewMesh> MirrorPlaneMesh = nullptr;

	FSculptBrushStamp MirrorCurrentStamp;
	int32 MirrorBrushTriangleID = INDEX_NONE;

	// realtime visualization
	UE_API void OnDynamicMeshComponentChanged(UDynamicMeshComponent* Component, const FMeshVertexChange* Change, bool bRevert);
	FDelegateHandle OnDynamicMeshComponentChangedHandle;

	UE_API float GetCurrentWeightValueUnderBrush() const;
	FVector3d CurrentBaryCentricCoords;
	UE_API int32 GetBrushNearestVertex() const;
	UE_API int32 GetBrushNearestVertexAccurate() const;
	UE_API float GetAverageWeightValueFromSelection() const;

	TSet<int32> AccumulatedTriangleROI;
	bool bUndoUpdatePending = false;
	TArray<int> NormalsBuffer;
	UE_API void WaitForPendingUndoRedoUpdate();

	TArray<int> TempROIBuffer;
	TArray<int> VertexROI;
	TArray<bool> VisibilityFilterBuffer;
	TSet<int> VertexSetBuffer;
	TSet<int> TriangleROI;
	UE_API void UpdateROI(const FSculptBrushStamp& CurrentStamp, int32 BrushTriangleID);

	UE_API bool UpdateStampPosition(const FRay& WorldRay);
	UE_API bool ApplyStamp(const FSculptBrushStamp& InStamp);

	UE::Geometry::FDynamicMeshOctree3 Octree;

	UE_API void UpdateBrushType(EDataflowEditorToolEditOperation EditOperation);
	UE_API bool UpdateBrushPosition(const FRay& WorldRay);

	bool bPendingPickWeight = false;
	bool bBrushIsHoverMesh = false;
	bool bBrushMirroringEnabled = false;
	bool bMirrorPlaneWidgetVisible = true;
	bool bIsMirrorHiddenBecauseOfBrushStroke = false;

	TArray<int32> ROITriangleBuffer;
	TArray<double> ROIWeightValueBuffer;
	UE_API bool SyncMeshWithWeightBuffer(FDynamicMesh3* Mesh);
	UE_API bool SyncWeightBufferWithMesh(const FDynamicMesh3* Mesh);
	UE_API void SetVerticesToWeightMap(const TSet<int32>& Vertices, double WeightValue);

	friend class UE::Dataflow::Editor::FVertexAttributePaintToolDetailCustomization;
	UE_API void BeginChange();
	UE_API void EndChange();
	UE_API void CancelChange();

	TArray<FVector3d> TriNormals;
	TArray<int32> UVSeamEdges;
	TArray<int32> NormalSeamEdges;
	UE_API void PrecomputeFilterData();

	FDataflowEditorVertexAttributePaintToolData VertexData;

protected:
	virtual bool ShowWorkPlane() const override { return false; }

	friend class UDataflowEditorVertexAttributePaintToolBuilder;

	bool bAnyChangeMade = false;

	/** update the vertex color of the mesh from the attribute */
	UE_API void UpdateVertexColorOverlay(const TSet<int>* TrianglesToUpdate = nullptr);

	UDataflowEditorMode* Mode = nullptr;

	static constexpr int32 PaintBrushId = 0;
	static constexpr int32 SmoothBrushId = 1;

private:
	// this structure holds information for mirroring 
	struct FMirrorData
	{
	public:
		// lazily updates the mirror data tables for the current skeleton/mesh/mirror plane
		void EnsureMirrorDataIsUpdated(const FDynamicMesh3& Mesh, EAxis::Type InMirrorAxis, EDataflowEditorToolMirrorDirection InMirrorDirection, bool bInObjectSpace);

		void FindMirroredIndices(const FDynamicMesh3& Mesh, const TArray<int32>& SelectedVertices, TArray<int32>& OutVerticesToUpdate);

	private:
		// return true if the point lies on the TARGET side of the mirror plane
		bool IsPointOnTargetMirrorSide(const FVector& InPoint) const;

		EAxis::Type Axis = EAxis::X;
		EDataflowEditorToolMirrorDirection Direction = EDataflowEditorToolMirrorDirection::PositiveToNegative;
		bool bObjectSpace = true;
		FVector PlaneOffsets = FVector{ 0, 0, 0 };
		TMap<int32, int32> VertexMap; // <Target, Source>
	};
	FMirrorData MirrorData;
};




#undef UE_API

