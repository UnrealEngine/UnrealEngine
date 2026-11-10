// Copyright Epic Games, Inc. All Rights Reserved.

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
