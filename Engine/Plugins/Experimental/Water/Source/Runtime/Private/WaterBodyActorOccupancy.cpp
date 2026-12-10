// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WaterBodyActor.h"

#include "WaterBodyComponent.h"
#include "WaterInputsSubsystem.h"
#include "Engine/World.h"

#if WITH_EDITOR
#include "SceneManagement.h"
#include "TextureCompiler.h"
#include "Cooker/CookDependency.h"
#include "Cooker/CookEvents.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "Inputs/WaterOccupancyMask.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/Crc.h"
#include "RenderCooker/TextureBuildData.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/UnrealType.h"
#endif // WITH_EDITOR

#if WITH_EDITOR
namespace WaterBodyOccupancy
{
	static bool IsEnabled(const ITargetPlatform* TargetPlatform)
	{
		// Baking must also work in a headless cook, so do not use the RHI capability check in IsAtlasEnabled().
		static IConsoleVariable* AtlasEnabled = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Water.Atlas.Enable"));
		check(AtlasEnabled);
		if (TargetPlatform)
		{
			const TSharedPtr<IConsoleVariable> PlatformValue = AtlasEnabled->GetPlatformValueVariable(*TargetPlatform->IniPlatformName());
			return PlatformValue ? PlatformValue->GetBool() : AtlasEnabled->GetBool();
		}

		return AtlasEnabled->GetBool();
	}
}
#endif // WITH_EDITOR

void AWaterBody::UpdateOccupancy(bool bDeferRebuild)
{
	if (IsTemplate() || !GetWorld() || GetWorld()->IsBeingCleanedUp())
	{
		return;
	}

	OccupancyData.bNeedsRebuild = true;

#if WITH_EDITOR
	if (!bDeferRebuild && !GetWorld()->IsGameWorld())
	{
		RebuildOccupancy();
	}
#endif // WITH_EDITOR

	if (UWaterInputsSubsystem* Inputs = GetWorld()->GetSubsystem<UWaterInputsSubsystem>())
	{
		Inputs->DirtyRenderState(this);
	}
}

#if WITH_EDITOR
void AWaterBody::PreSave(FObjectPreSaveContext SaveContext)
{
	if (!IsTemplate() && (!OccupancyData.Texture || OccupancyData.bNeedsRebuild))
	{
		RebuildOccupancy(SaveContext.GetTargetPlatform());
	}

	Super::PreSave(SaveContext);
}

void AWaterBody::CollectSaveOverrides(FObjectCollectSaveOverridesContext SaveContext)
{
	Super::CollectSaveOverrides(SaveContext);

	if (SaveContext.IsCooking() && !WaterBodyOccupancy::IsEnabled(SaveContext.GetTargetPlatform()))
	{
		// Keep editor bakes intact, but omit both the bake data and the texture export from disabled cooks.
		FProperty* OccupancyProperty = FindFProperty<FProperty>(AWaterBody::StaticClass(), GET_MEMBER_NAME_CHECKED(AWaterBody, OccupancyData));
		check(OccupancyProperty);
		FObjectSaveOverride BodyOverride;
		BodyOverride.PropOverrides.Add({FFieldPath(OccupancyProperty), true});
		SaveContext.AddSaveOverride(this, MoveTemp(BodyOverride));

		if (OccupancyData.Texture)
		{
			FObjectSaveOverride TextureOverride;
			TextureOverride.bForceTransient = true;
			SaveContext.AddSaveOverride(OccupancyData.Texture, MoveTemp(TextureOverride));
		}
	}
}

void AWaterBody::OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& Context)
{
	Super::OnCookEvent(CookEvent, Context);

	if (CookEvent == UE::Cook::ECookEvent::PlatformCookDependencies && Context.IsCooking())
	{
		Context.AddSaveBuildDependency(UE::Cook::FCookDependency::ConsoleVariable(TEXT("r.Water.Atlas.Enable"), Context.GetTargetPlatform(), true));
	}
}

