// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Bakes a material cache field from a flat surface, then loads, renders and cooks it, in a process without Engine.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "AssetRegistry/IAssetRegistry.h"
#include "Cooker/CookDirector.h"
#include "Cooker/DefaultCookHost.h"
#include "HAL/FileManager.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldFootprint.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "RenderCooker/MaterialCacheFieldBake.h"
#include "RenderCookerTestShaders.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "TestHarness.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Cook::Tests
{

// A root box 4 units wide, split twice into 4x4x4 unit cells, with a plane at z = 1.5 through the second layer and corners carrying UV = xy / 4.
struct FPlaneFieldSource
{
	static constexpr int32 Res = 4;
	static constexpr int32 LeafDepth = 2;
	static constexpr double PlaneZ = 1.5;

	FPlaneFieldSource()
	{
		const int32 CornersPerAxis = Res + 1;
		for (int32 Z = 0; Z < CornersPerAxis; ++Z)
		{
			for (int32 Y = 0; Y < CornersPerAxis; ++Y)
			{
				for (int32 X = 0; X < CornersPerAxis; ++X)
				{
					CornerValues.Add(FVector2f(float(X) / Res, float(Y) / Res));
				}
			}
		}

		for (int32 Y = 0; Y < Res; ++Y)
		{
			for (int32 X = 0; X < Res; ++X)
			{
				FMaterialCacheFieldSource::FLeaf& Leaf = Leaves.AddDefaulted_GetRef();
				Leaf.Depth = LeafDepth;
				Leaf.Cell[0] = X;
				Leaf.Cell[1] = Y;
				Leaf.Cell[2] = 1;
				for (int32 Corner = 0; Corner < 8; ++Corner)
				{
					const int32 CX = X + (Corner & 1);
					const int32 CY = Y + ((Corner >> 1) & 1);
					const int32 CZ = 1 + ((Corner >> 2) & 1);
					Leaf.Corners[Corner] = CX + CornersPerAxis * (CY + CornersPerAxis * CZ);
				}

				// Integrals of p and of the upper triangle of p p^T over the unit square [X, X+1] x [Y, Y+1] at PlaneZ
				const double MX = X + 0.5;
				const double MY = Y + 0.5;
				FMaterialCacheFieldSource::FMoments& Moments = Leaf.Moments;
				Moments.Area = 1.0;
				Moments.Sum[0] = MX;
				Moments.Sum[1] = MY;
				Moments.Sum[2] = PlaneZ;
				Moments.Scatter[0] = MX * MX + 1.0 / 12.0;
				Moments.Scatter[1] = MX * MY;
				Moments.Scatter[2] = MX * PlaneZ;
				Moments.Scatter[3] = MY * MY + 1.0 / 12.0;
				Moments.Scatter[4] = MY * PlaneZ;
				Moments.Scatter[5] = PlaneZ * PlaneZ;
			}
		}
	}

	FMaterialCacheFieldSource Get() const
	{
		FMaterialCacheFieldSource Source;
		Source.PMin = FVector3d::ZeroVector;
		Source.Scale = 1.0;
		Source.Res = Res;
		Source.Leaves = Leaves;
		Source.CornerValues = CornerValues;
		return Source;
	}

	TArray<FMaterialCacheFieldSource::FLeaf> Leaves;
	TArray<FVector2f> CornerValues;
};

// A project mounted at /RenderCookerMaterialCache/ and the directory its cooks write to.
struct FMaterialCacheTestProject
{
	FMaterialCacheTestProject()
	{
		FPackageName::RegisterMountPoint(MountPoint, ContentDir);
	}

	~FMaterialCacheTestProject()
	{
		FPackageName::UnRegisterMountPoint(MountPoint, ContentDir);
		IFileManager::Get().DeleteDirectory(*RootDir, false, true);
	}

	void SaveField(const TCHAR* Name, const FMaterialCacheFieldBakedData& Data)
	{
		UPackage* Package = CreatePackage(*(FString(MountPoint) + Name));
		UMaterialCacheField* Field = NewObject<UMaterialCacheField>(Package, Name, RF_Public | RF_Standalone);
		SetMaterialCacheFieldFromBake(*Field, Data);
		REQUIRE(Field->IsValid());

		const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		REQUIRE(UPackage::SavePackage(Package, Field, *Filename, SaveArgs));
		IAssetRegistry::GetChecked().ScanModifiedAssetFiles({ Filename });

		// The load below has to come from the file
		Field->ClearFlags(RF_Public | RF_Standalone);
		Field->MarkAsGarbage();
		Package->MarkAsGarbage();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

	UMaterialCacheField* LoadField(const TCHAR* Name) const
	{
		const FString PackageName = FString(MountPoint) + Name;
		UPackage* Package = LoadPackage(nullptr, *PackageName, LOAD_None);
		return Package ? FindObject<UMaterialCacheField>(Package, Name) : nullptr;
	}

	void Cook(const TCHAR* Name)
	{
		FDefaultCookHost Host;
		FCookDirector Cooker(Host);
		Cooker.Initialize(ECookMode::CookByTheBook, ECookInitializationFlags::None, CookedDir);
		FCookDirector::FCookByTheBookStartupOptions Options;
		Options.TargetPlatforms.Add(GetTestTargetPlatform());
		Options.CookMaps.Add(FString(MountPoint) + Name);
		Options.CookOptions = ECookByTheBookOptions::NoGameAlwaysCookPackages | ECookByTheBookOptions::NoAlwaysCookMaps
			| ECookByTheBookOptions::NoDefaultMaps | ECookByTheBookOptions::NoStartupPackages | ECookByTheBookOptions::NoInputPackages;
		InitializeCookGlobals();
		Cooker.StartCookByTheBook(Options);
		while (Cooker.IsCookByTheBookRunning())
		{
			Cooker.TickCookByTheBook(1.f);
		}
	}

	// Every cooked file of the package, the header and its bulk data
	TArray<uint8> LoadCooked(const TCHAR* Name) const
	{
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *CookedDir, *(FString(Name) + TEXT(".*")), true, false);
		TArray<uint8> Bytes;
		for (const FString& File : Files)
		{
			TArray<uint8> FileBytes;
			FFileHelper::LoadFileToArray(FileBytes, *File);
			Bytes.Append(FileBytes);
		}
		return Bytes;
	}

	static constexpr const TCHAR* MountPoint = TEXT("/RenderCookerMaterialCache/");
	const FString RootDir = MakeTestOutputDirectory();
	const FString ContentDir = RootDir / TEXT("Content/");
	const FString CookedDir = RootDir / TEXT("Cooked");
};

static bool Contains(TConstArrayView<uint8> Bytes, TConstArrayView<uint8> Part)
{
	for (int32 Index = 0; Index + Part.Num() <= Bytes.Num(); ++Index)
	{
		if (FMemory::Memcmp(&Bytes[Index], Part.GetData(), Part.Num()) == 0)
		{
			return true;
		}
	}
	return false;
}

static void CheckSameDesc(const FMaterialCacheFieldDesc& A, const FMaterialCacheFieldDesc& B)
{
	CHECK(A.Offset == B.Offset);
	CHECK(A.InvExtent == B.InvExtent);
	CHECK(A.CellGrid == B.CellGrid);
	CHECK(A.DenseResolution == B.DenseResolution);
	CHECK(A.bDensePadded == B.bDensePadded);
	CHECK(A.PayloadKind == B.PayloadKind);
	CHECK(A.Storage == B.Storage);
}

TEST_CASE("RenderCooker::MaterialCacheField::A baked field saves, loads, renders and cooks", "[RenderCooker]")
{
	const FPlaneFieldSource Plane;

	FMaterialCacheFieldBakeSettings Settings;
	EMaterialCacheFieldStorage ExpectedStorage = EMaterialCacheFieldStorage::Dense;
	SECTION("Dense")
	{
		Settings.bAllowSparse = false;
	}
	SECTION("Sparse")
	{
		// The dense volume is over budget, so only the leaf tree fits
		Settings.MaxAtlasBytes = 0;
		ExpectedStorage = EMaterialCacheFieldStorage::Sparse;
	}

	FMaterialCacheFieldBakedData Baked;
	REQUIRE(BuildMaterialCacheFieldData(Plane.Get(), Settings, Baked));
	REQUIRE(Baked.Desc.Storage == ExpectedStorage);
	REQUIRE(Baked.Desc.CellGrid.GetMin() > 0);
	if (!Baked.Guid.IsValid())
	{
		Baked.Guid = FGuid::NewGuid();
	}
	if (ExpectedStorage == EMaterialCacheFieldStorage::Dense)
	{
		CHECK(!Baked.Payload.IsEmpty());
	}
	else
	{
		CHECK(!Baked.LeafSlots.IsEmpty());
		CHECK(!Baked.LeafRecords.IsEmpty());
	}

	// The bake as the DDC stores it
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		Baked.Serialize(Writer);
		FMaterialCacheFieldBakedData Read;
		FMemoryReader Reader(Bytes);
		Read.Serialize(Reader);
		CHECK(Read.Guid == Baked.Guid);
		CheckSameDesc(Read.Desc, Baked.Desc);
		CHECK(Read.Payload == Baked.Payload);
		CHECK(Read.Moments.Num() == Baked.Moments.Num());
		CHECK(Read.MomentsBlocks.Num() == Baked.MomentsBlocks.Num());
		CHECK(Read.OccupancyMips == Baked.OccupancyMips);
		CHECK(Read.LeafSlots == Baked.LeafSlots);
		CHECK(Read.LeafRecords == Baked.LeafRecords);
	}

	FMaterialCacheTestProject Project;
	Project.SaveField(TEXT("Plane"), Baked);

	UMaterialCacheField* Loaded = Project.LoadField(TEXT("Plane"));
	REQUIRE(Loaded);
	CHECK(Loaded->IsValid());
	CHECK(Loaded->Guid == Baked.Guid);
	CheckSameDesc(Loaded->Desc, Baked.Desc);
	CHECK(Loaded->GetBlobBytes() > 0);
	CHECK(Loaded->GetFootprintNodeCount() > 0);

	TSharedPtr<const FMaterialCacheFieldData> RenderData = Loaded->CreateRenderData();
	REQUIRE(RenderData);
	CHECK(RenderData->Guid == Baked.Guid);
	CHECK(RenderData->Bulk);
	CHECK(GetMaterialCacheFieldWorldBounds(*RenderData).IsInside(FVector(2.0, 2.0, FPlaneFieldSource::PlaneZ)));

	// The whole box maps into the UV range the corners carry
	TArray<FMaterialCacheFieldFootprintRegion> Regions;
	CHECK(QueryMaterialCacheFieldFootprintRegions(*RenderData, FBox(FVector(0.0), FVector(FPlaneFieldSource::Res)), false, Regions));
	REQUIRE(!Regions.IsEmpty());
	for (const FMaterialCacheFieldFootprintRegion& Region : Regions)
	{
		CHECK(Region.UVRect.Min.X >= -UE_KINDA_SMALL_NUMBER);
		CHECK(Region.UVRect.Min.Y >= -UE_KINDA_SMALL_NUMBER);
		CHECK(Region.UVRect.Max.X <= 1.0f + UE_KINDA_SMALL_NUMBER);
		CHECK(Region.UVRect.Max.Y <= 1.0f + UE_KINDA_SMALL_NUMBER);
	}

	// The centre of the UV range lies on the plane
	TArray<FBox> WorldBoxes;
	CHECK(QueryMaterialCacheFieldFootprintLeaves(*RenderData, FVector2f(0.5f, 0.5f), WorldBoxes));
	REQUIRE(!WorldBoxes.IsEmpty());
	bool bOnPlane = false;
	for (const FBox& Box : WorldBoxes)
	{
		bOnPlane |= Box.Min.Z <= FPlaneFieldSource::PlaneZ && Box.Max.Z >= FPlaneFieldSource::PlaneZ;
	}
	CHECK(bOnPlane);

	Project.Cook(TEXT("Plane"));
	const TArray<uint8> Cooked = Project.LoadCooked(TEXT("Plane"));
	REQUIRE(!Cooked.IsEmpty());
	if (ExpectedStorage == EMaterialCacheFieldStorage::Dense)
	{
		CHECK(Contains(Cooked, TConstArrayView<uint8>(Baked.Payload.GetData(), FMath::Min(Baked.Payload.Num(), 64))));
	}
	else
	{
		CHECK(Contains(Cooked, TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Baked.LeafRecords.GetData()), FMath::Min<int32>(Baked.LeafRecords.Num() * sizeof(FUintVector4), 64))));
	}
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION
