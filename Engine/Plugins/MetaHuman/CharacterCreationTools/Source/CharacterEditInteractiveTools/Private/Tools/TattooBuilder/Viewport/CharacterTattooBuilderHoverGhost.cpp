// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Viewport/CharacterTattooBuilderHoverGhost.h"

#include "Components/SkinnedMeshComponent.h"
#include "DynamicMeshBuilder.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "ToolContextInterfaces.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/Viewport/CharacterTattooBuilderGizmo.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogCharacterTattooBuilderHoverGhost, Log, All);

namespace UE::CharacterEditInteractiveTools::Tattoo::Private
{
	/** Defined in CharacterTattooBuilderGizmo.cpp. */
	bool MakePosedStampFrame(TNotNull<const UCharacterEditTattooBuilderTool*> InModel, const FCharacterTattooBuilderLayer& InLayer, FCharacterTattooBuilderGizmo::FFrame& OutFrame);

	/** Material parameters of M_TattooBuilderHoverGhost; a custom ghost material must use the same names. */
	namespace GhostParameters
	{
		static const FName Artwork = TEXT("Artwork");
		static const FName Opacity = TEXT("Opacity");
		static const FName ProjectorMode = TEXT("ProjectorMode");
		static const FName ProjectorCenter = TEXT("ProjectorCenter");
		static const FName ProjectorRight = TEXT("ProjectorRight");
		static const FName ProjectorUp = TEXT("ProjectorUp");
		static const FName ProjectorNormal = TEXT("ProjectorNormal");
		static const FName ProjectorSize = TEXT("ProjectorSize");
		static const FName MinFacing = TEXT("MinFacing");
	}

	static const FName ProjectorModeName = TEXT("Projector");

	/** How long a hovered artwork's mips stay forced resident after the last hover sample (renewed every sample). */
	static constexpr float GhostResidentSeconds = 5.f;

	/** Smoothstep facing fade from MinFacing to MinFacing + .2. */
	static float FacingFade(float InFacing, float InMinFacing)
	{
		return FMath::SmoothStep(InMinFacing, InMinFacing + 0.2f, InFacing);
	}

	/** A ready mesh remains visible only while artwork, size, rotation, depth, and facing match. */
	struct FGhostSignature
	{
		TWeakObjectPtr<UTexture2D> Artwork;
		FVector2D SizeCm = FVector2D::ZeroVector;
		float RotationDegrees = 0.f;
		float DepthCm = 0.f;
		float MinFacing = 0.f;

		static FGhostSignature Make(const FCharacterTattooBuilderLayer& InLayer)
		{
			FGhostSignature Signature;
			Signature.Artwork = InLayer.Artwork;
			Signature.SizeCm = InLayer.Stamp.SizeCm;
			Signature.RotationDegrees = InLayer.Stamp.RotationDegrees;
			Signature.DepthCm = InLayer.Stamp.DepthCm;
			Signature.MinFacing = InLayer.Stamp.MinFacing;
			return Signature;
		}
		bool operator==(const FGhostSignature& InOther) const
		{
			return Artwork == InOther.Artwork && SizeCm.Equals(InOther.SizeCm, 1.e-6) && FMath::IsNearlyEqual(RotationDegrees, InOther.RotationDegrees, 1.e-4f)
				&& FMath::IsNearlyEqual(DepthCm, InOther.DepthCm, 1.e-5f) && FMath::IsNearlyEqual(MinFacing, InOther.MinFacing, 1.e-5f);
		}
	};
}

const FName FCharacterTattooBuilderHoverGhost::PreviewSlot = TEXT("Hover");

struct FCharacterTattooBuilderHoverGhost::FImpl
{
	TWeakObjectPtr<UCharacterEditTattooBuilderTool> Model;
	TStrongObjectPtr<UMaterialInstanceDynamic> Material;
	TWeakObjectPtr<UMaterialInterface> MaterialParent;
	bool bWarnedNoMaterial = false;

	/** Patch mode. */
	UCharacterEditTattooBuilderTool::FStampPreviewMesh Mesh;
	bool bHasMesh = false;
	UE::CharacterEditInteractiveTools::Tattoo::Private::FGhostSignature Signature;
	/** Key of the mesh dropped on an incompatible change: the slot may still return it until the newer projection lands. */
	FString StaleKey;
	float MinFacing = 0.25f;
	/** Outward normal of the stamp frame and the configured lift (a mesh lifted along inverted normals is moved back out). */
	FVector FrameNormal = FVector::ZeroVector;
	float SurfaceOffsetCm = 0.f;

