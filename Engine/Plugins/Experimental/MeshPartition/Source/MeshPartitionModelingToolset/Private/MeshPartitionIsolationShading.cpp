// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionIsolationShading.h"

#include "Materials/MaterialInterfaceEngineData.h"
#include "MeshPartitionModelingToolsetModule.h"

#include "Algo/AllOf.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/BlendableInterface.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameters.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "UObject/Package.h"

namespace UE::MeshPartition
{

namespace MeshPartitionIsolationShadingLocals
{
	// Post-process material (Scene Color After Tonemapping) that grays out the pixels whose custom depth doesn't match
	// the scene depth, and tints the kept ones inside the highlight boxes.
	constexpr const TCHAR* IsolationMaterialPath = TEXT("/MeshPartition/Materials/M_MeshPartitionIsolation.M_MeshPartitionIsolation");

	// Highlight parameters of the isolation material. The boxes are packed relative to HighlightOrigin, three texels each:
	// (Center, Extents.X), (AxisX, Extents.Y), (AxisY, Extents.Z). The first HighlightSelectedBoxCount are selected ones.
	constexpr const TCHAR* HighlightBoxesParameterName = TEXT("HighlightBoxes");
	constexpr const TCHAR* HighlightBoxCountParameterName = TEXT("HighlightBoxCount");
	constexpr const TCHAR* HighlightSelectedBoxCountParameterName = TEXT("HighlightSelectedBoxCount");
	constexpr const TCHAR* HighlightOriginParameterName = TEXT("HighlightOrigin");

	constexpr int32 TexelsPerHighlightBox = 3;

	struct FHighlightParameter
	{
		const TCHAR* Name;
		EMaterialParameterType Type;
		const TCHAR* TypeName;
	};

	// The type each highlight parameter must have in the material: a Set*ParameterValue call reaching no parameter of
	// that name and type is silently ignored.
	constexpr FHighlightParameter HighlightParameters[] =
	{
		{ HighlightBoxesParameterName, EMaterialParameterType::Texture, TEXT("Texture") },
		{ HighlightBoxCountParameterName, EMaterialParameterType::Scalar, TEXT("Scalar") },
		{ HighlightSelectedBoxCountParameterName, EMaterialParameterType::Scalar, TEXT("Scalar") },
		{ HighlightOriginParameterName, EMaterialParameterType::DoubleVector, TEXT("Double Vector") },
	};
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

