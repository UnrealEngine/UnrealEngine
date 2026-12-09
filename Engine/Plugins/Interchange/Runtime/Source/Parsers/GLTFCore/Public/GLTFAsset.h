// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GLTFAnimation.h"
#include "GLTFMaterial.h"
#include "GLTFMesh.h"
#include "GLTFNode.h"
#include "GLTFTexture.h"

namespace GLTF { struct FAnimation; }
namespace GLTF { struct FBuffer; }
namespace GLTF { struct FBufferView; }
namespace GLTF { struct FCamera; }
namespace GLTF { struct FImage; }
namespace GLTF { struct FLight; }
namespace GLTF { struct FMaterial; }
namespace GLTF { struct FMesh; }
namespace GLTF { struct FNode; }
namespace GLTF { struct FSampler; }
namespace GLTF { struct FSkinInfo; }
namespace GLTF { struct FTexture; }
namespace GLTF { struct FAccessor; }
struct FScriptContainerElement;

namespace GLTF
{
	enum class EExtension
	{
		KHR_MaterialsPbrSpecularGlossiness,
		KHR_MaterialsUnlit,
		KHR_MaterialsClearCoat,
		KHR_MaterialsTransmission,
		KHR_MaterialsSheen,
		KHR_MaterialsVariants,
		KHR_MaterialsIOR,
		KHR_MaterialsSpecular,
		KHR_MaterialsEmissiveStrength,
		KHR_MaterialsIridescence,
		KHR_MaterialsAnisotropy,
		KHR_MaterialsVolume,
		KHR_TextureTransform,
		KHR_DracoMeshCompression,
		KHR_LightsPunctual,
		KHR_Lights,
		EXT_LightsIES,
		KHR_Blend,
		MSFT_TextureDDS,
		MSFT_PackingNormalRoughnessMetallic,
		MSFT_PackingOcclusionRoughnessMetallic,
		KHR_MeshQuantization,
		Count
	};

	struct FScene
	{
		FString       Name;
		TArray<int32> Nodes;
		TMap<FString, FString> Extras;
		FString	      UniqueId; //will be generated in FAsset::GenerateNames
	};

	struct FMetadata
	{
		struct FExtraData
		{
			FString Name;
			FString Value;
		};
		FString            GeneratorName;
		float              Version;
		TArray<FExtraData> Extras;

		GLTFCORE_API const FExtraData* GetExtraData(const FString& Name) const;
	};

	struct FAsset : FNoncopyable
	{
		static GLTFCORE_API const TSet<EExtension> SupportedExtensions;

		enum EValidationCheck
		{
			Valid,
			InvalidMeshPresent   = 0x1,
			InvalidNodePresent = 0x2,
		};

		FString Name;

		TArray<FBuffer>          Buffers;
		TArray<FBufferView>      BufferViews;
		TArray<FAccessor>        Accessors; //Note: We rely on order of the Accessors (both from glTF point of view and from internal Identification point of view).
		TArray<FMesh>            Meshes;

		TArray<FScene>     Scenes;
		TArray<FNode>      Nodes;
		TArray<FCamera>    Cameras;
		TArray<FLight>     Lights;
		TArray<FLightIES>  LightsIES;
		TArray<FSkinInfo>  Skins;
		TArray<FAnimation> Animations;

		TArray<FImage>    Images;
		TArray<FSampler>  Samplers;
		TArray<FTexture>  Textures;
		TArray<FMaterial> Materials;

		TArray<FString>   Variants;

		TArray<FString>	 ExtensionsUsed;      //marked in the gltf
		TArray<FString>	 ExtensionsRequired;  //marked in the gltf

		TSet<EExtension> ProcessedExtensions;
		FMetadata        Metadata;

		bool             HasAbnormalInverseBindMatrices = false; //True: in cases where at least 1 Joint node has multiple InverseBindMatrices that do not equal.

		/**
		 * Will clear the asset's buffers.
		 *
		 * @param BinBufferKBytes - bytes to reserve for the bin chunk buffer.
		 * @param ExtraBinBufferKBytes -  bytes to reserve for the extra binary buffer(eg. image, mime data, etc.)
		 * @note Only reserves buffers if they had any existing data.
		 */
		GLTFCORE_API void Clear(uint32 BinBufferKBytes, uint32 ExtraBinBufferKBytes);

		/**
		 * Will generate names for any entities(nodes, meshes, etc.) that have the name field missing.
		 * Is called from GLTF::FFileReader::ReadFile
		 *
		 * @param Prefix - prefix to add to the entities name.
		 */
		GLTFCORE_API void GenerateNames();