	/** Projector mode. */
	TMap<TWeakObjectPtr<USkinnedMeshComponent>, TWeakObjectPtr<UMaterialInterface>> SavedOverlays;
	bool bProjectorVisible = false;

	bool bPatchMode = true;

	UMaterialInstanceDynamic* GetMaterial(TNotNull<const UCharacterTattooBuilderConfig*> InConfig)
	{
		UMaterialInterface* Parent = InConfig->Viewport.HoverGhostMaterial.LoadSynchronous();
		if (!Parent)
		{
			// Until the host's config names the ghost material, use the plugin's own.
			static const TCHAR* const DefaultGhostMaterial = TEXT("/CharacterCreationTools/TattooBuilder/M_TattooBuilderHoverGhost.M_TattooBuilderHoverGhost");
			Parent = LoadObject<UMaterialInterface>(nullptr, DefaultGhostMaterial, nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (!Parent && !bWarnedNoMaterial)
			{
				bWarnedNoMaterial = true;
				UE_LOGF(LogCharacterTattooBuilderHoverGhost, Warning, "No hover ghost material: Viewport.HoverGhostMaterial is unset and '%ls' is missing; the ghost is hidden.",
					DefaultGhostMaterial);
			}
		}
		if (!Parent)
		{
			Material.Reset();
			return nullptr;
		}
		if (!Material.IsValid() || MaterialParent.Get() != Parent)
		{
			Material.Reset(UMaterialInstanceDynamic::Create(Parent, GetTransientPackage()));
			MaterialParent = Parent;
		}
		return Material.Get();
	}

	void RestoreOverlays()
	{
		for (const TPair<TWeakObjectPtr<USkinnedMeshComponent>, TWeakObjectPtr<UMaterialInterface>>& Pair : SavedOverlays)
		{
			if (USkinnedMeshComponent* Component = Pair.Key.Get())
			{
				Component->SetOverlayMaterial(Pair.Value.Get());
			}
		}
		SavedOverlays.Reset();
		bProjectorVisible = false;
	}

	void UpdatePatch(TNotNull<UCharacterEditTattooBuilderTool*> InModel, const FCharacterTattooBuilderLayer& InLayer)
	{
		using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

		const FGhostSignature NewSignature = FGhostSignature::Make(InLayer);
		if (!(NewSignature == Signature))
		{
			// Artwork/size/rotation changed: the shown mesh no longer matches the stamp under the cursor.
			if (bHasMesh)
			{
				StaleKey = Mesh.Key;
			}
			bHasMesh = false;
			Signature = NewSignature;
		}
		MinFacing = InLayer.Stamp.MinFacing;

		UCharacterEditTattooBuilderTool::FStampPreviewMesh Ready;
		if (InModel->GetStampPreviewMesh(FCharacterTattooBuilderHoverGhost::PreviewSlot, InLayer, Ready))
		{
			if (bHasMesh || StaleKey.IsEmpty() || Ready.Key != StaleKey)
			{
				Mesh = MoveTemp(Ready);
				bHasMesh = Mesh.Positions.Num() >= 3;
				StaleKey.Reset();
			}
		}
		else if (!InModel->GetLastPreviewError(FCharacterTattooBuilderHoverGhost::PreviewSlot).IsEmpty())
		{
			// The newest projection failed (budget, off the skin): hide rather than show an old position.
			bHasMesh = false;
		}
	}

	/** The posed projector frame of InLayer as material parameters (both modes: the artwork UV is computed per pixel from it). */
	static bool SetProjectorParameters(TNotNull<UCharacterEditTattooBuilderTool*> InModel, const FCharacterTattooBuilderLayer& InLayer, TNotNull<UMaterialInstanceDynamic*> InMaterial,
		FVector* OutNormal = nullptr)
	{
		using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

		FCharacterTattooBuilderGizmo::FFrame Frame;
		if (!MakePosedStampFrame(InModel, InLayer, Frame))
		{
			return false;
		}
		if (OutNormal)
		{
			*OutNormal = Frame.Normal;
		}
		InMaterial->SetVectorParameterValue(GhostParameters::ProjectorCenter, FLinearColor(FVector3f(Frame.Center)));
		InMaterial->SetVectorParameterValue(GhostParameters::ProjectorRight, FLinearColor(FVector3f(Frame.Right)));
		InMaterial->SetVectorParameterValue(GhostParameters::ProjectorUp, FLinearColor(FVector3f(Frame.Up)));
		InMaterial->SetVectorParameterValue(GhostParameters::ProjectorNormal, FLinearColor(FVector3f(Frame.Normal)));
		InMaterial->SetVectorParameterValue(GhostParameters::ProjectorSize, FLinearColor(float(InLayer.Stamp.SizeCm.X), float(InLayer.Stamp.SizeCm.Y), InLayer.Stamp.DepthCm, 0.f));
		InMaterial->SetScalarParameterValue(GhostParameters::MinFacing, InLayer.Stamp.MinFacing);
		return true;
	}

	void UpdateProjector(TNotNull<UCharacterEditTattooBuilderTool*> InModel, const FCharacterTattooBuilderLayer& InLayer, TArrayView<const TWeakObjectPtr<USkinnedMeshComponent>> InSkinComponents,
		TNotNull<UMaterialInstanceDynamic*> InMaterial)
	{
		using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

		InMaterial->SetScalarParameterValue(GhostParameters::ProjectorMode, 1.f);
		if (!SetProjectorParameters(InModel, InLayer, InMaterial))
		{
			RestoreOverlays();
			return;
		}

		// Restore components removed from the current skin set; otherwise the projector survives body/component changes.
		for (auto It = SavedOverlays.CreateIterator(); It; ++It)
		{
			bool bStillPresent = false;
			for (const TWeakObjectPtr<USkinnedMeshComponent>& WeakComponent : InSkinComponents)
			{
				if (WeakComponent == It.Key())
				{
					bStillPresent = true;
					break;
				}
			}
			if (!bStillPresent)
			{
				if (USkinnedMeshComponent* Component = It.Key().Get(); Component && Component->GetOverlayMaterial() == InMaterial)
				{
					Component->SetOverlayMaterial(It.Value().Get());
				}
				It.RemoveCurrent();
			}
		}

		bool bAny = false;
		for (const TWeakObjectPtr<USkinnedMeshComponent>& WeakComponent : InSkinComponents)
		{
			USkinnedMeshComponent* Component = WeakComponent.Get();
			if (!Component)
			{
				continue;
			}
			if (!SavedOverlays.Contains(WeakComponent))
			{
				SavedOverlays.Add(WeakComponent, Component->GetOverlayMaterial());
			}
			if (Component->GetOverlayMaterial() != InMaterial)
			{
				Component->SetOverlayMaterial(InMaterial);
			}
			bAny = true;
		}
		bProjectorVisible = bAny;
	}
};

FCharacterTattooBuilderHoverGhost::FCharacterTattooBuilderHoverGhost(TNotNull<UCharacterEditTattooBuilderTool*> InModel)
	: Impl(MakePimpl<FImpl>())
{
	Impl->Model = InModel;
}

FCharacterTattooBuilderHoverGhost::~FCharacterTattooBuilderHoverGhost()
{
	Impl->RestoreOverlays();
}

void FCharacterTattooBuilderHoverGhost::Update(const FCharacterTattooBuilderLayer& InStampLayer, TArrayView<const TWeakObjectPtr<USkinnedMeshComponent>> InSkinComponents)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

