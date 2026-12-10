// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "Engine/TextureDefines.h"
#include "Math/IntPoint.h"
#include "Math/Sphere.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "MeshPaintCore.h"
#include "MeshPaintUVAtlas.h"
#include "Templates/FunctionFwd.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UClass;
class UMaterial;
class UMaterialInstanceConstant;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
class UTexture;
class UTexture2D;

namespace UE::MeshPaintingGpu::Tests
{
	/** Selects the backend strokes use, and restores the setting when it goes out of scope. */
	class FScopedBackendChoice
	{
	public:
		FScopedBackendChoice()
			: Variable(IConsoleManager::Get().FindConsoleVariable(TEXT("MeshPaint.Core.UseRegisteredBackends")))
			, PreviousValue(Variable->GetInt())
		{
		}

		~FScopedBackendChoice()
		{
			Variable->SetWithCurrentPriority(PreviousValue);
		}

		void UseGpu(const bool bInUseGpu)
		{
			Variable->SetWithCurrentPriority(bInUseGpu ? 1 : 0);
		}

	private:
		IConsoleVariable* Variable;
		int32 PreviousValue;
	};

	FImage GetSourceImage(UTexture* InTexture);

	/** Number of texels where a channel differs by more than a number of 8 bit steps. Returns -1 if the images can't be compared. */
	int32 CountDifferentTexels(FImage const& InA, FImage const& InB, const int32 InTolerance);

	bool IsNearColor(FColor const& InA, FColor const& InB, const int32 InTolerance);

	/** A hard brush at full strength, so a texel it reaches takes its color exactly. */
	FMeshPaintBrush MakeHardBrush(const float InRadius);

	/** Dabs along X, centered on a point. */
	TArray<FMeshPaintDab> MakeDabLine(FVector const& InCenter, FVector const& InNormal, const int32 InNumDabs = 5, const double InSpacing = 10.0);

	/** Radius 30, strength 0.5, an orange paint color. */
	FMeshPaintBrush MakeTestBrush(const float InFalloff);

	/** The 8 bit steps two backends may differ by: one for the working precision, one for the rounding of the encode. */
	inline constexpr int32 ParityTolerance = 2;

	/** A texture a test material samples. */
	struct FTestTextureSample
	{
		UTexture* Texture = nullptr;
		int32 UVChannel = 0;
		/** The UV channel comes from a texture coordinate node, not from the constant coordinate of the sample. */
		bool bCoordinateNode = false;
		bool bDefaultPaintTexture = false;
		/** A texture parameter of this name when set. */
		FName ParameterName;
	};

	/** The static switch parameter a test material has with bInStaticSwitch. Both of its inputs are the sum of the samples. */
	inline constexpr TCHAR GTestStaticSwitchName[] = TEXT("TestStaticSwitch");

	/**
	 * A transient material whose emissive colour adds the samples. Null when shaders can't be compiled here, as under -nullrhi.
	 * With bInStaticSwitch the sum goes through a static switch parameter, false by default, so an instance can have its own
	 * static permutation. With bInRuntimeVirtualTextureOutput it also has a runtime virtual texture output, with nothing connected, and it is null when the output can't be made.
	 */
	UMaterial* MakeTestMaterial(TConstArrayView<FTestTextureSample> InSamples, const bool bInStaticSwitch = false, const bool bInRuntimeVirtualTextureOutput = false);

	/**
	 * A transient instance of the material, or of another instance, with a texture parameter overridden, none when InParameterName is none.
	 * With bInOwnStaticPermutation the instance sets the static switch of a material made with bInStaticSwitch, so it has its
	 * own static permutation resource.
	 */
	UMaterialInstanceConstant* MakeTestMaterialInstance(UMaterialInterface* InParent, const FName InParameterName, UTexture* InTexture, const bool bInOwnStaticPermutation = false);

	/** The override the material resource holds for a texture, null when there is none. */
	UTexture* GetMaterialTextureOverride(UMaterialInterface* InMaterial, UTexture const* InTexture);

	/** One section of a test mesh. */
	struct FTestSectionGeometry
	{
		FUVAtlasGeometry Geometry;
		/** UV channel 1, one per position, or empty. */
		TArray<FVector2f> UVs1;
		/** UV channel 2, one per position, or empty. */
		TArray<FVector2f> UVs2;
	};

	/** One polygon group and one material slot per entry, in order. Two UV channels when an entry has UVs1, three when one has UVs2. */
	UStaticMesh* MakeTestSectionedStaticMesh(TConstArrayView<FTestSectionGeometry> InSections);

	/**
	 * Two quads in the XY plane at z = 0 facing +Z, y from -50 to 50. Section 0 spans x -50..0 with UV0 u = 0.75 * (x + 50) / 50,
	 * section 1 spans x 0..50 with UV0 u = 0.25 + 0.75 * x / 50, both with v = (y + 50) / 100, so they overlap in UV0 for u 0.25..0.75.
	 * UV1 on both is u = (x + 50) / 100, v = 1 - (y + 50) / 100, without overlap.
	 * With bInThirdUVChannel, UV2 is a copy of UV1. InUVOffset is added to the UVs of every channel.
	 */
	UStaticMesh* MakeTwoSectionTestMesh(const bool bInThirdUVChannel = false, const FVector2f InUVOffset = FVector2f::ZeroVector);

	/**
	 * Like MakeTestTexture, in any source format, filled with one linear colour. An 8 bit source with bInSRGB holds the sRGB
	 * encoding of the colour.
	 */
	UTexture2D* MakeTestTextureOfFormat(const FIntPoint InSize, const ETextureSourceFormat InFormat, FLinearColor const& InFill, const bool bInSRGB);

