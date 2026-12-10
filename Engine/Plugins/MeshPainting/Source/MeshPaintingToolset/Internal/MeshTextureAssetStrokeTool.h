// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "InteractiveToolBuilder.h"
#include "Internationalization/Text.h"
#include "Math/IntPoint.h"
#include "MeshTextureStrokeTool.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MeshTextureAssetStrokeTool.generated.h"

#define UE_API MESHPAINTINGTOOLSET_API

class FMeshPaintStroke;
class IMeshPaintComponentAdapter;
class UMeshComponent;
class UStaticMesh;
class UTexture2D;
struct FAssetData;
struct FMeshPaintBrush;
struct FToolBuilderState;

/**
 * Builder for the stroke based texture asset paint tool.
 * The tool needs a registered paint backend, because only those can show a stroke while it is painted.
 */
UCLASS(MinimalAPI)
class UMeshTextureAssetStrokeToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	UE_API virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	UE_API virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};

/** The texture and UV channel last chosen in the texture asset paint tool while a component of a static mesh was a target. */
USTRUCT()
struct FMeshPaintRecentTexture
{
	GENERATED_BODY()

	/** The asset the component shows: its static mesh (spline meshes too), skeletal mesh or rest collection. */
	UPROPERTY()
	TWeakObjectPtr<UObject> Mesh;

	UPROPERTY()
	TWeakObjectPtr<UTexture2D> Texture;

	UPROPERTY()
	int32 UVChannel = 0;
};

/** Properties of the stroke based texture asset paint tool. The brush and colors are shared with the mesh paint texture tool. */
UCLASS(MinimalAPI)
class UMeshTextureAssetStrokeToolProperties : public UMeshTextureStrokeToolProperties
{
	GENERATED_BODY()

public:
	/** Texture to paint, one of those the materials of every selected mesh sample. */
	UPROPERTY(EditAnywhere, Category = TexturePainting, meta = (DisplayThumbnail = "true", TransientToolProperty))
	TObjectPtr<UTexture2D> PaintTexture = nullptr;

	/** UV channel the texture is mapped with. Set from the material when the texture changes. */
	UPROPERTY(EditAnywhere, Category = TexturePainting, meta = (TransientToolProperty))
	int32 UVChannel = 0;

	/**
	 * The texture last chosen for each static mesh, the most recent choice first. Not shown. It is saved and restored with
	 * the brush settings, so it lasts as long as they do: the editor session.
	 */
	UPROPERTY()
	TArray<FMeshPaintRecentTexture> RecentTextures;
};

/**
 * Paints a texture asset sampled by the materials of the selected static meshes through the paint core.
 * Only plain static mesh components are painted, the texture is chosen from those every one of them samples.
 */
UCLASS(MinimalAPI)
class UMeshTextureAssetStrokeTool : public UMeshTextureStrokeToolBase
{
	GENERATED_BODY()

public:
	UE_API UMeshTextureAssetStrokeTool();

	// Begin UMeshPaintStrokeToolBase Interface.
	UE_API virtual void GetViewportVisualization(FMeshPaintViewportVisualization& OutVisualization) const override;
	UE_API virtual bool IsValidForSelection() const override;
	/** Appends the painted texture if it has unsaved changes. */
	UE_API virtual void GetModifiedTexturesToSave(TArray<UObject*>& OutTexturesToSave) const override;
	virtual bool CanCycleTextures() const override { return true; }
	/** Selects the previous or next paintable texture, as one undo step. */
	UE_API virtual void CycleTextures(const int32 InDirection) override;
	// End UMeshPaintStrokeToolBase Interface.

	/** True if an asset is not in the paintable list, for the picker. */
	UE_API bool ShouldFilterTextureAsset(const FAssetData& AssetData) const;

	UE_API UTexture2D* GetPaintTexture() const;

	/** The texture to draw the paint texture from: the one that holds the paint of the running stroke while there is a preview, the paint texture otherwise. */
	UE_API UTexture* GetDisplayedPaintTexture() const;
	UE_API int32 GetUVChannel() const;

	/** X: UV channels every target has. Y: UV channels the target with the most has. */
	UE_API FIntPoint GetMinMaxUVChannels() const;

protected:
	// Begin UInteractiveTool Interface.
	UE_API virtual void Setup() override;
	UE_API virtual void OnTick(float DeltaTime) override;
	UE_API virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;
	// End UInteractiveTool Interface.

	// Begin UMeshTextureStrokeToolBase Interface.
	UE_API virtual TPimplPtr<FMeshPaintStroke> MakeStroke(TConstArrayView<UMeshComponent*> InComponents, FMeshPaintBrush const& InBrush, FText const& InDescription) override;
	UE_API virtual bool IsTargetComponent(UMeshComponent* InComponent, TSharedPtr<IMeshPaintComponentAdapter> const& InAdapter) const override;
	UE_API virtual void OnTargetsRecached() override;
	UE_API virtual FText GetStartMessage() const override;
	// End UMeshTextureStrokeToolBase Interface.

	// Begin IMeshPaintSelectionInterface Interface.
	UE_API virtual bool IsMeshAdapterSupported(TSharedPtr<IMeshPaintComponentAdapter> MeshAdapter) const override;
	// End IMeshPaintSelectionInterface Interface.

private:
	/** What a change of PaintTexture does to UVChannel. */
	enum class EUVChannelUpdate : uint8
	{
		/** UVChannel is left as it is. */
		Keep,
		/** UVChannel takes the first paintable list entry of the new texture. */
		FromList,
		/** UVChannel is kept if the paintable list has it for the new texture, else it takes the first entry of the texture. */
		KeepIfListed,
	};

	/** Follows a change of PaintTexture: drops the running stroke and the preview of the texture painted before. */
	void OnPaintTextureChanged(const EUVChannelUpdate InUVChannelUpdate);

	/** First UV channel the paintable list maps the texture with, INDEX_NONE if it is not in the list. */
	int32 FindPaintableUVChannel(UTexture2D const* InTexture) const;

	/** True if the paintable list has an entry for the texture with the UV channel. */
	bool IsPaintableEntry(UTexture2D const* InTexture, const int32 InUVChannel) const;

	/** Records PaintTexture and UVChannel as the choice for the static mesh of every target. */
	void AddRecentTexture();

	/** The most recent choice recorded for a static mesh of the targets that the paintable list still has. False if there is none. */
	bool FindRecentTexture(UTexture2D*& OutTexture, int32& OutUVChannel) const;

	UPROPERTY(Transient)
	TObjectPtr<UMeshTextureAssetStrokeToolProperties> AssetProperties;

	/** Texture the strokes and the preview of the session were last made for, to release when PaintTexture changes. */
	UPROPERTY(Transient)
	TWeakObjectPtr<UTexture2D> ActivePaintTexture;

	/** The textures every target samples, in the order of the paintable list. A texture can be listed once per UV channel. */
	UPROPERTY(Transient)
	TArray<TWeakObjectPtr<UTexture2D>> PaintableTextures;

	/** UV channel of each entry of PaintableTextures. */
	TArray<int32> PaintableUVChannels;
};

#undef UE_API