	UCharacterEditTattooBuilderTool* Model = Impl->Model.Get();
	const UCharacterTattooBuilderConfig* Config = Model ? Model->GetConfig() : nullptr;
	if (!Config || InStampLayer.Kind != ECharacterTattooBuilderLayerKind::Stamp || !InStampLayer.Artwork)
	{
		Clear();
		return;
	}

	const bool bPatchMode = Config->Quality.HoverGhostMode != ProjectorModeName;
	if (bPatchMode != Impl->bPatchMode)
	{
		Clear();
		Impl->bPatchMode = bPatchMode;
	}

	// The ghost is the artwork's only user the texture streamer doesn't see (a PDI mesh / an overlay parameter): keep its mips in.
	InStampLayer.Artwork->SetForceMipLevelsToBeResident(GhostResidentSeconds);

	UMaterialInstanceDynamic* Material = Impl->GetMaterial(Config);
	if (Material)
	{
		Material->SetTextureParameterValue(GhostParameters::Artwork, InStampLayer.Artwork);
		Material->SetScalarParameterValue(GhostParameters::Opacity, Config->Viewport.HoverGhostOpacity * InStampLayer.Opacity);
		Material->SetScalarParameterValue(GhostParameters::MinFacing, InStampLayer.Stamp.MinFacing);
	}

