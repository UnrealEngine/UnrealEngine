// Copyright Epic Games, Inc. All Rights Reserved.

#include "BodySetupEnums.h"
#include "Containers/StringConv.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PerQualityLevelProperties.h"
#include "Rendering/NaniteResources.h"
#include "StaticMeshEditorSubsystem.h"
#include "StaticMeshToolset.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "ToolsetRegistry/Tests/TestAssetSandbox.h"
#include "ToolsetRegistry/AssetHelpers.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace StaticMeshToolsetTest
{
	constexpr const TCHAR* CubePath = TEXT("/Engine/BasicShapes/Cube");

	UStaticMesh* LoadCube()
	{
		return Cast<UStaticMesh>(StaticLoadObject(UStaticMesh::StaticClass(), nullptr, CubePath));
	}

	void AppendUInt32(TArray<uint8>& Bytes, uint32 Value)
	{
		Bytes.Add(static_cast<uint8>(Value & 0xFF));
		Bytes.Add(static_cast<uint8>((Value >> 8) & 0xFF));
		Bytes.Add(static_cast<uint8>((Value >> 16) & 0xFF));
		Bytes.Add(static_cast<uint8>((Value >> 24) & 0xFF));
	}

	void AppendFloat(TArray<uint8>& Bytes, float Value)
	{
		uint32 Bits = 0;
		FMemory::Memcpy(&Bits, &Value, sizeof(float));
		AppendUInt32(Bytes, Bits);
	}

	// Writes a minimal single-triangle Wavefront OBJ to disk and returns its path.
	FString WriteObjFile()
	{
		const FString Path = FPaths::CreateTempFilename(
			*FPaths::ProjectIntermediateDir(), TEXT("StaticMeshToolsetSpec-"), TEXT(".obj"));
		const FString Content = TEXT("v 0.0 0.0 0.0\nv 1.0 0.0 0.0\nv 0.0 1.0 0.0\nf 1 2 3\n");
		FFileHelper::SaveStringToFile(Content, *Path);
		return Path;
	}

	// Writes a minimal single-triangle binary glTF (.glb) to disk and returns its path.
	// FbxFactory rejects .glb, so this exercises ImportFile's glTF branch (which defers to the
	// engine's Interchange importer).
	FString WriteGlbFile()
	{
		TArray<uint8> Verts;
		const float Coords[9] = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f};
		for (float Coord : Coords)
		{
			AppendFloat(Verts, Coord);
		}

		const FString JsonStr = FString::Printf(TEXT(
			"{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0}],")
			TEXT("\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"mode\":4}]}],")
			TEXT("\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",")
			TEXT("\"min\":[0.0,0.0,0.0],\"max\":[1.0,1.0,0.0]}],")
			TEXT("\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":%d,\"target\":34962}],")
			TEXT("\"buffers\":[{\"byteLength\":%d}]}"),
			Verts.Num(), Verts.Num());

		FTCHARToUTF8 Utf8(*JsonStr);
		TArray<uint8> JsonChunk;
		JsonChunk.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		while (JsonChunk.Num() % 4 != 0)
		{
			JsonChunk.Add(' ');
		}

		TArray<uint8> BinChunk = Verts;
		while (BinChunk.Num() % 4 != 0)
		{
			BinChunk.Add(0);
		}

		const uint32 Total = 12 + 8 + JsonChunk.Num() + 8 + BinChunk.Num();

		TArray<uint8> Glb;
		Glb.Append(reinterpret_cast<const uint8*>("glTF"), 4);
		AppendUInt32(Glb, 2);
		AppendUInt32(Glb, Total);
		AppendUInt32(Glb, JsonChunk.Num());
		Glb.Append(reinterpret_cast<const uint8*>("JSON"), 4);
		Glb.Append(JsonChunk);
		AppendUInt32(Glb, BinChunk.Num());
		Glb.Append(reinterpret_cast<const uint8*>("BIN"), 3);
		Glb.Add(0);
		Glb.Append(BinChunk);

		const FString Path = FPaths::CreateTempFilename(
			*FPaths::ProjectIntermediateDir(), TEXT("StaticMeshToolsetSpec-"), TEXT(".glb"));
		FFileHelper::SaveArrayToFile(Glb, *Path);
		return Path;
	}

	class FStaticMeshAssetSandbox : public FTestAssetSandbox
	{
	public:
		FStaticMeshAssetSandbox() : FTestAssetSandbox(TEXT("StaticMeshToolsetSpecTemp")) {}

		/** Duplicates the engine Cube mesh into the sandbox, tracked for cleanup. */
		UStaticMesh* CreateMeshCopy()
		{
			UEditorAssetSubsystem* Eas = GEditor ? GEditor->GetEditorSubsystem<UEditorAssetSubsystem>() : nullptr;
			check(Eas);
			const FString DestPath = Folder() / UniqueName(TEXT("Cube"));
			UStaticMesh* Mesh = Cast<UStaticMesh>(Eas->DuplicateAsset(CubePath, DestPath));
			return Mesh;
		}

		/** Starts importing a file from disk under a name unique to this sandbox. */
		UAsyncImportResult* ImportFile(
			const FString& SourceFile, bool bImportMaterials = false, bool bImportTextures = false,
			bool bCombineMeshes = true)
		{
			return UStaticMeshToolset::ImportFile(
				Folder(), UniqueName(TEXT("Imported")), SourceFile, bImportMaterials, bImportTextures,
				bCombineMeshes);
		}
	};
}

