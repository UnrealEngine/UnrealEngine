// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IPreviewLODController.h"

#include "Visualizations/PVSkeletonVisualizerComponent.h"

#include "Widgets/AssetEditorViewport/SPCGEditorViewport.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Views/SListView.h"

#include "SPVEditorViewport.generated.h"

class IPVRenderSettings;
class UPCGPin;

DECLARE_DELEGATE_OneParam(FOnOutputPinSelected, UPCGPin*);

UENUM()
enum class EPVVisualizationMode : uint8
{
	Default							UMETA(DisplayName = "Default"),
	PointData						UMETA(DisplayName = "Point data"),
	Mesh							UMETA(DisplayName = "Mesh"),
	FoliageGrid						UMETA(DisplayName = "Foliage grid"),
	Bones							UMETA(DisplayName = "Bones"),
	PointDataLeafProxy				UMETA(DisplayName = "Point data + Leaf Proxy"),
	PointDataMesh					UMETA(DisplayName = "Point data + Mesh"),
	PointDataFoliageAttachment		UMETA(DisplayName = "Point data + Foliage attachments"),
	FoliageMesh						UMETA(DisplayName = "Foliage + Mesh"),
	FoliageAttachmentMesh			UMETA(DisplayName = "Foliage attachments + Mesh"),
	BonesMesh						UMETA(DisplayName = "Bones + Mesh"),
	GraftsGrid						UMETA(DisplayName = "Grafts grid"),
	MeshImportedOnly				UMETA(DisplayName = "Mesh - Imported only"),
	MeshGeneratedOnly				UMETA(DisplayName = "Mesh - Generated only"),
	MeshBlendOnly					UMETA(DisplayName = "Mesh - Blend only"),
	MeshPartsDebugColor			UMETA(DisplayName = "Mesh - Parts Debug Color"),
	BoundingBoxOnly					UMETA(Hidden, DisplayName = "Bounding Box Only")
};

struct FLegendData
{
	FLinearColor Color;
	FText Text;
};

class UMeshComponent;

class UPVBaseSettings;
class UPVEditorSettings;
class UPVScaleVisualizationComponent;
struct FToolMenuEntry;
enum class EPVRenderType : uint16;

UCLASS(MinimalAPI)
class UPVMannequinWidgetContext : public UObject
{
	GENERATED_BODY()

public:
	TSharedPtr<SWidget> MannequinOffsetWidget = nullptr;
};

UCLASS(MinimalAPI)
class UPVFoliageComponentsContext : public UObject
{
	GENERATED_BODY()

public:
	TSharedPtr<TArray<TObjectPtr<UMeshComponent>>> FoliageComponents = nullptr;
	TSharedPtr<TMap<FString, bool>> FoliageVisibility = nullptr;
};

class SPVEditorViewport : public SPCGEditorViewport, public IPreviewLODController
{
public:
	SLATE_BEGIN_ARGS(SPVEditorViewport)
			: _ModeTools(nullptr)
	{}
		SLATE_ARGUMENT(FEditorModeTools*, ModeTools)
	SLATE_END_ARGS()

	SPVEditorViewport();

	void Construct(const FArguments& InArgs);
	FToolMenuEntry CreateSettingsToolbarMenu();
	FToolMenuEntry CreatePreviewLODToolbarMenu();
	FToolMenuEntry CreateVisualizationModeToolbarMenu();
	FToolMenuEntry CreateOutputPinToolbarMenu();
	void CreatePointDataSettingsMenu(UToolMenu* InPointDataSubMenu);

	//~ Begin IPreviewLODController interface
	virtual int32 GetCurrentLOD() const override;
	virtual bool IsLODSelected(int32 InLODIndex) const override;
	virtual int32 GetLODCount() const override;
	virtual void SetLODLevel(int32 InLODIndex) override;
	
	virtual int32 GetAutoLODStartingIndex() const override { return 0; }
	//~ End IPreviewLODController interface

	/**
	 * Sets how many LODs the inspected data has, and clamps the selection into that range.
	 * @param InLODCount Number of LODs. Zero hides the selector and leaves the selection alone.
	 */
	void SetAvailableLODs(int32 InLODCount);

	/**
	 * Resolves the selection against a LOD count.
	 * @param InLODCount Number of LODs to resolve against.
	 * @return The selection clamped into [0, InLODCount), or INDEX_NONE when InLODCount is zero or less.
	 */
	int32 ResolveSelectedLODIndex(int32 InLODCount) const;
	
	FSimpleDelegate OnRequestSceneRefresh;

