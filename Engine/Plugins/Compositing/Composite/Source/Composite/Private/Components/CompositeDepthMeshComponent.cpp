// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/CompositeDepthMeshComponent.h"

#include "CompositeMediaProfileSource.h"
#include "CompositeModule.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/UE5ReleaseStreamObjectVersion.h"

#if WITH_EDITOR
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetUtils/CreateStaticMeshUtil.h"
#include "CompositeDepthGridLayout.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Misc/TransactionObjectEvent.h"
#endif

#define LOCTEXT_NAMESPACE "CompositingUtilities"

namespace UE
{
	namespace Composite
	{
		namespace Private
		{
			static FLazyName CompositeDepthTextureName(TEXT("CompositeDepthTexture"));
			static FLazyName CompositeScaleFactorName(TEXT("ScaleFactor"));

			static const TCHAR* DefaultDepthMeshAssetPath = TEXT("/Composite/Meshes/SM_DepthGrid_960_540.SM_DepthGrid_960_540");

			/**
			 * Cell counts of the mesh at DefaultDepthMeshAssetPath. Keep the two in sync: generation treats this
			 * resolution as already shipped, so if they drift it hands back a mesh built for another layout and
			 * IsGridMeshUpToDate() reports it stale forever.
			 */
			static const FIntVector2 DefaultGridResolution{1920 / 2, 1080 / 2};

			UStaticMesh* LoadDefaultDepthMesh()
			{
				UStaticMesh* DefaultMesh = LoadObject<UStaticMesh>(nullptr, DefaultDepthMeshAssetPath);
				ensureMsgf(DefaultMesh, TEXT("Failed to load default composite depth mesh at %s"), DefaultDepthMeshAssetPath);

				return DefaultMesh;
			}

#if WITH_EDITOR
			/** Prefix of a generated pixel-center aligned grid. */
			static const TCHAR* GridAssetPrefix = TEXT("SM_DepthGrid_");

			/** Prefix of the uniform lattices generated before pixel-center alignment. */
			static const TCHAR* LegacyGridAssetPrefix = TEXT("SM_Grid_");

			/**
			 * Asset name for a grid resolution, shared by generation and the staleness check so a mesh's name
			 * identifies the layout it was built for. Named after the clamped cell counts, the ones the geometry is
			 * actually built from, so a non-positive resolution cannot name a layout the mesh does not have and then
			 * read as up to date forever. The prefix separates the pixel-center aligned layout from legacy uniform
			 * grids, which generation would load instead of rebuilding.
			 */
			FString MakeAssetName(const FIntVector2& InGridResolution)
			{
				const FIntVector2 NumCells = DepthGrid::GetClampedCellCounts(InGridResolution);

				return FString::Printf(TEXT("%s%d_%d"), GridAssetPrefix, NumCells.X, NumCells.Y);
			}

			FString GetAssetPath(const UCompositeDepthMeshComponent& InCompositeDepthMesh)
			{
				return TEXT("/Game/_Composure/Generated/") + MakeAssetName(InCompositeDepthMesh.GridResolution);
			}

			UStaticMesh* CreateStaticMeshAsset(UE::Geometry::FDynamicMesh3* Mesh, const FString& AssetPath)
			{
				UStaticMesh* NewStaticMesh = nullptr;

				UE::AssetUtils::FStaticMeshAssetOptions AssetOptions;

				AssetOptions.NewAssetPath = AssetPath;
				AssetOptions.NumSourceModels = 1;

				AssetOptions.bEnableRecomputeNormals = false;
				AssetOptions.bEnableRecomputeTangents = false;
				AssetOptions.bGenerateNaniteEnabledMesh = false;
				AssetOptions.NaniteSettings.FallbackPercentTriangles = 1.0;

				AssetOptions.bCreatePhysicsBody = true;
				AssetOptions.CollisionType = ECollisionTraceFlag::CTF_UseComplexAsSimple;

				AssetOptions.SourceMeshes.DynamicMeshes.Add(Mesh);

				UE::AssetUtils::FStaticMeshResults ResultData;
				UE::AssetUtils::ECreateStaticMeshResult AssetResult = UE::AssetUtils::CreateStaticMeshAsset(AssetOptions, ResultData);

				if (AssetResult == UE::AssetUtils::ECreateStaticMeshResult::Ok)
				{
					NewStaticMesh = ResultData.StaticMesh;
					NewStaticMesh->MarkPackageDirty();
					FAssetRegistryModule::AssetCreated(NewStaticMesh);
				}

				return NewStaticMesh;
			}
#endif
		}
	}
}