void AWaterBody::RebuildOccupancy(const ITargetPlatform* TargetPlatform)
{
	if (!WaterBodyOccupancy::IsEnabled(TargetPlatform))
	{
		return;
	}

	if (IsTemplate() || !WaterBodyComponent || !GetWorld() || GetWorld()->IsGameWorld() || GetWorld()->IsBeingCleanedUp())
	{
		return;
	}

	OccupancyData.bNeedsRebuild = true;
	CachedOccupancyDebugMip = -1;
	OccupancyDebugPixels.Reset();

	if (GetWaterBodyType() == EWaterBodyType::Transition)
	{
		return;
	}

	// Redoing deletion can leave the actor in the transaction buffer without its spline.
	if (!GetWaterSpline())
	{
		return;
	}

	UE::Geometry::FDynamicMesh3 Mesh;
	Mesh.EnableAttributes();
	Mesh.Attributes()->EnablePrimaryColors();
	Mesh.Attributes()->EnableTangents();

	if (!WaterBodyComponent->GenerateWaterBodyMesh(Mesh))
	{
		return;
	}

	const FVector Scale = WaterBodyComponent->GetComponentScale().GetAbs();
	const double LocalCellSize = FMath::Max(1.0f, OccupancyWorldCellSize) / FMath::Max(UE_SMALL_NUMBER, FMath::Max(Scale.X, Scale.Y));
	uint32 GeometryHash = FCrc::MemCrc32(&LocalCellSize, sizeof(LocalCellSize));
	for (int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		FVector3d Points[3];
		Mesh.GetTriVertices(TriangleID, Points[0], Points[1], Points[2]);
		GeometryHash = FCrc::MemCrc32(Points, sizeof(Points), GeometryHash);
	}

	if (OccupancyData.Texture && OccupancyData.Texture->GetPartial<FTextureBuildData>().Source.IsValid() && GeometryHash == OccupancyData.GeometryHash)
	{
		OccupancyData.bNeedsRebuild = false;
		return;
	}

	// Shoreline mesh generation approximates the spline to within 10 local units.
	FWaterOccupancyMaskData Data;
	if (!WaterOccupancyMask::Build(Mesh, LocalCellSize, 10.0, Data))
	{
		return;
	}

	// Old render proxies retain the previous bake until they retire. Never mutate a texture they may still sample.
	OccupancyData.Texture = NewObject<UTexture2D>(this, NAME_None, RF_Transactional);

	// Retain our max pyramid exactly; texture filtering, lossy compression and ordinary mip generation are inappropriate for occupancy.
	OccupancyData.Texture->PreEditChange(nullptr);
	OccupancyData.Texture->SRGB = false;
	OccupancyData.Texture->CompressionSettings = TC_Grayscale;
	OccupancyData.Texture->GetPartial<FTextureBuildData>().CompressionNone = true;
	OccupancyData.Texture->GetPartial<FTextureBuildData>().MipGenSettings = TMGS_LeaveExistingMips;
	OccupancyData.Texture->NeverStream = true;
	OccupancyData.Texture->LODGroup = TEXTUREGROUP_Pixels2D;
	OccupancyData.Texture->Filter = TF_Nearest;
	OccupancyData.Texture->GetPartial<FTextureBuildData>().Source.Init(Data.Resolution.X, Data.Resolution.Y, 1, Data.MipOffsets.Num(), TSF_G8, Data.Pixels.GetData());
	OccupancyData.Texture->PostEditChange();

	UTexture* Textures[] = {OccupancyData.Texture};
	FTextureCompilingManager::Get().FinishCompilation(Textures);

	OccupancyData.Origin = Data.Origin;
	OccupancyData.LocalCellSize = Data.CellSize;
	OccupancyData.Resolution = Data.Resolution;
	OccupancyData.GeometryHash = GeometryHash;
	OccupancyData.bNeedsRebuild = false;

	MarkPackageDirty();
}

void AWaterBody::DrawOccupancy(const FVector& ViewPosition, FPrimitiveDrawInterface* PDI) const
{
	if (OccupancyDebugMip < 0 || !WaterBodyOccupancy::IsEnabled(nullptr) || !OccupancyData.Texture || OccupancyData.bNeedsRebuild || !WaterBodyComponent)
	{
		return;
	}

	const int32 NumMips = OccupancyData.Texture->GetPartial<FTextureBuildData>().Source.GetNumMips();
	if (NumMips == 0)
	{
		return;
	}

	const int32 Mip = FMath::Min(OccupancyDebugMip, NumMips - 1);
	if (CachedOccupancyDebugMip != Mip)
	{
		if (!OccupancyData.Texture->GetPartial<FTextureBuildData>().Source.GetMipData(OccupancyDebugPixels, Mip))
		{
			return;
		}

		CachedOccupancyDebugMip = Mip;
	}

	const FIntPoint Size(FMath::Max(1, OccupancyData.Resolution.X >> Mip), FMath::Max(1, OccupancyData.Resolution.Y >> Mip));
	if (OccupancyDebugPixels.Num() != int64(Size.X) * Size.Y)
	{
		return;
	}

	const FTransform Transform = WaterBodyComponent->GetComponentTransform();
	const double CellSize = OccupancyData.LocalCellSize * static_cast<double>(static_cast<uint64>(1) << Mip);
	const FVector2D ViewCell = (FVector2D(Transform.InverseTransformPosition(ViewPosition)) - OccupancyData.Origin) / CellSize;

	// Limit debug work without silently changing the requested mip. Each viewport follows its own view.
	const int32 StartX = FMath::Clamp(FMath::FloorToInt(ViewCell.X) - 64, 0, FMath::Max(0, Size.X - 128));
	const int32 StartY = FMath::Clamp(FMath::FloorToInt(ViewCell.Y) - 64, 0, FMath::Max(0, Size.Y - 128));
	const double DebugZ = WaterBodyComponent->CalcBounds(Transform).GetBox().Max.Z + 30.0;

	for (int32 Y = StartY; Y < FMath::Min(StartY + 128, Size.Y); ++Y)
	{
		for (int32 X = StartX; X < FMath::Min(StartX + 128, Size.X); ++X)
		{
			const FVector2D Min = OccupancyData.Origin + FVector2D(X + 0.05, Y + 0.05) * CellSize;
			const FVector2D Max = OccupancyData.Origin + FVector2D(X + 0.95, Y + 0.95) * CellSize;
			FVector Corners[] = {FVector(Min.X, Min.Y, 0), FVector(Max.X, Min.Y, 0), FVector(Max.X, Max.Y, 0), FVector(Min.X, Max.Y, 0)};
			for (FVector& Corner : Corners)
			{
				Corner = Transform.TransformPosition(Corner);
				Corner.Z = DebugZ;
			}

			const FColor Color = OccupancyDebugPixels[Y * Size.X + X] ? FColor::Green : FColor::Red;
			for (int32 Edge = 0; Edge < 4; ++Edge)
			{
				PDI->DrawLine(Corners[Edge], Corners[(Edge + 1) % 4], Color, SDPG_World);
			}
		}
	}
}
#endif // WITH_EDITOR
