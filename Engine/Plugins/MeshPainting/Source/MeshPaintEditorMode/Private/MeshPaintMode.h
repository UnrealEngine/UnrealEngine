// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tools/UEdMode.h"
#include "Tools/LegacyEdModeInterfaces.h"
#include "MeshPaintMode.generated.h"

class UMeshPaintModeSettings;
class UMeshPaintSelectionContext;
namespace UE::MeshPaintingToolset { class FMeshPaintSelection; }
struct FMeshPaintViewportVisualization;
class IMeshPaintComponentAdapter;
class UMeshComponent;
class UMeshToolManager;

/**
 * Mesh paint Mode.  Extends editor viewports with the ability to paint data on meshes
 */
UCLASS()
class UMeshPaintMode : public UEdMode, public ILegacyEdModeViewportInterface
{
public:
	GENERATED_BODY()

	UMeshPaintMode();

	virtual void Enter() override;
	virtual void Exit() override;
	virtual void CreateToolkit() override;
	virtual void Tick(FEditorViewportClient* ViewportClient, float DeltaTime) override;
	virtual TMap<FName, TArray<TSharedPtr<FUICommandInfo>>> GetModeCommands() const override;
	virtual bool AllowsViewportDragTool() const override { return true; }

	static UMeshPaintMode* GetMeshPaintMode();

	/** The components the paint tools paint, their adapters and forced LODs. Null while the mode is not open. */
	UE::MeshPaintingToolset::FMeshPaintSelection* GetSelection() const;
	/** The palette to open for a saved palette name, the vertex color palette for an unknown name. */
	static FName GetValidPaletteName(const FName InName);
	/** What the viewport shows on a palette while its tool is not running, for example while the selection can't be painted. */
	static void GetPaletteViewportVisualization(const FName InPaletteName, FMeshPaintViewportVisualization& OutVisualization);
	/** The palette shown, None before the toolkit exists. */
	FName GetCurrentPaletteName() const;

	static FName MeshPaintMode_VertexColor;
	static FName MeshPaintMode_VertexWeights;
	static FName MeshPaintMode_TextureColor;
	static FName MeshPaintMode_TextureAsset;
	static FName MeshPaintMode_WorldChannel;
	static FString VertexColorPaintToolName;
	static FString VertexWeightPaintToolName;
	static FString TextureColorPaintToolName;
	static FString TextureAssetPaintToolName;
	static FString WorldChannelPaintToolName;

	/** Returns the instance of ComponentClass found in the current Editor selection */
	template<typename ComponentClass>
	TArray<ComponentClass*> GetSelectedComponents() const;

	/** Returns data size of per-instance vertex color data for the currently selected components. */
	uint32 GetVertexDataSizeInBytes() const { return CachedVertexDataSize; }
	/** Returns resource size of mesh paint textures for the currently selected components. */
	uint32 GetMeshPaintTextureResourceSizeInBytes() const { return CachedMeshPaintTextureResourceSize; }
	/** Returns how many loaded components share the currently selected component's mesh paint texture asset. Zero if it has none. */
	int32 GetMeshPaintTextureAssetUsageCount() const { return CachedMeshPaintTextureAssetUsageCount; }

	/** Returns true and fills the message if there is the current selection is not in an expectd state for the current painting mode. */
	bool GetSelectionWarning(FText& OutMessage) const;

protected:
	/** Binds UI commands to actions for the mesh paint mode */
	virtual void BindCommands() override;

	// UEdMode interface
	virtual void OnToolStarted(UInteractiveToolManager* Manager, UInteractiveTool* Tool) override;
	virtual void OnToolEnded(UInteractiveToolManager* Manager, UInteractiveTool* Tool) override;
	virtual void ActorSelectionChangeNotify() override;
	virtual void ElementSelectionChangeNotify() override;
	virtual void ActorPropChangeNotify() override;
	virtual void ActivateDefaultTool() override;
	virtual void UpdateOnPaletteChange(FName NewPalette);
	// end UEdMode Interface