UCompositeDepthMeshComponent::UCompositeDepthMeshComponent(const FObjectInitializer& ObjectInitializer)
	: UStaticMeshComponent(ObjectInitializer)
	, GridResolution{UE::Composite::Private::DefaultGridResolution}
	, DepthTexture{}
{
	struct FConstructorStatics
	{
		ConstructorHelpers::FObjectFinder<UMaterialInterface> DefaultDepthMaterial;
		FConstructorStatics()
			: DefaultDepthMaterial(TEXT("/Composite/Materials/M_CompositeDepthMesh_Lit_Masked.M_CompositeDepthMesh_Lit_Masked"))
		{
		}
	};

	static FConstructorStatics ConstructorStatics;
	if (ensure(ConstructorStatics.DefaultDepthMaterial.Object != nullptr))
	{
		SetMaterial(0, ConstructorStatics.DefaultDepthMaterial.Object);
	}

	SetEnableGravity(false);
	SetGenerateOverlapEvents(false);
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetCastShadow(false);
	SetEvaluateWorldPositionOffset(true);
}

void UCompositeDepthMeshComponent::PostLoad()
{
	Super::PostLoad();

	if (!IsTemplate())
	{
		const bool bLegacyPreCDOFix = GetLinkerCustomVersion(FUE5ReleaseStreamObjectVersion::GUID)
			< FUE5ReleaseStreamObjectVersion::CompositeDepthMeshDefaultRemovedFromCDO;

		if (bLegacyPreCDOFix && GetStaticMesh() == nullptr)
		{
			if (UStaticMesh* DefaultMesh = UE::Composite::Private::LoadDefaultDepthMesh())
			{
				SetStaticMesh(DefaultMesh);
			}
		}
	}

	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		UpdateMaterial();
		UE::Composite::MediaProfileSource::RefreshOpenSources(this);
	}
}

void UCompositeDepthMeshComponent::GetActiveMediaProfileTextures(TArray<UTexture*>& OutTextures) const
{
	if (DepthTexture != nullptr)
	{
		OutTextures.Add(DepthTexture);
	}
}

void UCompositeDepthMeshComponent::BeginDestroy()
{
	UE::Composite::MediaProfileSource::TryClose(this);

	Super::BeginDestroy();
}

void UCompositeDepthMeshComponent::OnComponentCreated()
{
	Super::OnComponentCreated();

	if (IsTemplate())
	{
		return;
	}

	if (GetStaticMesh() != nullptr)
	{
		// Respect an explicit override from a Blueprint subclass or external caller.
		return;
	}

	if (UStaticMesh* DefaultMesh = UE::Composite::Private::LoadDefaultDepthMesh())
	{
		SetStaticMesh(DefaultMesh);
	}
}

void UCompositeDepthMeshComponent::OnRegister()
{
	Super::OnRegister();

	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		UpdateMaterial();
	}
}

void UCompositeDepthMeshComponent::OnUnregister()
{
	Super::OnUnregister();
}

FBoxSphereBounds UCompositeDepthMeshComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	const FVector Origin = LocalToWorld.TransformPosition(FVector::ZeroVector);
	return FBoxSphereBounds(FBox::BuildAABB(Origin, FVector::One() * UE_LARGE_HALF_WORLD_MAX));
}

void UCompositeDepthMeshComponent::SetDepthTexture(UTexture* InValue)
{
	DepthTexture = InValue;
	UE::Composite::MediaProfileSource::RefreshOpenSources(this);
	UpdateMaterial();
}

void UCompositeDepthMeshComponent::SetScaleFactor(float InValue)
{
	ScaleFactor = InValue;
	UpdateMaterial();
}

