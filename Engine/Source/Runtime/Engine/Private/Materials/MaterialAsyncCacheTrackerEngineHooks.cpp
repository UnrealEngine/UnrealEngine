// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialAsyncCacheTracker.h"

#if WITH_EDITOR

#include "EditorSupportDelegates.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialRenderProxy.h"
#include "ObjectCacheContext.h"
#include "ShaderCompiler.h"

namespace UE::Materials::Private
{

static void PublishToRenderState(TArrayView<UMaterialInterface*> Owners)
{
	FObjectCacheContextScope ObjectCacheScope;

	// The uniform expressions of the owners and of every instance rendering with their resources were cached while the
	// resources had no shader map. Recache each one directly: UMaterial::RecacheUniformExpressions walks all instances.
	for (UMaterialInterface* Affected : ObjectCacheScope.GetContext().GetMaterialsAffectedByMaterials(Owners))
	{
		if (const UMaterialInstance* Instance = Cast<UMaterialInstance>(Affected))
		{
			Instance->RecacheUniformExpressions(true);
		}
		else if (FMaterialRenderProxy* RenderProxy = Affected->GetRenderProxy())
		{
			RenderProxy->CacheUniformExpressions_GameThread(true);
		}
	}

	// Primitives created while the resources were pending captured state without their shader maps.
	GShaderCompilingManager->PropagateMaterialInterfaceChangesToPrimitives(Owners, 0);
}

static void RedrawViewports()
{
	FEditorSupportDelegates::RedrawAllViewports.Broadcast();
}

static const UObject* FindGraphOwner(const UObject& Object)
{
	const UMaterialExpression* Expression = Cast<UMaterialExpression>(&Object);
	if (!Expression)
	{
		return nullptr;
	}
	if (const UMaterialFunctionInterface* Function = Expression->GetTypedOuter<UMaterialFunctionInterface>())
	{
		return Function;
	}
	return Expression->Material ? Expression->Material.Get() : Expression->GetTypedOuter<UMaterial>();
}

static const FMaterialAsyncCacheTracker::FEngineHooks GTrackerEngineHooks{ &PublishToRenderState, &RedrawViewports, &FindGraphOwner };

// Installed at static initialization, so the hooks are in place before any material caches its shaders.
static struct FInstallTrackerEngineHooks
{
	FInstallTrackerEngineHooks()
	{
		FMaterialAsyncCacheTracker::SetEngineHooks(&GTrackerEngineHooks);
	}
} GInstallTrackerEngineHooks;

} // namespace UE::Materials::Private

#endif // WITH_EDITOR