BEGIN_DEFINE_SPEC(FStaticMeshToolsetSpec, "AIAssistant.Toolsets.EditorToolset.StaticMeshToolset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
	| EAutomationTestFlags::CriticalPriority)

	// Captures the error raised by a tool call, or empty if none was raised.
	FString CaptureError(TFunction<void()> Body)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(MoveTemp(Body));
		return ExceptionHandler.GetException();
	}

	// Imports SourceFile via Sandbox, waits for the import to complete (ImportFile is async), then
	// runs Body with the resulting imported objects (empty on failure) and the completed result.
	void ImportFileThen(
		const FString& SourceFile, TFunction<void(const TArray<UObject*>& Imported, UAsyncImportResult* Result)> Body,
		bool bImportMaterials = false, bool bImportTextures = false, bool bCombineMeshes = true)
	{
		TStrongObjectPtr<UAsyncImportResult> StrongResult(
			Sandbox->ImportFile(SourceFile, bImportMaterials, bImportTextures, bCombineMeshes));
		AddCommand(new FFunctionLatentCommand(
			[this, StrongResult, Body]() mutable -> bool
			{
				if (!StrongResult->bIsComplete)
				{
					return false;
				}
				TArray<UObject*> Imported;
				Imported.Reserve(StrongResult->Value.Num());
				for (const TObjectPtr<UObject>& Object : StrongResult->Value)
				{
					Imported.Add(Object);
				}
				Body(Imported, StrongResult.Get());
				return true;
			}));
	}

	// One sandbox for the whole run, so mesh deletion batches at AfterAll instead of costing a
	// UTransBuffer::Reset per test.
	TUniquePtr<StaticMeshToolsetTest::FStaticMeshAssetSandbox> Sandbox;

END_DEFINE_SPEC(FStaticMeshToolsetSpec)