	if (bPatchMode)
	{
		if (Material)
		{
			// The editor-primitives pass that draws the PDI mesh delivers positions only (no UVs, colours or normals): the material
			// maps world positions through the stamp frame to the artwork UV, the mesh only carries the exact patch shape.
			Material->SetScalarParameterValue(GhostParameters::ProjectorMode, 0.f);
			FImpl::SetProjectorParameters(Model, InStampLayer, Material, &Impl->FrameNormal);
			Impl->SurfaceOffsetCm = Config->Viewport.GhostSurfaceOffsetCm;
		}
		Impl->UpdatePatch(Model, InStampLayer);
	}
	else if (Material)
	{
		Impl->UpdateProjector(Model, InStampLayer, InSkinComponents, Material);
	}
}

void FCharacterTattooBuilderHoverGhost::Clear()
{
	Impl->bHasMesh = false;
	Impl->Mesh = UCharacterEditTattooBuilderTool::FStampPreviewMesh();
	Impl->StaleKey.Reset();
	Impl->Signature = UE::CharacterEditInteractiveTools::Tattoo::Private::FGhostSignature();
	Impl->RestoreOverlays();
}

void FCharacterTattooBuilderHoverGhost::Render(IToolsContextRenderAPI* InRenderAPI)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

	FPrimitiveDrawInterface* PDI = InRenderAPI ? InRenderAPI->GetPrimitiveDrawInterface() : nullptr;
	const FSceneView* View = InRenderAPI ? InRenderAPI->GetSceneView() : nullptr;
	// Never in the hit-proxy pass: the ghost would cover the skin's proxy and the visibility gate would refuse the click it previews.
	if (!Impl->bPatchMode || !Impl->bHasMesh || !PDI || !View || !Impl->Material.IsValid() || PDI->IsHitTesting())
	{
		return;
	}

	const UCharacterEditTattooBuilderTool::FStampPreviewMesh& Mesh = Impl->Mesh;
	const int32 NumVertices = Mesh.Positions.Num() - Mesh.Positions.Num() % 3;
	FDynamicMeshBuilder Builder(View->GetFeatureLevel());
	Builder.ReserveVertices(NumVertices);
	Builder.ReserveTriangles(NumVertices / 3);
	for (int32 Index = 0; Index < NumVertices; ++Index)
	{
		const FVector3f Normal = Mesh.Normals.IsValidIndex(Index) ? Mesh.Normals[Index] : FVector3f::UnitZ();
		FVector3f Position = Mesh.Positions[Index];
		if (FVector3f::DotProduct(Normal, FVector3f(Impl->FrameNormal)) < 0.f)
		{
			Position -= Normal * (2.f * Impl->SurfaceOffsetCm);
		}
		const FVector3f Tangent = (FMath::Abs(Normal.X) < 0.9f ? FVector3f::UnitX() : FVector3f::UnitY()).Cross(Normal).GetSafeNormal();
		const FVector2f UV = Mesh.ArtworkUVs.IsValidIndex(Index) ? Mesh.ArtworkUVs[Index] : FVector2f::ZeroVector;
		const float Fade = Mesh.Facing.IsValidIndex(Index) ? FacingFade(Mesh.Facing[Index], Impl->MinFacing) : 1.f;
		Builder.AddVertex(FDynamicMeshVertex(Position, Tangent, Normal, UV, FLinearColor(1.f, 1.f, 1.f, Fade).ToFColor(false)));
	}
	for (int32 Index = 0; Index + 2 < NumVertices; Index += 3)
	{
		Builder.AddTriangle(Index, Index + 1, Index + 2);
	}
	Builder.Draw(PDI, FMatrix::Identity, Impl->Material->GetRenderProxy(), SDPG_World, /*bDisableBackfaceCulling*/ true, /*bReceivesDecals*/ false);
}

bool FCharacterTattooBuilderHoverGhost::IsVisible() const
{
	return Impl->bPatchMode ? Impl->bHasMesh : Impl->bProjectorVisible;
}