	void UpdateSelectedMeshes();
	void UpdateOnMaterialChange(bool bInvalidateHitProxies);
	void UpdateOnPostCompile(const TArray<struct FAssetCompileData>& Data);
	void OnObjectsReplaced(const TMap<UObject*, UObject*>& InOldToNewInstanceMap);
	void OnResetViewMode();

	void UpdateCachedDataSizes();
	void EndPaintToolIfNoLongerValid();

	/** Returns the name of the paint tool registered for a palette, or an empty string for an unknown palette. */
	static FString GetPaintToolNameForPalette(const FName InPaletteName);
	/** Starts the paint tool of a palette if the selection supports it. Returns true if that tool is active afterwards. */
	bool StartPaintToolForPalette(const FName InPaletteName);

	bool IsInPaintTool() const;

	/** The active paint tool, null when none is. */
	class UMeshPaintStrokeToolBase* GetActiveStrokeTool() const;

	// Start command bindings
	void SwapColors();
	bool CanSwapColors() const;
	void FillVertexColors();
	bool CanFillVertexColors() const;
	void FillTexture();
	bool CanFillTexture() const;
	void PropagateVertexColorsToMesh();
	bool CanPropagateVertexColorsToMesh() const;
	void PropagateVertexColorsToLODs();
	bool CanPropagateVertexColorsToLODs() const;
	void SaveVertexColorsToAssets();
	bool CanSaveVertexColorsToAssets() const;
	void SaveTexturePackages();
	bool CanSaveTexturePackages() const;
	void SaveMeshPaintTextureToSharedAsset();
	bool CanSaveMeshPaintTextureToSharedAsset() const;
	void AddMeshPaintTextures();
	bool CanAddMeshPaintTextures() const;
	void RemoveInstanceVertexColors();
	bool CanRemoveInstanceVertexColors() const;
	void RemoveMeshPaintTexture();
	bool CanRemoveMeshPaintTextures() const;
	void CopyInstanceVertexColors();
	bool CanCopyInstanceVertexColors() const;
	void CopyMeshPaintTexture();
	bool CanCopyMeshPaintTexture() const;
	void Copy();
	bool CanCopy() const;
	void PasteInstanceVertexColors();
	bool CanPasteInstanceVertexColors() const;
	void PasteMeshPaintTexture();
	bool CanPasteMeshPaintTexture() const;
	void Paste();
	bool CanPaste() const;
	void ImportVertexColorsFromFile();
	bool CanImportVertexColorsFromFile() const;
	void ImportVertexColorsFromMeshPaintTexture();
	bool CanImportVertexColorsFromMeshPaintTexture() const;
	void ImportMeshPaintTextureFromVertexColors();
	bool CanImportMeshPaintTextureFromVertexColors() const;
	void FixVertexColors();
	bool CanFixVertexColors() const;
	void FixTextureColors();
	bool CanFixTextureColors() const;
	void CycleMeshLODs(int32 Direction);
	bool CanCycleMeshLODs() const;
	void CycleTextures(int32 Direction);
	bool CanCycleTextures() const;
	void ChangeBrushRadius(int32 Direction);
	void ChangeBrushStrength(int32 Direction);
	void ChangeBrushFalloff(int32 Direction);
	bool CanChangeBrush() const;
	// End command bindings

protected:
	UPROPERTY(Transient)
	TObjectPtr<UMeshPaintModeSettings> ModeSettings;

	/** Owns the selection. Also in the tool manager's context object store from Enter to Exit, where the tools find it. */
	UPROPERTY(Transient)
	TObjectPtr<UMeshPaintSelectionContext> SelectionContext;

	bool bRecacheDataSizes = false;
	uint32 CachedVertexDataSize = 0;
	uint32 CachedMeshPaintTextureResourceSize = 0;
	int32 CachedMeshPaintTextureAssetUsageCount = 0;

	bool bRecacheValidForPaint = false;

	FDelegateHandle PaletteChangedHandle;
	FConsoleVariableSinkHandle CVarDelegateHandle;
};