		/**
		 * Groups together the meshes whose only difference is which materials their primitives use, by setting
		 * FMesh::SourceMeshIndex on each member of such a group. @see ResolveSourceMeshIndex, which is how a
		 * consumer reads the result.
		 * Is called from the end of GenerateNames(), and only sets SourceMeshIndex: every other field of every
		 * mesh is left exactly as parsed.
		 *
		 * @note A mesh that is not valid, or that carries KHR_materials_variants mappings, is left out of the
		 *		 grouping entirely and keeps SourceMeshIndex == INDEX_NONE. Sharing would change how many material
		 *		 slots such a mesh ends up with, which is what a variant capture keys off.
		 *
		 * @note So is a mesh no FNode instantiates. The material difference between a group's members is expressed
		 *		 on whatever instantiates them, so a mesh with nothing instantiating it has nowhere to carry one and
		 *		 nothing to gain: it is imported in its own right either way, and a consumer that names a shared
		 *		 mesh's slots by ordinal would otherwise rename its slots for no benefit.
		 *
		 * @note In particular each member keeps its own MorphTargetNames, even though the group is imported as the
		 *		 source mesh alone and so only the source's morph targets ever become anything. Naming those is the
		 *		 consumer's business, as only the consumer knows which mesh it built them from: it reads the names
		 *		 off the source where it shared the geometry, and off the mesh itself where it did not.
		 *
		 * @note Which skin a mesh is instantiated with is a property of the node, not of the mesh, so it plays no
		 *		 part in the grouping. A consumer that resolves a mesh per skin has to keep doing so, pairing the
		 *		 group's source mesh with each skin rather than each member with each skin.
		 */
		GLTFCORE_API void ResolveSharedMeshGeometry();

		/**
		 * The mesh MeshIndex is to be imported from: the group's source mesh where ResolveSharedMeshGeometry
		 * shared the geometry, MeshIndex itself everywhere else. A consumer that wants one mesh asset per
		 * distinct geometry imports this mesh and expresses the difference as a material override on whatever
		 * instantiates MeshIndex.
		 *
		 * @note Answers INDEX_NONE for an index that names no mesh, so the answer has to be range checked before
		 *		 it addresses Meshes. That check covers MeshIndex too: a valid answer can only come from a valid
		 *		 MeshIndex.
		 */
		GLTFCORE_API int32 ResolveSourceMeshIndex(int32 MeshIndex) const;

		/**
		 * Finds the indices for the nodes which are root nodes.
		 *
		 * @param NodeIndices - array with the results
		 */
		GLTFCORE_API void GetRootNodes(TArray<int32>& NodeIndices);

		/**
		 * Returns EValidationCheck::Valid if the asset passes the post-import validation checks.
		 */
		GLTFCORE_API EValidationCheck ValidationCheck() const;

		/**
		* Creates and sets up FBuffer and FBufferView for a given FAccessor (at the given index 'id')
		*/
		GLTFCORE_API FAccessor& CreateBuffersForAccessorIndex(uint32 AccessorIndex);

	private:
		// Binary glTF files can have embedded data after JSON.
		// This will be empty when reading from a text glTF (common) or a binary glTF with no BIN chunk (rare).
		TArray64<uint8> BinData;

		// Extra binary data used for images from disk, mime data and so on.
		TArray64<uint8> ExtraBinData;

		//Stores (Draco) Uncompressed Binary Data
		TArray<TArray64<uint8>>  UncompressedDracoBinData;

		friend class FFileReader;
	};

	GLTFCORE_API const TCHAR* ToString(EExtension Extension);

	struct GLTFNodePrefixStaticHelper
	{
		GLTFCORE_API static FString GetScenePrefix(const FString& AssetName);
		GLTFCORE_API static FString GetNodePrefix(const FString& AssetName);
		GLTFCORE_API static FString GetJointPrefix(const FString& AssetName);
		GLTFCORE_API static FString GetTexturePrefix(const FString& AssetName);
		GLTFCORE_API static FString GetCameraPrefix(const FString& AssetName);
		GLTFCORE_API static FString GetLightPrefix(const FString& AssetName);
		GLTFCORE_API static FString GetMaterialPrefix(const FString& AssetName);
		GLTFCORE_API static FString GetSkinPrefix(const FString& AssetName);
		GLTFCORE_API static FString GetAnimationPrefix(const FString& AssetName);
		GLTFCORE_API static FString GetImagePrefix(const FString& AssetName);
		GLTFCORE_API static FString GetMeshPrefix(const FString& AssetName);
		GLTFCORE_API static FString GetIESPrefix(const FString& AssetName);
	};

}  // namespace GLTF
