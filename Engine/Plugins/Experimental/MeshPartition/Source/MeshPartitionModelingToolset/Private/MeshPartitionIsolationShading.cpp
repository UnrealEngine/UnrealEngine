// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionIsolationShading.h"

#include "MeshPartitionModelingToolsetModule.h"

#include "Algo/AllOf.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "SceneView.h"
#include "SceneViewExtension.h"

namespace UE::MeshPartition
{

namespace MeshPartitionIsolationShadingLocals
{
	// Post-process material (Scene Color After Tonemapping) that grays out the pixels whose custom depth doesn't match
	// the scene depth.
	constexpr const TCHAR* IsolationMaterialPath = TEXT("/MeshPartition/Materials/M_MeshPartitionIsolation.M_MeshPartitionIsolation");
}

/** Adds the isolation post-process material to every view of one world. */
class FIsolationShadingViewExtension : public FWorldSceneViewExtension
{
public:
	FIsolationShadingViewExtension(const FAutoRegister& InAutoRegister, UWorld* InWorld, UMaterialInterface* InIsolationMaterial)
		: FWorldSceneViewExtension(InAutoRegister, InWorld)
		, IsolationMaterial(InIsolationMaterial)
	{
	}

	UWorld* GetShadedWorld() const { return GetWorld(); }

	// ISceneViewExtension
	virtual void SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView) override
	{
		// Scene captures and reflections of the world stay untouched.
		if (InView.bIsSceneCapture || InView.bIsReflectionCapture || InView.bIsPlanarReflection)
		{
			return;
		}

		// SetupView runs after the view's post-process settings are finalized, so push straight into the blendable
		// manager rather than adding a weighted blendable.
		if (const UMaterialInterface* const Material = IsolationMaterial.Get())
		{
			Material->OverrideBlendableSettings(InView, 1.0f);
		}
	}

private:
	TWeakObjectPtr<UMaterialInterface> IsolationMaterial;
};

FIsolationShading::FIsolationShading()
{
	using namespace MeshPartitionIsolationShadingLocals;

	IsolationMaterial.Reset(LoadObject<UMaterialInterface>(nullptr, IsolationMaterialPath));

	if (!IsolationMaterial)
	{
		UE_LOGF(LogMegaMeshModelingToolset, Warning, "FIsolationShading: missing isolation material %ls; isolation shading is disabled.", IsolationMaterialPath);
	}
}

FIsolationShading::~FIsolationShading()
{
	Reset();
}

void FIsolationShading::Update(UWorld* InWorld, TConstArrayView<UPrimitiveComponent*> InColoredComponents)
{
	if (!InWorld || !IsolationMaterial)
	{
		Reset();
		return;
	}

	if (!ViewExtension || (ViewExtension->GetShadedWorld() != InWorld))
	{
		ViewExtension = FSceneViewExtensions::NewExtension<FIsolationShadingViewExtension>(InWorld, IsolationMaterial.Get());
	}
	else if ((InColoredComponents.Num() == ColoredComponents.Num())
		&& Algo::AllOf(InColoredComponents, [this](UPrimitiveComponent* const InComponent)
		{
			return InComponent && InComponent->bRenderCustomDepth && ColoredComponents.Contains(InComponent);
		}))
	{
		// Same set as last time, all still rendering custom depth: nothing to do. Relies on InColoredComponents having
		// no duplicates, else a matching count could hide a component dropped from the set.
		return;
	}

	DesiredComponents.Reset();
	DesiredComponents.Reserve(InColoredComponents.Num());

	for (UPrimitiveComponent* const Component : InColoredComponents)
	{
		if (!Component)
		{
			continue;
		}

		DesiredComponents.Add(Component);
		ColoredComponents.FindOrAdd(Component, Component->bRenderCustomDepth);

		// Re-applied every update in case something else turned it off; a no-op when already on.
		Component->SetRenderCustomDepth(true);
	}

	for (FColoredComponentMap::TIterator It = ColoredComponents.CreateIterator(); It; ++It)
	{
		UPrimitiveComponent* const Component = It.Key().Get();

		if (!Component)
		{
			It.RemoveCurrent();
		}
		else if (!DesiredComponents.Contains(Component))
		{
			Component->SetRenderCustomDepth(It.Value());
			It.RemoveCurrent();
		}
	}
}

void FIsolationShading::Reset()
{
	ViewExtension.Reset();

	for (const TPair<TWeakObjectPtr<UPrimitiveComponent>, bool>& ColoredPair : ColoredComponents)
	{
		if (UPrimitiveComponent* const Component = ColoredPair.Key.Get())
		{
			Component->SetRenderCustomDepth(ColoredPair.Value);
		}
	}

	ColoredComponents.Empty();
	DesiredComponents.Empty();
}

} // namespace UE::MeshPartition
