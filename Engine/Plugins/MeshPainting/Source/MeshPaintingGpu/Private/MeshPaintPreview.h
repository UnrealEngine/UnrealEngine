// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "Engine/Texture.h"
#include "Math/Box.h"
#include "MeshPaintSession.h"
#include "Misc/Guid.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UMeshComponent;
class URuntimeVirtualTextureComponent;
class UTextureRenderTarget2D;

namespace UE::MeshPaintingGpu
{
	struct FGpuWorkingTexture;

	/**
	 * How a preview texture reaches the renderer in place of the texture being painted.
	 * A mesh paint texture is bound per component. A texture asset is bound on every material that samples it.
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

		/** True if this binding is the one for an object: a component, or the paint texture for a binding that is not per component. */
		virtual bool BindsObject(UObject const* InObject) const = 0;
	};

	/**
	 * The live preview of one paint session: while a stroke paints, the components show the GPU working copy of their texture.
	 * A virtual textured paint texture is shown through a virtual texture adapter over the working render target, so no material is recompiled.
	 */
	class FMeshPaintPreviewState final : public UE::MeshPaintingCore::IMeshPaintSessionState
	{
	public:
		static const FName StateName;

		/** What one invalidation of runtime virtual textures sent. Used by tests. */
		struct FRuntimeVirtualTextureUpdate
		{
			FBox WorldBounds = FBox(ForceInit);
			TArray<TWeakObjectPtr<URuntimeVirtualTextureComponent>> Components;
		};

		/** The preview state of a session, added to it the first time. */
		static FMeshPaintPreviewState& FindOrAdd(UE::MeshPaintingCore::FMeshPaintSession& InOutSession);

		explicit FMeshPaintPreviewState(UE::MeshPaintingCore::FMeshPaintSession& InSession);
		virtual ~FMeshPaintPreviewState() override;

		/** Shows the working texture in place of its paint texture, creating the preview the first time, and redraws the pages. */
		void Show(FGpuWorkingTexture& InOutWorkingTexture, TBitArray<> const& InPages);

		/** Show for a texture asset painted without components, such as a world channel. Its materials take the feature level of the editor world. */
		void ShowWithoutComponents(FGpuWorkingTexture& InOutWorkingTexture, TBitArray<> const& InPages);

		/** Redraws pages of a working texture, if it is previewed. */
		void Refresh(FGpuWorkingTexture const& InWorkingTexture, TBitArray<> const& InPages);

		//~ Begin IMeshPaintSessionState Interface.
		virtual void Tick() override;
		virtual void OnPaintTextureReleased(UTexture const* InTexture) override;
		virtual UTexture* FindPreviewTexture(UTexture const* InPaintTexture) const override;
		//~ End IMeshPaintSessionState Interface.

		int32 GetNumPreviews() const;

		/** Number of times a preview change invalidated runtime virtual textures. Used by tests. */
		int32 GetNumRuntimeVirtualTextureUpdates() const;

		/** The last invalidation of runtime virtual textures. Used by tests. */
		FRuntimeVirtualTextureUpdate const& GetLastRuntimeVirtualTextureUpdate() const;

		/** The texture that keeps the mesh paint virtual texture space bound while previews exist. Null when there are none. */
		UTexture* GetPlaceholderTexture() const;

	private:
		struct FPreview
		{
			TWeakObjectPtr<UTexture> PaintTexture;
			FGpuWorkingTexture* WorkingTexture = nullptr;
			/** The render target the preview texture was made for. A new one means it has to be made again. */
			TWeakObjectPtr<UTextureRenderTarget2D> RenderTarget;
			TArray<TUniquePtr<IMeshPaintPreviewBinding>> Bindings;
			/** Source id of the working texture when the whole preview was last drawn. */
			FGuid ShownSourceId;
			/** A texture asset preview, bound on the materials, not per component. Copied from the working texture when the preview is made. */
			bool bTextureAsset = false;
			/** Painted without components: bound on the materials even though the session has none. */
			bool bWithoutComponents = false;
			/** A material that samples the texture asset writes to a runtime virtual texture, which a preview change has to invalidate. Found again at the first Show of each stroke. */
			bool bWritesToRuntimeVirtualTexture = false;
			/** Set by the first Show of a stroke, cleared once no stroke uses the working texture. */
			bool bShownInStroke = false;
		};

		void ShowPreview(FGpuWorkingTexture& InOutWorkingTexture, TBitArray<> const& InPages, const bool bInWithoutComponents);
		FPreview* FindPreview(UTexture const* InPaintTexture);
		UTexture* GetPreviewTexture(FPreview const& InPreview) const;
		void CreatePreviewTexture(FPreview& InOutPreview);
		void UpdateBindings(FPreview& InOutPreview);
		void RemovePreview(const int32 InPreviewIndex);
		void FlushPages(FPreview const& InPreview, TBitArray<> const& InPages) const;
		void FlushAll(FPreview const& InPreview) const;
		void UpdatePlaceholderTexture();
		/** Invalidates runtime virtual textures where the preview changed, if its materials write to one, and empties the bounds of the change. */
		void InvalidateRuntimeVirtualTextures(FPreview const& InPreview);
		/** Finds again whether a material that samples a texture asset writes to a runtime virtual texture. */
		void UpdateWritesToRuntimeVirtualTexture(FPreview& InOutPreview);

		UE::MeshPaintingCore::FMeshPaintSession& Session;
		TArray<FPreview> Previews;
		int32 NumRuntimeVirtualTextureUpdates = 0;
		FRuntimeVirtualTextureUpdate LastRuntimeVirtualTextureUpdate;
		/** True while this state counts on the placeholder texture of the GPU subsystem, which is while it has mesh paint texture previews. */
		bool bHoldsPlaceholder = false;
	};
}