	void SetHighlightMaterial(UMaterialInstanceDynamic* InHighlightMaterial) { HighlightMaterial = InHighlightMaterial; }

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
		if (UMaterialInstanceDynamic* const Highlight = HighlightMaterial.Get())
		{
			// Pushed as is: OverrideBlendableSettings would render a copy carrying only the scalar and vector
			// parameters, without the box texture.
			const UMaterial* const BaseMaterial = Highlight->GetMaterial();

			if (BaseMaterial && (BaseMaterial->MaterialDomain == MD_PostProcess))
			{
				const FPostProcessMaterialNode HighlightNode(Highlight, Highlight->GetBlendableLocation(BaseMaterial), Highlight->GetBlendablePriority(BaseMaterial), BaseMaterial->bIsBlendable);
				InView.FinalPostProcessSettings.BlendableManager.PushBlendableData(1.0f, HighlightNode);
			}
		}
		else if (const UMaterialInterface* const Material = IsolationMaterial.Get())
		{
			Material->GetPartial<FMaterialInterfaceEngineData>().OverrideBlendableSettings(InView, 1.0f);
		}
	}

private:
	TWeakObjectPtr<UMaterialInterface> IsolationMaterial;
	TWeakObjectPtr<UMaterialInstanceDynamic> HighlightMaterial;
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
		ViewExtension->SetHighlightMaterial(HighlightMaterial.Get());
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

void FIsolationShading::SetHighlightRegions(const TConstArrayView<Geometry::FOrientedBox3d> InSelectedBoxes, const TConstArrayView<Geometry::FOrientedBox3d> InHoveredBoxes)
{
	using namespace MeshPartitionIsolationShadingLocals;

	if (!ViewExtension)
	{
		return;
	}

	if (InSelectedBoxes.IsEmpty() && InHoveredBoxes.IsEmpty())
	{
		ClearHighlightRegions();
		return;
	}

	if (!HighlightMaterial)
	{
		CreateHighlightResources();
	}

	const int32 BoxCount = InSelectedBoxes.Num() + InHoveredBoxes.Num();

	if ((BoxCount > MaxHighlightBoxes) && !bWarnedTooManyHighlightBoxes)
	{
		UE_LOGF(LogMegaMeshModelingToolset, Warning, "FIsolationShading: %d highlight boxes, only the first %d are shown.", BoxCount, MaxHighlightBoxes);
		bWarnedTooManyHighlightBoxes = true;
	}

	// The material tells the two sets apart by index: the selected boxes come first.
	const TConstArrayView<Geometry::FOrientedBox3d> ShownSelectedBoxes = InSelectedBoxes.Left(MaxHighlightBoxes);
	const TConstArrayView<Geometry::FOrientedBox3d> ShownHoveredBoxes = InHoveredBoxes.Left(MaxHighlightBoxes - ShownSelectedBoxes.Num());

	// Relative to one of the boxes rather than the world origin, so the float texels stay precise far from it.
	const FVector Origin = ShownSelectedBoxes.IsEmpty() ? ShownHoveredBoxes[0].Center() : ShownSelectedBoxes[0].Center();

	PackedBoxTexels.Reset();

	for (const TConstArrayView<Geometry::FOrientedBox3d>& ShownBoxes : { ShownSelectedBoxes, ShownHoveredBoxes })
	{
		for (const Geometry::FOrientedBox3d& Box : ShownBoxes)
		{
			PackedBoxTexels.Emplace(FVector3f(Box.Center() - Origin), static_cast<float>(Box.Extents.X));
			PackedBoxTexels.Emplace(FVector3f(Box.AxisX()), static_cast<float>(Box.Extents.Y));
			PackedBoxTexels.Emplace(FVector3f(Box.AxisY()), static_cast<float>(Box.Extents.Z));
		}
	}

	if ((PackedBoxTexels == HighlightBoxTexels) && (Origin == HighlightOrigin) && (ShownSelectedBoxes.Num() == HighlightSelectedBoxCount))
	{
		return;
	}

	Swap(HighlightBoxTexels, PackedBoxTexels);
	HighlightOrigin = Origin;
	HighlightSelectedBoxCount = ShownSelectedBoxes.Num();

	// The render thread reads the texels after this returns, so it gets its own copy, freed once uploaded.
	const int32 TexelCount = HighlightBoxTexels.Num();
	FVector4f* const UploadTexels = new FVector4f[TexelCount];
	FMemory::Memcpy(UploadTexels, HighlightBoxTexels.GetData(), TexelCount * sizeof(FVector4f));

	const FUpdateTextureRegion2D* const UploadRegion = new FUpdateTextureRegion2D(0, 0, 0, 0, TexelCount, 1);

	HighlightBoxTexture->UpdateTextureRegions(0, 1, UploadRegion, TexelCount * sizeof(FVector4f), sizeof(FVector4f), reinterpret_cast<uint8*>(UploadTexels),
		[](uint8* InSrcData, const FUpdateTextureRegion2D* InRegions)
		{
			delete[] reinterpret_cast<FVector4f*>(InSrcData);
			delete InRegions;
		});

	HighlightMaterial->SetScalarParameterValue(HighlightBoxCountParameterName, static_cast<float>(ShownSelectedBoxes.Num() + ShownHoveredBoxes.Num()));
	HighlightMaterial->SetScalarParameterValue(HighlightSelectedBoxCountParameterName, static_cast<float>(HighlightSelectedBoxCount));
	HighlightMaterial->SetDoubleVectorParameterValue(HighlightOriginParameterName, FVector4(Origin, 0.0));
}

void FIsolationShading::ClearHighlightRegions()
{
	if (!HighlightMaterial || HighlightBoxTexels.IsEmpty())
	{
		return;
	}

	HighlightBoxTexels.Reset();
	HighlightMaterial->SetScalarParameterValue(MeshPartitionIsolationShadingLocals::HighlightBoxCountParameterName, 0.0f);
}

void FIsolationShading::CreateHighlightResources()
{
	using namespace MeshPartitionIsolationShadingLocals;

	// Unnamed: a fixed name would overwrite the previous tool's texture in place while it awaits GC.
	UTexture2D* const BoxTexture = UTexture2D::CreateTransient(MaxHighlightBoxes * TexelsPerHighlightBox, 1, PF_A32B32G32R32F);
	BoxTexture->Filter = TF_Nearest;
	BoxTexture->SRGB = false;
	BoxTexture->NeverStream = true;
	BoxTexture->UpdateResource();
	HighlightBoxTexture.Reset(BoxTexture);

	for (const FHighlightParameter& Parameter : HighlightParameters)
	{
		FMaterialParameterMetadata ParameterValue;

		if (!IsolationMaterial->GetParameterValue(Parameter.Type, FMemoryImageMaterialParameterInfo(Parameter.Name), ParameterValue))
		{
			UE_LOGF(LogMegaMeshModelingToolset, Warning, "FIsolationShading: %ls has no %ls Parameter named %ls; the highlight won't show correctly.",
				*IsolationMaterial->GetPathName(), Parameter.TypeName, Parameter.Name);
		}
	}

	UMaterialInstanceDynamic* const Material = UMaterialInstanceDynamic::Create(IsolationMaterial.Get(), GetTransientPackage());
	Material->SetTextureParameterValue(HighlightBoxesParameterName, BoxTexture);
	HighlightMaterial.Reset(Material);

	ViewExtension->SetHighlightMaterial(Material);
}

void FIsolationShading::Reset()
{
	ViewExtension.Reset();
	HighlightMaterial.Reset();
	HighlightBoxTexture.Reset();
	HighlightBoxTexels.Empty();
	PackedBoxTexels.Empty();
	HighlightSelectedBoxCount = 0;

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
