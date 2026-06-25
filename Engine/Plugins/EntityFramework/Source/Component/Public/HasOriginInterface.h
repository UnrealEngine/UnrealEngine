// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneGraph.has_origin.gen.h"
#include "SceneGraph.has_origin_impl.gen.h"

#define UE_API COMPONENT_API

namespace verse
{
	class mesh_part;
	class presentation_origin;

	class has_origin_impl : public UObject
	{
		HAS_ORIGIN_IMPL_DEF();

	protected:

		friend class mesh_part;
		UE_API void OnInitializedInternal(TNonNullPtr<verse::mesh_part> InOwner);

	public:

		UE_API TOptional<TNonNullPtr<presentation_origin>> GetOriginImpl() const;

		TObjectPtr<mesh_part> GetOwner();
		const TObjectPtr<mesh_part> GetOwner() const;

	private:

		// Build ResolvedOrigin from the owning part's associated socket, if any.
		UE_API void ResolveOrigin();

		UPROPERTY()
		TObjectPtr<verse::mesh_part> Owner;

		// Cached origin following the associated socket. Null when no socket is associated or it does not resolve.
		UPROPERTY()
		TObjectPtr<verse::presentation_origin> ResolvedOrigin;
	};
}

#undef UE_API