void UCompositeDepthMeshComponent::UpdateMaterial()
{
	UMaterialInterface* MaterialInterface = GetMaterial(0);
	if (!IsValid(MaterialInterface))
	{
		return;
	}

	TArray<FMaterialParameterInfo> ParameterInfo;
	TArray<FGuid> ParameterIds;
	MaterialInterface->GetAllTextureParameterInfo(ParameterInfo, ParameterIds);

	// Avoid conversion to MID if parameter doesn't exist
	const bool bHasTextureParameter = ParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParamInfo)
		{
			return ParamInfo.Name.IsEqual(UE::Composite::Private::CompositeDepthTextureName);
		}
	);

	if (bHasTextureParameter)
	{
		UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(MaterialInterface);
		if (!MID)
		{
			MID = CreateAndSetMaterialInstanceDynamic(0);
		}

		if (ensureMsgf(MID, TEXT("Expected a material instance dynamic")))
		{
			MID->SetTextureParameterValue(UE::Composite::Private::CompositeDepthTextureName, DepthTexture);
			MID->SetScalarParameterValue(UE::Composite::Private::CompositeScaleFactorName, ScaleFactor);
		}
	}
}

#if WITH_EDITOR
void UCompositeDepthMeshComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// A GridResolution edit deliberately does not rebuild the mesh: generation writes a million-triangle
	// asset, too slow for every spinbox edit. GenerateGridMesh() is the explicit trigger.

	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(ThisClass, DepthTexture))
	{
		UE::Composite::MediaProfileSource::RefreshOpenSources(this);
	}

	// To be safe, we update the material on any mesh change
	UpdateMaterial();
}

void UCompositeDepthMeshComponent::PostTransacted(const FTransactionObjectEvent& InTransactionEvent)
{
	Super::PostTransacted(InTransactionEvent);

	if (InTransactionEvent.HasPropertyChanges())
	{
		if (InTransactionEvent.GetEventType() == ETransactionObjectEventType::UndoRedo
			&& InTransactionEvent.GetChangedProperties().Contains(GET_MEMBER_NAME_CHECKED(ThisClass, DepthTexture)))
		{
			UE::Composite::MediaProfileSource::RefreshOpenSources(this);
		}

		UpdateMaterial();
	}
}

bool UCompositeDepthMeshComponent::IsGridMeshUpToDate() const
{
	using namespace UE::Composite::Private;

	const UStaticMesh* AssignedMesh = GetStaticMesh();
	if (AssignedMesh == nullptr)
	{
		return false;
	}

	const FString MeshName = AssignedMesh->GetName();
	if (MeshName == MakeAssetName(GridResolution))
	{
		return true;
	}

	// Only a grid is claimed to be stale. Anything else is an intentional override, whose layout this
	// component has no say over, so reporting it would be a warning the user cannot act on.
	return !MeshName.StartsWith(GridAssetPrefix) && !MeshName.StartsWith(LegacyGridAssetPrefix);
}

bool UCompositeDepthMeshComponent::GenerateGridMesh()
{
	using namespace UE::Composite::Private;

	UStaticMesh* NewStaticMesh = nullptr;

	if (GridResolution == DefaultGridResolution)
	{
		// The plugin ships this layout, so generating would only duplicate it into the project.
		NewStaticMesh = LoadDefaultDepthMesh();
	}
	else
	{
		const FString AssetPath = GetAssetPath(*this);

		// Do we already have this mesh?
		NewStaticMesh = Cast<UStaticMesh>(StaticLoadObject(UStaticMesh::StaticClass(), nullptr, *AssetPath));

		if (!IsValid(NewStaticMesh))
		{
			using namespace UE::Composite::DepthGrid;

			UE::Geometry::FDynamicMesh3 GridMesh;
			if (!BuildGridMesh(GridResolution, GridMesh))
			{
				UE_LOG(LogComposite, Warning,
					TEXT("Depth grid resolution %dx%d needs %lld vertices, over the %lld the editor can build. Lower GridResolution."),
					GridResolution.X, GridResolution.Y, GetTotalVertexCount(GridResolution), MaxNumVertices);

				return false;
			}

			NewStaticMesh = CreateStaticMeshAsset(&GridMesh, AssetPath);
		}
	}

	if (!IsValid(NewStaticMesh))
	{
		// Keep whatever is assigned rather than clearing it, so a failure is recoverable.
		UE_LOG(LogComposite, Warning, TEXT("Failed to obtain a depth grid mesh for resolution %dx%d"),
			GridResolution.X, GridResolution.Y);

		return false;
	}

	// The details panel button opens a transaction but does not mark the component itself.
	Modify();

	SetStaticMesh(NewStaticMesh);

	return true;
}
#endif

#undef LOCTEXT_NAMESPACE
