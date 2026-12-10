// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassRenderStateBindings.h"

#include "Decal/MassDecalRenderStateBinding.h"
#include "Light/MassLightRenderStateBinding.h"
#include "Mesh/MassStaticMeshRenderStateBinding.h"
#if WITH_EDITOR
#include "Sprite/MassSpriteRenderStateBinding.h"
#endif // WITH_EDITOR

namespace UE::MassEngine::RenderState
{
	TConstArrayView<FMassRenderStateBinding> GetBindings()
	{
		static const FMassRenderStateBinding Bindings[] =
		{
			GetStaticMeshBinding(),
			GetLightBinding(),
			GetDecalBinding(),
#if WITH_EDITOR
			GetSpriteBinding(),
#endif // WITH_EDITOR
		};
		return Bindings;
	}
}
