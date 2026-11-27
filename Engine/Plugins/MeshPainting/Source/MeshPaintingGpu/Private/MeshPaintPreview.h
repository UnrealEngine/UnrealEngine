// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "Engine/Texture.h"
#include "MeshPaintSession.h"
#include "Misc/Guid.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UMeshComponent;
class UTextureRenderTarget2D;
class UVirtualTextureAdapter;

namespace UE::MeshPaintingGpu
{
	struct FGpuWorkingTexture;

	/**
	 * How a preview texture reaches the renderer in place of the texture being painted.
	 * A mesh paint texture is bound per component. A texture that materials sample will be bound per material.
	 */
	class IMeshPaintPreviewBinding
	{
	public:
		virtual ~IMeshPaintPreviewBinding() = default;

		virtual void Apply(UTexture* InPreviewTexture) = 0;
		virtual void Remove() = 0;

		/** False once what it binds to is gone, or no longer shows the painted texture. */
		virtual bool IsStillValid(UTexture const* InPaintTexture) const = 0;

		/** True if something else removed or replaced what Apply set. */
		virtual bool NeedsReapply(UTexture const* InPreviewTexture) const = 0;

		/** True if this binding is the one for a component. */
		virtual bool IsForComponent(UMeshComponent const* InComponent) const = 0;
	};

	/**
	 * The live preview of one paint session: while a stroke paints, the components show the GPU working copy of their texture.
	 * A virtual textured paint texture is shown through a virtual texture adapter over the working render target, so no material is recompiled.
	 */
	class FMeshPaintPreviewState final : public UE::MeshPaintingCore::IMeshPaintSessionState
	{
	public:
		static const FName StateName;

		/** The preview state of a session, added to it the first time. */
		static FMeshPaintPreviewState& FindOrAdd(UE::MeshPaintingCore::FMeshPaintSession& InOutSession);

		explicit FMeshPaintPreviewState(UE::MeshPaintingCore::FMeshPaintSession& InSession);
		virtual ~FMeshPaintPreviewState() override;

		/** Shows the working texture in place of its paint texture, creating the preview the first time, and redraws the tiles. */
		void Show(FGpuWorkingTexture& InOutWorkingTexture, TBitArray<> const& InTiles);

		/** Redraws tiles of a working texture, if it is previewed. */
		void Refresh(FGpuWorkingTexture const& InWorkingTexture, TBitArray<> const& InTiles);

		//~ Begin IMeshPaintSessionState Interface.
		virtual void Tick() override;
		//~ End IMeshPaintSessionState Interface.

		int32 GetNumPreviews() const;

		/** The texture that keeps the mesh paint virtual texture space bound while previews exist. Null when there are none. */
		UTexture* GetPlaceholderTexture() const;

	private:
		struct FPreview
		{
			TWeakObjectPtr<UTexture> PaintTexture;
			FGpuWorkingTexture* WorkingTexture = nullptr;
			/** The render target the adapter was made for. A new one means the adapter has to be made again. */
			TWeakObjectPtr<UTextureRenderTarget2D> RenderTarget;
			/** Null when the paint texture is not virtual textured: the render target is then shown directly. */
			TStrongObjectPtr<UVirtualTextureAdapter> Adapter;
			TArray<TUniquePtr<IMeshPaintPreviewBinding>> Bindings;
			/** Source id of the working texture when the whole preview was last drawn. */
			FGuid ShownSourceId;
		};

		FPreview* FindPreview(UTexture const* InPaintTexture);
		UTexture* GetPreviewTexture(FPreview const& InPreview) const;
		void CreatePreviewTexture(FPreview& InOutPreview);
		void BindComponents(FPreview& InOutPreview);
		void RemovePreview(const int32 InPreviewIndex);
		void FlushTiles(FPreview const& InPreview, TBitArray<> const& InTiles) const;
		void FlushAll(FPreview const& InPreview) const;
		void UpdateDummyTexture();

		UE::MeshPaintingCore::FMeshPaintSession& Session;
		TArray<FPreview> Previews;
		/** Keeps the mesh paint virtual texture space bound while the painted texture rebuilds after a commit. */
		TStrongObjectPtr<UTexture> DummyTexture;
	};
}
