// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Origin.h"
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

		presentation_origin* ResolveOrigin() const;

		UPROPERTY()
		TObjectPtr<verse::mesh_part> Owner;
	};
}

#undef UE_API
