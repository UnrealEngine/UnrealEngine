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

		// mesh_part::OnInitializedInternal checks Owner
		friend class mesh_part;

	public:

		UE_API TOptional<TNonNullPtr<presentation_origin>> GetOriginImpl() const;

	private:

		presentation_origin* ResolveOrigin() const;

		// Set in Verse by mesh_part's field initializer (InitializerSelf), so it is valid from construction.
		TVal<TNonNullPtr<verse::mesh_part>> Owner{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};
}

#undef UE_API