	/** Owns the arrays that an FUVAtlasGeometry made by a test views. */
	struct FTestGeometryStorage
	{
		TArray<FVector3f> Positions;
		TArray<FVector2f> UVs;
		TArray<uint32> Indices;
	};

	/** Number of quads along each side of the fragmented geometry. */
	inline constexpr int32 GFragmentedQuadsPerSide = 8;

	/** World size of one quad of the fragmented geometry. */
	inline constexpr float GFragmentedQuadSize = 10.0f;

	/**
	 * An 8 x 8 grid of quads in the XY plane, facing +Z, that touch in the world but are separate islands in UV space.
	 * The quads are shuffled between world and UV space on both axes, so quads that touch in the world are never neighbours in
	 * UV space. A tile of the paint texture then holds parts of quads far apart on the surface.
	 * Quad Q is vertices 4 Q to 4 Q + 3 and sits at (Q % 8, Q / 8) in the world. Its island is InIslandTexels wide and islands are
	 * InGapTexels apart, centred in a texture of InSize texels.
	 */
	FUVAtlasGeometry MakeFragmentedGeometry(const FIntPoint InSize, const float InIslandTexels, const float InGapTexels, FTestGeometryStorage& OutStorage);

	/** Half the side of the box geometry. */
	inline constexpr float GBoxHalfSize = 50.0f;

	/**
	 * A box from -GBoxHalfSize to GBoxHalfSize on each axis, its six faces facing out. Each face is its own UV island in a 3 x 2
	 * grid, so no texel is shared by two faces.
	 */
	FUVAtlasGeometry MakeBoxGeometry(FTestGeometryStorage& OutStorage);

	enum class ETestMeshBuild : uint8
	{
		/** The geometry as it is, without welding or reordering vertices. */
		Fast,
		/** A full build with Nanite enabled and the mesh description kept, so the mesh can be duplicated and built again. */
		Nanite,
		/** Like Nanite, with a fallback mesh of a quarter of the triangles, so it differs from the full detail geometry. */
		NaniteReducedFallback,
	};

	/** A transient static mesh with one UV channel, built from the geometry. */
	UStaticMesh* MakeTestStaticMesh(FUVAtlasGeometry const& InGeometry, const ETestMeshBuild InBuild = ETestMeshBuild::Fast);

	/** Like MakeTestStaticMesh with the fast build, with a second LOD built from its own geometry. */
	UStaticMesh* MakeTwoLodTestStaticMesh(FUVAtlasGeometry const& InGeometry, FUVAtlasGeometry const& InLod1Geometry);

	/**
	 * A transient, uncompressed, linear BGRA8 texture of any size, without mips. Its source texels come from InGetTexel.
	 * It is not a virtual texture, so a scene proxy doesn't draw it as a mesh paint texture, but the paint backends paint it.
	 */
	UTexture2D* MakeTestTexture(const FIntPoint InSize, TFunctionRef<FColor(const int32 InX, const int32 InY)> InGetTexel);

	/**
	 * A transient actor in the editor world with the engine plane mesh (100 x 100 units in XY, facing +Z, UVs covering the
	 * unit square) and its own mesh paint texture. The actor is destroyed with the scene.
	 */
	struct FTestPaintScene
	{
		/** @param InComponentClass	Class of the static mesh component, the plain one when null. */
		explicit FTestPaintScene(FTransform const& InTransform = FTransform::Identity, UClass* InComponentClass = nullptr);

		/**
		 * A scene with the given mesh, the engine plane when null, and the given texture set on the component as its mesh paint
		 * texture. The texture keeps its content.
		 */
		FTestPaintScene(UStaticMesh* InMesh, UTexture* InTexture);

		/**
		 * A scene with the given mesh and a material per slot, without a mesh paint texture. Texture stays null, so test for
		 * Component instead of IsValid.
		 */
		FTestPaintScene(UStaticMesh* InMesh, TConstArrayView<UMaterialInterface*> InMaterials, FTransform const& InTransform = FTransform::Identity, UClass* InComponentClass = nullptr);

		~FTestPaintScene();

		FTestPaintScene(FTestPaintScene const&) = delete;
		FTestPaintScene& operator=(FTestPaintScene const&) = delete;

		/** False when the scene could not be set up, for example when the project disables mesh paint textures. */
		bool IsValid() const
		{
			return Component != nullptr && Texture != nullptr;
		}

		UStaticMeshComponent* Component = nullptr;
		UTexture* Texture = nullptr;

		/** Destroys the actor now. */
		void DestroyActor();

		/**
		 * Number of texels where the GPU working copy of the texture differs from the texture source by more than a tolerance.
		 * Returns -1 if there is no working copy or it can't be compared.
		 */
		int32 CountWorkingTexelsDifferentFromSource(const float InTolerance = 1.e-3f) const;

	private:
		/** Spawns the actor and returns its component, with the mesh set. Null when it can't. */
		UStaticMeshComponent* SpawnComponent(FTransform const& InTransform, UClass* InComponentClass, UStaticMesh* InMesh);

		TWeakObjectPtr<AActor> Actor;
		bool bLevelWasDirty = false;
	};

	/**
	 * The tiles a dab pass paints for a sphere in the local space of the atlas: the tiles of the pages the atlas finds, less
	 * those whose bounds the sphere doesn't reach, with the test of the dab shader. One bit per tile, x + y * tiles per row.
	 */
	TBitArray<> FindAtlasTilesInSphere(FMeshPaintUVAtlas const& InAtlas, FSphere3f const& InSphere);
}
