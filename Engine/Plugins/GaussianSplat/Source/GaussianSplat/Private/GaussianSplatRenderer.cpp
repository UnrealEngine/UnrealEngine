// Copyright Epic Games, Inc. All Rights Reserved.

#include "GaussianSplatRenderer.h"

#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<int32> CVarGaussianSplatRenderer(
	TEXT("r.GaussianSplat.Renderer"),
	static_cast<int32>(EGaussianSplatRenderer::SceneViewExtension),
	TEXT("Preferred rendering backend\n")
	TEXT("0 = SceneViewExtension (default, requires SM5+)\n")
	TEXT("1 = Niagara"),
	ECVF_Default);

FGaussianSplatRendererRegistry& FGaussianSplatRendererRegistry::Get()
{
	static FGaussianSplatRendererRegistry Instance;
	return Instance;
}

void FGaussianSplatRendererRegistry::Register(IGaussianSplatRenderer* Renderer)
{
	check(IsInGameThread());
	check(Renderer != nullptr);

	if (Renderers.Contains(Renderer))
	{
		return;
	}

	Renderers.Add(Renderer);
	Renderers.StableSort([](const IGaussianSplatRenderer& A, const IGaussianSplatRenderer& B)
	{
		return A.GetPriority() > B.GetPriority();
	});
}

void FGaussianSplatRendererRegistry::Unregister(IGaussianSplatRenderer* Renderer)
{
	check(IsInGameThread());
	check(Renderer != nullptr);
	Renderers.Remove(Renderer);
}

IGaussianSplatRenderer* FGaussianSplatRendererRegistry::FindByType(EGaussianSplatRenderer Type) const
{
	for (IGaussianSplatRenderer* Renderer : Renderers)
	{
		if (Renderer->GetType() == Type)
		{
			return Renderer;
		}
	}
	return nullptr;
}

IGaussianSplatRenderer* FGaussianSplatRendererRegistry::SelectRenderer(EShaderPlatform Platform) const
{
	const EGaussianSplatRenderer PreferredRenderer = static_cast<EGaussianSplatRenderer>(CVarGaussianSplatRenderer.GetValueOnGameThread());
	if (IGaussianSplatRenderer* Renderer = FindByType(PreferredRenderer); Renderer && Renderer->IsSupportedOn(Platform))
	{
		return Renderer;
	}

	for (IGaussianSplatRenderer* Renderer : Renderers)
	{
		if (Renderer->IsSupportedOn(Platform))
		{
			return Renderer;
		}
	}
	return nullptr;
}

TConstArrayView<IGaussianSplatRenderer*> FGaussianSplatRendererRegistry::GetRegisteredRenderers() const
{
	return Renderers;
}
