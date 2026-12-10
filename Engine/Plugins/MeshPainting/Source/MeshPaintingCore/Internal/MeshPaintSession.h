// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "MeshPaintBrushAlpha.h"
#include "MeshPaintSeamGutter.h"
#include "MeshPaintStrokeUtils.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API MESHPAINTINGCORE_API

class UMeshComponent;
class UTexture;
class UTexture2D;

namespace UE::MeshPaintingCore
{
	/** State that a paint backend keeps for the life of a session, for example what it needs to show a preview. */
	class IMeshPaintSessionState
	{
	public:
		virtual ~IMeshPaintSessionState() = default;

		/** Called once per frame by the owner of the session. */
		virtual void Tick()
		{
		}

		/** The paint geometry of the session's components may have changed. */
		virtual void OnGeometryInvalidated()
		{
		}

		/** The caller stopped painting a texture: let go of what is kept for it. */
		virtual void OnPaintTextureReleased(UTexture const* InTexture)
		{
		}

		/** The texture that holds a paint texture with the paint of the running stroke, if the state shows one. Not virtual textured. */
		virtual UTexture* FindPreviewTexture(UTexture const* InPaintTexture) const
		{
			return nullptr;
		}
	};

	/**
	 * Paint state that outlives a stroke, for one interactive caller such as a paint tool.
	 * A stroke created with a session reuses the session's paint adapters and can show a preview while it paints.
	 * Strokes without a session, such as scripted ones, are self contained.
	 * The session must outlive the strokes created with it. Game thread only.
	 */
	class FMeshPaintSession
	{
	public:
		UE_API FMeshPaintSession();
		UE_API ~FMeshPaintSession();

		FMeshPaintSession(FMeshPaintSession const&) = delete;
		FMeshPaintSession& operator=(FMeshPaintSession const&) = delete;

		/** Sets the components the caller may paint. Backends use the list to know where a painted texture is visible. */
		UE_API void SetComponents(TConstArrayView<UMeshComponent*> InComponents);

		/** The components that are still alive. */
		UE_API TArray<UMeshComponent*> GetComponents() const;

		/** Call once per frame. */
		UE_API void Tick();

		/** Drops the components, states, adapters and brush alphas and gives back the default seam gutter, as destroying the session would. */
		UE_API void Reset();

		/** Call when paint geometry may have changed: a mesh was rebuilt, components were replaced, the geometry source was switched. */
		UE_API void InvalidateGeometry();

		/**
		 * Tells the backends the caller stopped painting a texture, so its preview and what the preview holds are released.
		 * A release while a stroke uses the texture is ignored, not deferred, so release it after the stroke ends.
		 */
		UE_API void ReleasePaintTexture(UTexture const* InTexture);

		/**
		 * The texture a backend shows in place of a paint texture while it previews strokes on it, which holds the paint of the running stroke.
		 * Null when the texture is not previewed. For views that draw the paint texture themselves.
		 */
		UE_API UTexture* FindPreviewTexture(UTexture const* InPaintTexture) const;

		/** Paint adapters shared by the strokes and queries of the session. Building one copies the mesh and builds a BVH. */
		UE_API Private::FAdapterCache& GetAdapterCache();

		UE_API IMeshPaintSessionState* FindState(const FName InKey) const;

		/** Adds the state of a backend. The session owns it and destroys it when the session ends. */
		UE_API IMeshPaintSessionState& AddState(const FName InKey, TUniquePtr<IMeshPaintSessionState> InState);

		/** Sets the seam gutter width in texels, clamped to 0..GMaxSeamGutterTexels. Only the GPU texture backend uses it, CPU texture painting keeps its 1 texel gutter. */
		UE_API void SetSeamGutterTexels(const int32 InTexels);
		/** Get the seam gutter width. */
		UE_API int32 GetSeamGutterTexels() const;

		/** The decoded brush alpha of a texture, decoded again when its source changed. Null when it has no readable source. */
		UE_API TSharedPtr<const FMeshPaintBrushAlpha> FindOrAddBrushAlpha(UTexture2D const* InTexture);

	private:
		TArray<TWeakObjectPtr<UMeshComponent>> Components;
		Private::FAdapterCache AdapterCache;
		Private::FBrushAlphaCache BrushAlphaCache;
		TMap<FName, TUniquePtr<IMeshPaintSessionState>> States;
		int32 SeamGutterTexels = GDefaultSeamGutterTexels;
	};
}

#undef UE_API
