// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "MeshPaintSession.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "MeshPaintSelection.generated.h"

#define UE_API MESHPAINTINGTOOLSET_API

class IMeshPaintComponentAdapter;
class UInteractiveToolManager;
class UMeshComponent;

namespace UE::MeshPaintingToolset
{
	/**
	 * The components the mesh paint mode paints, their paint adapters and the LODs it forces on them, shared by the paint
	 * tools. Its session holds the adapters, so the tools' strokes and traces reuse them. Components are held weakly.
	 * Game thread only.
	 */
	class FMeshPaintSelection
	{
	public:
		UE_API FMeshPaintSelection();
		/** Gives back every forced LOD and removes the adapters. */
		UE_API ~FMeshPaintSelection();

		FMeshPaintSelection(FMeshPaintSelection const&) = delete;
		FMeshPaintSelection& operator=(FMeshPaintSelection const&) = delete;

		/** The selection of the open mesh paint mode, null when it is closed. For the compatibility subsystem. */
		static UE_API FMeshPaintSelection* GetActive();
		/** Called by the mesh paint mode when it opens and closes. */
		static UE_API void SetActive(FMeshPaintSelection* InSelection);

		UE_API TArray<UMeshComponent*> GetSelectedComponents() const;
		UE_API void AddSelectedComponents(TConstArrayView<UMeshComponent*> InComponents);
		UE_API void ClearSelectedComponents();

		/** The selected components that have valid paint geometry for the paint LOD, found by CacheSelectionData. */
		UE_API TArray<UMeshComponent*> GetPaintableComponents() const;
		UE_API void AddPaintableComponent(UMeshComponent* InComponent);
		/** Also gives back the forced LODs, CacheSelectionData forces them again. */
		UE_API void ClearPaintableComponents();

		/**
		 * Finds the paintable components among the selected ones (visible, not transient, valid adapter for the LOD), gives
		 * their adapters OnAdded and forces the LOD on them.
		 */
		UE_API void CacheSelectionData(const int32 InPaintLODIndex);

		/** Works out which paint tools the selection supports, from LOD 0 adapters. */
		UE_API void UpdatePaintSupportState();
		bool SupportsVertexPaint() const { return bSupportsVertexPaint; }
		bool SupportsTextureColorPaint() const { return bSupportsTextureColorPaint; }
		bool SupportsTextureAssetPaint() const { return bSupportsTextureAssetPaint; }
		bool ContainsPerLODColors() const { return bContainsPerLODColors; }
		void ClearPerLODColorsFlag() { bContainsPerLODColors = false; }

		/** The adapter of a component found by CacheSelectionData or UpdatePaintSupportState. */
		UE_API TSharedPtr<IMeshPaintComponentAdapter> GetAdapterForComponent(UMeshComponent const* InComponent) const;
		UE_API void AddAdapter(UMeshComponent const* InComponent, const TSharedPtr<IMeshPaintComponentAdapter> InAdapter);

		/** Forces the component to render LOD InLODIndex, a negative index gives back what it had. What it had is also given back by Refresh, Reset and ClearPaintableComponents. */
		UE_API void ForceRenderMeshLOD(UMeshComponent* InComponent, const int32 InLODIndex);

		/** Gives back the forced LODs, drops the paintable components, removes the adapters and asks for a recache. */
		UE_API void Refresh();
		/** Gives back the forced LODs and drops the paintable and selected components. */
		UE_API void Reset();

		bool NeedsRecache() const { return bNeedsRecache; }
		void SetNeedsRecache() { bNeedsRecache = true; }

		/** The session whose adapter cache holds the selection's adapters. A paint tool uses it from Setup and resets it in Shutdown. */
		UE::MeshPaintingCore::FMeshPaintSession& GetSession() { return Session; }

	private:
		void RestoreForcedLODs();
		/** OnRemoved on every adapter CacheSelectionData gave OnAdded, so each OnAdded gets exactly one OnRemoved. */
		void RemoveAddedAdapters();
		/** RemoveAddedAdapters, then the adapters and the session's adapter cache are dropped. */
		void RemoveAdapters();

		TArray<TWeakObjectPtr<UMeshComponent>> SelectedComponents;
		TArray<TWeakObjectPtr<UMeshComponent>> PaintableComponents;
		/** Keyed by path name, as the mode always did, so a replaced component keeps its entry. */
		TMap<FString, TSharedPtr<IMeshPaintComponentAdapter>> Adapters;
		/** The adapters that got OnAdded and still owe their OnRemoved. Adapters only built for UpdatePaintSupportState never get either. */
		TArray<TSharedPtr<IMeshPaintComponentAdapter>> AddedAdapters;
		/** The forced LOD setting each component had before ForceRenderMeshLOD changed it. */
		TMap<TWeakObjectPtr<UMeshComponent>, int32> ForcedLODSettings;
		UE::MeshPaintingCore::FMeshPaintSession Session;
		bool bNeedsRecache = true;
		bool bContainsPerLODColors = false;
		bool bSupportsVertexPaint = false;
		bool bSupportsTextureColorPaint = false;
		bool bSupportsTextureAssetPaint = false;
	};

	/** The selection of the mesh paint mode that a tool manager's tools share, null without one. */
	UE_API FMeshPaintSelection* FindSelection(UInteractiveToolManager const* InToolManager);
}

/** Puts the mesh paint mode's selection in the tool manager's context object store, so the paint tools find it. */
UCLASS(MinimalAPI, Transient)
class UMeshPaintSelectionContext : public UObject
{
	GENERATED_BODY()

public:
	/** The selection, owned by the context. */
	TPimplPtr<UE::MeshPaintingToolset::FMeshPaintSelection> Selection;
};

#undef UE_API