	void OnNodeInspectionChanged(IPVRenderSettings* InSettings);
	void ClearNodeInspection();

	/** Populates the "Output Pin" toolbar selector. InDefaultPin is preselected when no override is active. */
	void SetSelectablePins(const TArray<TObjectPtr<UPCGPin>>& InPins, UPCGPin* InDefaultPin);

	/** Broadcast when the user picks a different pin from the "Output Pin" toolbar selector. */
	FOnOutputPinSelected OnOutputPinSelected;

	void SetOverlayText(const FText& CurrentlyLockedNodeName = FText::GetEmpty());
	void PopulateStatsOverlayText(const TArrayView<FText> TextItems);
	void PopulateLegendOverlayText(const TArrayView<TPair<FColor, FText>> LegendItems);

	void AddInstancedFoliageComponent(TObjectPtr<UMeshComponent> Component);
	void SetSkeletonVisualizerComponent(TObjectPtr<UPVSkeletonVisualizerComponent> InSkeletonVisualizerComponent);

	TSharedRef<FAdvancedPreviewScene> GetAdvancedPreviewSceneRef() const
	{
		return AdvancedPreviewScene.ToSharedRef();
	}
	
	TOptional<ELevelViewportType> OverriddenViewportType;

protected:
	//~ Begin SEditorViewport Interface
	virtual TSharedPtr<SWidget> BuildViewportToolbar() override;
	virtual void BindCommands() override;
	//~ End SEditorViewport Interface

	virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
	virtual void PopulateViewportOverlays(TSharedRef<SOverlay> Overlay) override;


private:
	void InitVisualizationScene();
	void ResetVisualizationScene();

	TSharedRef<SWidget> CreateMannequinOffsetWidget() const;

	void ToggleShowMannequin();
	bool IsShowMannequinChecked() const;
	void SetMannequinState(bool InEnable);

	void ToggleShowScaleVis();
	bool IsShowScaleVisChecked() const;
	void SetScaleVisState(bool InEnable);

	void ToggleShowStats();
	bool IsShowStatsChecked() const;
	
	void ToggleAutofocusViewport();
	bool IsAutoFocusViewportChecked() const;

	float GetMannequinOffset() const;
	void SetMannequinOffset(float NewValue, bool bSaveConfig = false) const;

	UPVMannequinWidgetContext* CreateMannequinWidgetContext();
	UPVFoliageComponentsContext* CreateFoliageComponentsContext();

	TArray<EPVRenderType> SupportedRenderTypes;
	EPVVisualizationMode CurrentVisualizationMode = EPVVisualizationMode::Default;
	IPVRenderSettings* InspectedNodeSettings = nullptr;

	TArray<TWeakObjectPtr<UPCGPin>> SelectablePins;
	TWeakObjectPtr<UPCGPin> CurrentOutputPin;
	
	int32 SelectedLODIndex = 0;
	int32 AvailableLODCount = 0;

	void OnVisualizationModeChanged(EPVVisualizationMode InMode);
	void OnOutputPinChanged(TWeakObjectPtr<UPCGPin> InPin);

	bool bFocusOnNextUpdate = true;
	
protected:
	virtual void OnSetupScene() override;
	virtual void OnResetScene() override;

private:
	TObjectPtr<UStaticMeshComponent> MannequinComponent = nullptr;
	TObjectPtr<UPVScaleVisualizationComponent> ScaleVisualizationComponent = nullptr;
	TObjectPtr<UPVSkeletonVisualizerComponent> SkeletonVisualizerComponent = nullptr;

	TSharedPtr<SWidget> MannequinOffsetWidget;
	TStrongObjectPtr<UPVMannequinWidgetContext> MannequinWidgetContext;
	TStrongObjectPtr<UPVFoliageComponentsContext> FoliageComponentsContext;

	TSharedPtr<TArray<TObjectPtr<UMeshComponent>>> FoliageComponents;
	TSharedPtr<TMap<FString, bool>> FoliageVisibility;

	bool bIsPreviewingLockedNode = false;
	TSharedPtr<SRichTextBlock> OverlayText;
	TSharedPtr<SRichTextBlock> StatsOverlayText;
	TArray<TSharedPtr<FText>> LegendData;
	ESkeletonVisualizationModes DebugVisualizationMode = ESkeletonVisualizationModes::None;

	TSharedPtr<FSlateBrush> PreviewNodeBackgroundBrush;
	TSharedPtr<SListView<TSharedPtr<FText>>> LegendListView;
};
