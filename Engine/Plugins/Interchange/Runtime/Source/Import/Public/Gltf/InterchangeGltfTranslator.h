// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "GLTFAsset.h"
#include "GLTFMaterial.h"
#include "InterchangeTranslatorBase.h"
#include "Animation/InterchangeAnimationPayloadInterface.h"
#include "Mesh/InterchangeMeshPayload.h"
#include "Mesh/InterchangeMeshPayloadInterface.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Scene/InterchangeVariantSetPayloadInterface.h"
#include "Texture/InterchangeTexturePayloadInterface.h"
#include "Texture/InterchangeTextureLightProfilePayloadInterface.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "InterchangeGltfTranslator.generated.h"

class UInterchangeShaderGraphNode;
class UInterchangeShaderNode;
class UInterchangeVariantSetNode;
class UInterchangeMeshNode;
class UInterchangeSceneNode;

/* glTF translator class support import of texture, material, static mesh, skeletal mesh, */
UCLASS(BlueprintType)
class UInterchangeGLTFTranslator : public UInterchangeCancellableTranslator
	, public IInterchangeMeshPayloadInterface
	, public IInterchangeTexturePayloadInterface
	, public IInterchangeAnimationPayloadInterface
	, public IInterchangeVariantSetPayloadInterface
	, public IInterchangeTextureLightProfilePayloadInterface
{
	GENERATED_BODY()

public:
	UInterchangeGLTFTranslator();

	/** Begin UInterchangeTranslatorBase API*/
	virtual EInterchangeTranslatorType GetTranslatorType() const override;
	virtual EInterchangeTranslatorAssetType GetSupportedAssetTypes() const override;
	virtual TArray<FString> GetSupportedFormats() const override;
	virtual void ReleaseSource() override
	{
		Super::ReleaseSource();
	}

	// NodeUidMap and GltfAsset are only set by DoTranslate and are still read by the payload getters
	// below, so they are released here instead of ReleaseSource.
	virtual void ImportFinish() override
	{
		Super::ImportFinish();

		NodeUidMap.Empty();
		GltfAsset.Clear(0,0);
	}
	/** End UInterchangeTranslatorBase API*/

	/** Begin UInterchangeCancellableTranslator API*/
	virtual bool DoTranslate(UInterchangeBaseNodeContainer& BaseNodeContainer) const override;
	/** End UInterchangeCancellableTranslator API*/

	/* IInterchangeStaticMeshPayloadInterface Begin */
	UE_DEPRECATED_OVERRIDE(5.6, "Deprecated. Use GetMeshPayloadData(const FInterchangeMeshPayLoadKey&) instead.")
	virtual TOptional<UE::Interchange::FMeshPayloadData> GetMeshPayloadData(const FInterchangeMeshPayLoadKey& PayLoadKey, const FTransform& MeshGlobalTransform) const override
	{
		using namespace UE::Interchange;
		UE::Interchange::FAttributeStorage Attributes;
		Attributes.RegisterAttribute(UE::Interchange::FAttributeKey{ MeshPayload::Attributes::MeshGlobalTransform }, MeshGlobalTransform);
		return GetMeshPayloadData(PayLoadKey, Attributes);
	}
	
	virtual TOptional<UE::Interchange::FMeshPayloadData> GetMeshPayloadData(const FInterchangeMeshPayLoadKey& PayLoadKey, const UE::Interchange::FAttributeStorage& PayloadAttributes) const override;

	/* IInterchangeStaticMeshPayloadInterface End */

	/* IInterchangeTexturePayloadInterface Begin */

	virtual TOptional< UE::Interchange::FImportImage > GetTexturePayloadData(const FString& PayloadKey, TOptional<FString>& AlternateTexturePath) const override;

	/* IInterchangeTexturePayloadInterface End */

	/* IInterchangeAnimationPayloadInterface Begin */
	TOptional<UE::Interchange::FAnimationPayloadData> GetAnimationPayloadData(const UE::Interchange::FAnimationPayloadQuery& PayloadQuery) const;
	virtual TArray<UE::Interchange::FAnimationPayloadData> GetAnimationPayloadData(const TArray<UE::Interchange::FAnimationPayloadQuery>& PayloadQueries) const override;
	/* IInterchangeAnimationPayloadInterface End */

	/* IInterchangeVariantSetPayloadInterface Begin */
	virtual TOptional<UE::Interchange::FVariantSetPayloadData> GetVariantSetPayloadData(const FString& PayloadKey) const override;
	/* IInterchangeVariantSetPayloadInterface End */

	/* IInterchangeTextureLightProfilePayloadInterface Begin */
	virtual TOptional<UE::Interchange::FImportLightProfile> GetLightProfilePayloadData(const FString& PayloadKey, TOptional<FString>& AlternateTexturePath) const override;
	/* IInterchangeTextureLightProfilePayloadInterface End */

protected:
	using FNodeUidMap = TMap<const GLTF::FNode*, FString>;

	void HandleGltfSkeletons( UInterchangeBaseNodeContainer& NodeContainer, const FString& SceneNodeUid, const TArray<int32>& SkinnedMeshNodes, TSet<int>& UnusedMeshIndices ) const;
	void HandleGltfNode( UInterchangeBaseNodeContainer& NodeContainer, const GLTF::FNode& GltfNode, const FString& ParentNodeUid, const int32 NodeIndex, 
		bool &bHasVariants, TArray<int32>& SkinnedMeshNodes, TSet<int>& UnusedMeshIndices, const TMap<int32, FTransform>& T0Transforms, const FString& SceneNodeUid) const;
	void HandleGltfVariants(UInterchangeBaseNodeContainer& NodeContainer, const FString& FileName) const;

	// MeshIndex is the mesh the instancing node references, and the one that stops counting as unused.
	// SourceMeshIndex is the mesh the node is built from. The two differ exactly when a shared geometry group is
	// collapsed onto its source. The caller pairs them with GLTF::FAsset::ResolveSourceMeshIndex rather than this
	// function doing it itself, because on the skeletal path the node uid and the payload key each carry a skin
	// half only that caller knows, and all of them have to agree on one mesh.
	// Passing the two the same translates a mesh in its own right, which is what the unused-mesh loop does: a mesh
	// no node instantiates is left out of every shared geometry group to begin with.
	// Returns nullptr only if SourceMeshIndex names no mesh, which every caller rules out by range checking it.
	UInterchangeMeshNode* HandleGltfMesh(UInterchangeBaseNodeContainer& NodeContainer, int32 MeshIndex, int32 SourceMeshIndex,
		TSet<int>& UnusedMeshIndices, const FString& SkeletalName = "" /*If set, names the node and, with SkeletalId, its uid, so one mesh becomes one node per skin*/,
		const FString& SkeletalId = "") const;

	bool GetVariantSetPayloadData(UE::Interchange::FVariantSetPayloadData& PayloadData) const;

private:
	void SetTextureSRGB(UInterchangeBaseNodeContainer& NodeContainer, const GLTF::FTextureMap& TextureMap, bool bSRGB) const;

	// Emits the per-instance material overrides that let Mesh render on SourceMesh's geometry: one per slot of
	// SourceMesh whose material Mesh disagrees with. A no-op when the two are the same mesh.
	void SetSharedMeshMaterialOverrides(UInterchangeSceneNode* InstancingSceneNode, const GLTF::FMesh& Mesh, const GLTF::FMesh& SourceMesh) const;

	GLTF::FAsset GltfAsset;
	mutable FNodeUidMap NodeUidMap;

	bool bRenderSettingsClearCoatEnableSecondNormal = false;
};