void FStaticMeshToolsetSpec::Define()
{
	using namespace StaticMeshToolsetTest;

	BeforeAll([this]()
	{
		Sandbox = MakeUnique<FStaticMeshAssetSandbox>();
	});

	AfterAll([this]()
	{
		Sandbox.Reset();
	});

	Describe(TEXT("ImportFile"), [this]()
	{
		It(TEXT("produces a StaticMesh with the OBJ's triangle"), [this]()
		{
			const FString Path = WriteObjFile();
			ImportFileThen(Path, [this](const TArray<UObject*>& Imported, UAsyncImportResult*)
			{
				if (TestEqual(TEXT("One asset produced"), Imported.Num(), 1))
				{
					UStaticMesh* Mesh = Cast<UStaticMesh>(Imported[0]);
					if (TestNotNull(TEXT("Is a StaticMesh"), Mesh))
					{
						TestEqual(TEXT("Triangle count"), UStaticMeshToolset::GetTriangleCount(Mesh, 0), 1);
					}
				}
			});
		});

		It(TEXT("imports a glTF (.glb) via the Interchange path"), [this]()
		{
			const FString Path = WriteGlbFile();
			ImportFileThen(Path, [this](const TArray<UObject*>& Imported, UAsyncImportResult*)
			{
				const bool bHasStaticMesh = Imported.ContainsByPredicate(
					[](const UObject* Obj) { return Obj && Obj->IsA(UStaticMesh::StaticClass()); });
				TestTrue(TEXT("Produces a StaticMesh via Interchange"), bHasStaticMesh);
			});
		});

		It(TEXT("rejects file extensions neither importer declares"), [this]()
		{
			const FString Path = FPaths::CreateTempFilename(
				*FPaths::ProjectIntermediateDir(), TEXT("StaticMeshToolsetSpecBad-"), TEXT(".txt"));
			FFileHelper::SaveStringToFile(TEXT("hello"), *Path);
			ImportFileThen(Path, [this](const TArray<UObject*>&, UAsyncImportResult* Result)
			{
				TestTrue(TEXT("Unsupported extension raises"), !Result->Error.IsEmpty());
			});
		});
	});

	Describe(TEXT("GetLodCount"), [this]()
	{
		It(TEXT("returns at least one LOD for a static mesh"), [this]()
		{
			UStaticMesh* Mesh = LoadCube();
			if (TestNotNull(TEXT("Cube loaded"), Mesh))
			{
				TestTrue(TEXT("At least one LOD"), UStaticMeshToolset::GetLodCount(Mesh) >= 1);
			}
		});

		It(TEXT("reads the built LOD count even without resident source models"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				UStaticMeshToolset::GenerateLods(Mesh, {0.5f, 0.25f});
				const int32 BuiltLodCount = UStaticMeshToolset::GetLodCount(Mesh);
				TestEqual(TEXT("Three LODs generated"), BuiltLodCount, 3);
				Mesh->SetNumSourceModels(0);
				TestEqual(TEXT("LOD count unchanged"), UStaticMeshToolset::GetLodCount(Mesh), BuiltLodCount);
			}
		});
	});

	Describe(TEXT("GetTriangleCount"), [this]()
	{
		It(TEXT("returns a positive triangle count for LOD 0"), [this]()
		{
			UStaticMesh* Mesh = LoadCube();
			if (TestNotNull(TEXT("Cube loaded"), Mesh))
			{
				TestTrue(TEXT("Positive triangle count"), UStaticMeshToolset::GetTriangleCount(Mesh, 0) > 0);
			}
		});

		It(TEXT("raises for an out-of-range LOD index"), [this]()
		{
			UStaticMesh* Mesh = LoadCube();
			const FString Error = CaptureError([&]()
			{
				UStaticMeshToolset::GetTriangleCount(Mesh, 999);
			});
			TestTrue(TEXT("Out-of-range LOD raises"), Error.Contains(TEXT("out of range")));
		});

		It(TEXT("still works without resident source models"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				const int32 Expected = UStaticMeshToolset::GetTriangleCount(Mesh, 0);
				Mesh->SetNumSourceModels(0);
				TestEqual(TEXT("Triangle count unchanged"), UStaticMeshToolset::GetTriangleCount(Mesh, 0), Expected);
			}
		});
	});

	Describe(TEXT("GetVertexCount"), [this]()
	{
		It(TEXT("returns a positive vertex count for LOD 0"), [this]()
		{
			UStaticMesh* Mesh = LoadCube();
			if (TestNotNull(TEXT("Cube loaded"), Mesh))
			{
				TestTrue(TEXT("Positive vertex count"), UStaticMeshToolset::GetVertexCount(Mesh, 0) > 0);
			}
		});

		It(TEXT("still works without resident source models"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				const int32 Expected = UStaticMeshToolset::GetVertexCount(Mesh, 0);
				Mesh->SetNumSourceModels(0);
				TestEqual(TEXT("Vertex count unchanged"), UStaticMeshToolset::GetVertexCount(Mesh, 0), Expected);
			}
		});
	});

	Describe(TEXT("GetBounds"), [this]()
	{
		It(TEXT("returns a valid local-space bounding box"), [this]()
		{
			UStaticMesh* Mesh = LoadCube();
			if (TestNotNull(TEXT("Cube loaded"), Mesh))
			{
				const FBox Bounds = UStaticMeshToolset::GetBounds(Mesh);
				const FVector Extent = Bounds.Max - Bounds.Min;
				TestTrue(TEXT("Positive X extent"), Extent.X > 0.0);
				TestTrue(TEXT("Positive Y extent"), Extent.Y > 0.0);
				TestTrue(TEXT("Positive Z extent"), Extent.Z > 0.0);
			}
		});
	});

	Describe(TEXT("GetMaterialSlots"), [this]()
	{
		It(TEXT("returns at least one material slot name"), [this]()
		{
			UStaticMesh* Mesh = LoadCube();
			if (TestNotNull(TEXT("Cube loaded"), Mesh))
			{
				const TArray<FString> Slots = UStaticMeshToolset::GetMaterialSlots(Mesh);
				TestTrue(TEXT("At least one slot"), Slots.Num() > 0);
			}
		});
	});

	Describe(TEXT("GetMaterial"), [this]()
	{
		It(TEXT("returns the material assigned to a named slot"), [this]()
		{
			UStaticMesh* Mesh = LoadCube();
			if (TestNotNull(TEXT("Cube loaded"), Mesh))
			{
				const TArray<FString> Slots = UStaticMeshToolset::GetMaterialSlots(Mesh);
				if (TestTrue(TEXT("At least one slot"), Slots.Num() > 0))
				{
					UMaterialInterface* Material = UStaticMeshToolset::GetMaterial(Mesh, Slots[0]);
					TestNotNull(TEXT("Material assigned"), Material);
				}
			}
		});

		It(TEXT("raises for an unknown slot name"), [this]()
		{
			UStaticMesh* Mesh = LoadCube();
			const FString Error = CaptureError([&]()
			{
				UStaticMeshToolset::GetMaterial(Mesh, TEXT("nonexistent_slot"));
			});
			TestTrue(TEXT("Unknown slot raises"), Error.Contains(TEXT("not found")));
		});
	});

	Describe(TEXT("SetMaterial"), [this]()
	{
		It(TEXT("clears and restores a material slot"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			const TArray<FString> Slots = UStaticMeshToolset::GetMaterialSlots(Mesh);
			if (!TestTrue(TEXT("At least one slot"), Slots.Num() > 0))
			{
				return;
			}
			UMaterialInterface* OriginalMaterial = UStaticMeshToolset::GetMaterial(Mesh, Slots[0]);

			const int32 SlotIndex = Mesh->GetMaterialIndex(FName(*Slots[0]));
			Mesh->Modify();
			Mesh->SetMaterial(SlotIndex, nullptr);
			TestNull(TEXT("Slot cleared"), Mesh->GetMaterial(SlotIndex));

			const bool bResult = UStaticMeshToolset::SetMaterial(Mesh, Slots[0], OriginalMaterial);
			TestTrue(TEXT("Set succeeded"), bResult);
			TestEqual(TEXT("Material restored"), Mesh->GetMaterial(SlotIndex), OriginalMaterial);
		});
	});

	Describe(TEXT("GetLodThresholds / SetLodThresholds"), [this]()
	{
		It(TEXT("sets thresholds, reads them back, and marks the package dirty"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::GenerateLods(Mesh, {0.5f, 0.25f});
			const int32 LodCount = UStaticMeshToolset::GetLodCount(Mesh);
			const TArray<float> ScreenSizes = UStaticMeshToolset::GetLodThresholds(Mesh);
			TestEqual(TEXT("One threshold per LOD"), ScreenSizes.Num(), LodCount);

			const TArray<float> NewThresholds = {1.5f, 0.5f, 0.25f};
			Mesh->GetPackage()->SetDirtyFlag(false);
			const bool bResult = UStaticMeshToolset::SetLodThresholds(Mesh, NewThresholds);
			TestTrue(TEXT("Set succeeded"), bResult);
			TestTrue(TEXT("Package marked dirty"), Mesh->GetPackage()->IsDirty());

			const TArray<float> Actual = UStaticMeshToolset::GetLodThresholds(Mesh);
			if (TestEqual(TEXT("Same count"), Actual.Num(), NewThresholds.Num()))
			{
				for (int32 Index = 0; Index < NewThresholds.Num(); ++Index)
				{
					TestEqual(TEXT("Threshold matches"), Actual[Index], NewThresholds[Index]);
				}
			}
		});

		It(TEXT("raises when threshold count mismatches LOD count"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::GenerateLods(Mesh, {0.5f});
			const FString Error = CaptureError([&]()
			{
				UStaticMeshToolset::SetLodThresholds(Mesh, {1.0f});  // 2 LODs, 1 threshold
			});
			TestTrue(TEXT("Wrong count raises"), Error.Contains(TEXT("Expected")));
		});

		It(TEXT("raises for a non-positive threshold"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::GenerateLods(Mesh, {0.5f});
			const FString Error = CaptureError([&]()
			{
				UStaticMeshToolset::SetLodThresholds(Mesh, {1.0f, 0.0f});
			});
			TestTrue(TEXT("Non-positive threshold raises"), Error.Contains(TEXT("greater than 0.0")));
		});

		It(TEXT("raises when thresholds are not strictly descending"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::GenerateLods(Mesh, {0.5f});
			FString Error = CaptureError([&]()
			{
				UStaticMeshToolset::SetLodThresholds(Mesh, {0.5f, 1.0f});  // ascending
			});
			TestTrue(TEXT("Ascending raises"), Error.Contains(TEXT("descending")));

			Error = CaptureError([&]()
			{
				UStaticMeshToolset::SetLodThresholds(Mesh, {1.0f, 1.0f});  // equal
			});
			TestTrue(TEXT("Equal raises"), Error.Contains(TEXT("descending")));
		});

		It(TEXT("refuses to write without resident source models"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::GenerateLods(Mesh, {0.5f, 0.25f});
			Mesh->SetNumSourceModels(0);
			const FString Error = CaptureError([&]()
			{
				UStaticMeshToolset::SetLodThresholds(Mesh, {1.5f, 0.5f, 0.25f});
			});
			TestTrue(TEXT("Missing source data raises"), Error.Contains(TEXT("source data")));
		});
	});

	Describe(TEXT("GenerateLods"), [this]()
	{
		It(TEXT("auto-generates LODs with triangle reduction"), [this]()
		{
			if (!FApp::CanEverRender())
			{
				// LOD screen-size thresholds are computed from the mesh's rendered bounds, which
				// never resolve under null RHI; skipping this test.
				return;
			}

			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			const int32 TotalLods = UStaticMeshToolset::GenerateLods(Mesh, {0.5f, 0.25f});
			TestEqual(TEXT("Three total LODs"), TotalLods, 3);
			TestEqual(TEXT("LOD count matches"), UStaticMeshToolset::GetLodCount(Mesh), 3);
			const TArray<float> Thresholds = UStaticMeshToolset::GetLodThresholds(Mesh);
			if (TestEqual(TEXT("Three thresholds"), Thresholds.Num(), 3))
			{
				TestEqual(TEXT("LOD0 threshold"), Thresholds[0], 2.0f);
				TestEqual(TEXT("LOD1 threshold"), Thresholds[1], 0.75f);
				TestEqual(TEXT("LOD2 threshold"), Thresholds[2], 0.5625f);
			}
		});

		It(TEXT("raises for out-of-range triangle percentages"), [this]()
		{
			UStaticMesh* Mesh = LoadCube();
			FString Error = CaptureError([&]()
			{
				UStaticMeshToolset::GenerateLods(Mesh, {});
			});
			TestTrue(TEXT("Empty raises"), Error.Contains(TEXT("must not be empty")));

			Error = CaptureError([&]()
			{
				UStaticMeshToolset::GenerateLods(Mesh, {0.0f});
			});
			TestTrue(TEXT("Zero raises"), Error.Contains(TEXT("between 0.0")));

			Error = CaptureError([&]()
			{
				UStaticMeshToolset::GenerateLods(Mesh, {1.5f});
			});
			TestTrue(TEXT("Above one raises"), Error.Contains(TEXT("between 0.0")));
		});
	});

	Describe(TEXT("RemoveLods"), [this]()
	{
		It(TEXT("returns the mesh to a single LOD"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::GenerateLods(Mesh, {0.5f});
			TestEqual(TEXT("Two LODs before removal"), UStaticMeshToolset::GetLodCount(Mesh), 2);
			const bool bResult = UStaticMeshToolset::RemoveLods(Mesh);
			TestTrue(TEXT("Removal succeeded"), bResult);
			TestEqual(TEXT("One LOD after removal"), UStaticMeshToolset::GetLodCount(Mesh), 1);
		});
	});

	Describe(TEXT("GenerateConvexCollisions / RemoveCollisions"), [this]()
	{
		It(TEXT("generates convex collision and then fully removes it"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshEditorSubsystem* Smes = GEditor->GetEditorSubsystem<UStaticMeshEditorSubsystem>();
			if (!TestNotNull(TEXT("Subsystem available"), Smes))
			{
				return;
			}

			bool bResult = UStaticMeshToolset::GenerateConvexCollisions(Mesh, 2);
			TestTrue(TEXT("Generation succeeded"), bResult);
			TestTrue(TEXT("Convex collision present"), Smes->GetConvexCollisionCount(Mesh) > 0);

			bResult = UStaticMeshToolset::RemoveCollisions(Mesh);
			TestTrue(TEXT("Removal succeeded"), bResult);
			TestEqual(TEXT("No convex collision"), Smes->GetConvexCollisionCount(Mesh), 0);
			TestEqual(TEXT("No simple collision"), Smes->GetSimpleCollisionCount(Mesh), 0);
		});
	});

	Describe(TEXT("GetCollisionComplexity / SetCollisionComplexity"), [this]()
	{
		It(TEXT("sets the collision trace flag and reads it back"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::GenerateConvexCollisions(Mesh, 2);

			UStaticMeshToolset::SetCollisionComplexity(Mesh, ECollisionTraceFlag::CTF_UseSimpleAsComplex);
			TestEqual(TEXT("Simple as complex"),
				UStaticMeshToolset::GetCollisionComplexity(Mesh).GetValue(), ECollisionTraceFlag::CTF_UseSimpleAsComplex);

			UStaticMeshToolset::SetCollisionComplexity(Mesh, ECollisionTraceFlag::CTF_UseComplexAsSimple);
			TestEqual(TEXT("Complex as simple"),
				UStaticMeshToolset::GetCollisionComplexity(Mesh).GetValue(), ECollisionTraceFlag::CTF_UseComplexAsSimple);
		});
	});

	Describe(TEXT("GetQualityLevelMinLod / SetQualityLevelMinLod"), [this]()
	{
		It(TEXT("sets per-quality-level Min LOD overrides and reads them back"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::SetQualityLevelMinLod(
				Mesh, {{EPerQualityLevels::Low, 2}, {EPerQualityLevels::High, 0}});
			const TMap<EPerQualityLevels, int32> Result = UStaticMeshToolset::GetQualityLevelMinLod(Mesh);
			const int32* LowValue = Result.Find(EPerQualityLevels::Low);
			const int32* HighValue = Result.Find(EPerQualityLevels::High);
			if (TestNotNull(TEXT("Low present"), LowValue))
			{
				TestEqual(TEXT("Low value"), *LowValue, 2);
			}
			if (TestNotNull(TEXT("High present"), HighValue))
			{
				TestEqual(TEXT("High value"), *HighValue, 0);
			}
			TestNull(TEXT("Medium absent"), Result.Find(EPerQualityLevels::Medium));
		});

		It(TEXT("leaves the fallback Min LOD unchanged"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::SetQualityLevelMinLodDefault(Mesh, 3);
			UStaticMeshToolset::SetQualityLevelMinLod(Mesh, {{EPerQualityLevels::Low, 2}});
			TestEqual(TEXT("Default unchanged"), UStaticMeshToolset::GetQualityLevelMinLodDefault(Mesh), 3);
		});

		It(TEXT("merges with existing overrides"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::SetQualityLevelMinLod(
				Mesh, {{EPerQualityLevels::Low, 2}, {EPerQualityLevels::High, 1}});
			UStaticMeshToolset::SetQualityLevelMinLod(Mesh, {{EPerQualityLevels::Low, 3}});
			const TMap<EPerQualityLevels, int32> Result = UStaticMeshToolset::GetQualityLevelMinLod(Mesh);
			const int32* LowValue = Result.Find(EPerQualityLevels::Low);
			const int32* HighValue = Result.Find(EPerQualityLevels::High);
			if (TestNotNull(TEXT("Low present"), LowValue))
			{
				TestEqual(TEXT("Low updated"), *LowValue, 3);
			}
			if (TestNotNull(TEXT("High present"), HighValue))
			{
				TestEqual(TEXT("High preserved"), *HighValue, 1);
			}
		});

		It(TEXT("clears an override when passed the -1 sentinel"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::SetQualityLevelMinLod(
				Mesh, {{EPerQualityLevels::Low, 2}, {EPerQualityLevels::High, 1}});
			UStaticMeshToolset::SetQualityLevelMinLod(Mesh, {{EPerQualityLevels::Low, -1}});
			const TMap<EPerQualityLevels, int32> Result = UStaticMeshToolset::GetQualityLevelMinLod(Mesh);
			TestNull(TEXT("Low cleared"), Result.Find(EPerQualityLevels::Low));
			const int32* HighValue = Result.Find(EPerQualityLevels::High);
			if (TestNotNull(TEXT("High present"), HighValue))
			{
				TestEqual(TEXT("High preserved"), *HighValue, 1);
			}
		});

		It(TEXT("raises for a negative override below the clear sentinel"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			const FString Error = CaptureError([&]()
			{
				UStaticMeshToolset::SetQualityLevelMinLod(Mesh, {{EPerQualityLevels::Low, -2}});
			});
			TestTrue(TEXT("Invalid negative raises"), Error.Contains(TEXT("non-negative")));
		});
	});

	Describe(TEXT("GetQualityLevelMinLodDefault / SetQualityLevelMinLodDefault"), [this]()
	{
		It(TEXT("sets the fallback Min LOD and reads it back"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::SetQualityLevelMinLodDefault(Mesh, 2);
			TestEqual(TEXT("Default matches"), UStaticMeshToolset::GetQualityLevelMinLodDefault(Mesh), 2);
		});

		It(TEXT("leaves existing overrides unchanged"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::SetQualityLevelMinLod(Mesh, {{EPerQualityLevels::Low, 2}});
			UStaticMeshToolset::SetQualityLevelMinLodDefault(Mesh, 1);
			const TMap<EPerQualityLevels, int32> Result = UStaticMeshToolset::GetQualityLevelMinLod(Mesh);
			const int32* LowValue = Result.Find(EPerQualityLevels::Low);
			if (TestNotNull(TEXT("Low present"), LowValue))
			{
				TestEqual(TEXT("Low preserved"), *LowValue, 2);
			}
		});

		It(TEXT("raises for a negative default"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			const FString Error = CaptureError([&]()
			{
				UStaticMeshToolset::SetQualityLevelMinLodDefault(Mesh, -1);
			});
			TestTrue(TEXT("Negative default raises"), Error.Contains(TEXT("non-negative")));
		});
	});

	Describe(TEXT("IsNaniteMesh / SetNaniteEnabled"), [this]()
	{
		It(TEXT("toggling Nanite rebuilds the mesh with matching built Nanite data"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			const bool bOriginal = UStaticMeshToolset::IsNaniteMesh(Mesh);
			UStaticMeshToolset::SetNaniteEnabled(Mesh, !bOriginal);
			TestEqual(TEXT("Toggled"), UStaticMeshToolset::IsNaniteMesh(Mesh), !bOriginal);
			UStaticMeshToolset::SetNaniteEnabled(Mesh, bOriginal);
			TestEqual(TEXT("Restored"), UStaticMeshToolset::IsNaniteMesh(Mesh), bOriginal);
		});

		// Simulates an asset whose editor-only NaniteSettings isn't resident, as happens for
		// content distributed without its full editor payload. SetNaniteSettings(...,
		// bApplyChanges=false) mutates only that editor-only field, leaving the already-built
		// RenderData untouched, so this reproduces that data shape without a full cook.
		It(TEXT("reflects built Nanite data, not a stale authoring flag"), [this]()
		{
			UStaticMesh* Mesh = Sandbox->CreateMeshCopy();
			if (!TestNotNull(TEXT("Mesh copy created"), Mesh))
			{
				return;
			}
			UStaticMeshToolset::SetNaniteEnabled(Mesh, true);
			TestTrue(TEXT("Enabled"), UStaticMeshToolset::IsNaniteMesh(Mesh));

			UStaticMeshEditorSubsystem* Smes = GEditor->GetEditorSubsystem<UStaticMeshEditorSubsystem>();
			if (TestNotNull(TEXT("Subsystem available"), Smes))
			{
				Smes->SetNaniteSettings(Mesh, FMeshNaniteSettings(), /*bApplyChanges=*/false);
				TestTrue(TEXT("Still reflects built data"), UStaticMeshToolset::IsNaniteMesh(Mesh));
			}
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
