// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GLTFAsset.h"

#include "GLTFAnimation.h"
#include "Misc/Paths.h"
#include "GLTFMaterial.h"
#include "GLTFMesh.h"
#include "GLTFNode.h"
#include "GLTFTexture.h"
#include "InterchangeHelper.h"
#include "Misc/SecureHash.h"

namespace GLTF
{
	namespace
	{
		template <typename T>
		void GenerateNames(const FString& Prefix, TArray<T>& Objects)
		{
			for (int32 Index = 0; Index < Objects.Num(); ++Index)
			{
				T& Obj = Objects[Index];

				Obj.UniqueId = Prefix + FString::FromInt(Index);

				if (Obj.Name.IsEmpty())
				{
					Obj.Name = Obj.UniqueId;
				}

				UE::Interchange::SanitizeName(Obj.Name);
			}
		}

		//Make the Name FName compliant.
		//For Scenario where Asset.Name is '_x' (where x is a number) making FName to be none:
		//UE-174253
		template <typename T>
		void ValidateFNameCriteria(const FString& Prefix, TArray<T>& Objects)
		{
			for (int32 Index = 0; Index < Objects.Num(); ++Index)
			{
				T& Obj = Objects[Index];

				if (!Obj.Name.IsEmpty())
				{
					FName SanitizationTest(*Obj.Name);
					if (SanitizationTest.IsNone())
					{
						Obj.Name = Prefix + Obj.Name;
					}
				}
			}
		}

		//True when any of the mesh's primitives carries a KHR_materials_variants mapping. Deliberately not limited to
		//the primitives passing IsValid(), so that it matches its consumer: the glTF translator walks every primitive
		//of the mesh when it builds the mesh's variant bindings.
		bool HasVariantMappings(const FMesh& Mesh)
		{
			for (const FPrimitive& Primitive : Mesh.Primitives)
			{
				if (Primitive.VariantMappings.Num() > 0)
				{
					return true;
				}
			}

			return false;
		}

		//True when Mesh can be imported as SourceMesh plus one material override per slot. Slots are per distinct
		//material index, so whatever SourceMesh draws with one material - one slot, one polygon group - Mesh has to
		//draw with one material as well. Mesh may use fewer materials than SourceMesh, two of the source's slots
		//then simply resolve to the same one; what it cannot do is want two materials inside a single slot, as an
		//override redirects a slot and has no way to split one.
		bool CanShareMaterialSlots(const FMesh& SourceMesh, const FMesh& Mesh, const TArray<FMaterial>& Materials)
		{
			if (Mesh.Primitives.Num() != SourceMesh.Primitives.Num())
			{
				//Cannot happen for two meshes of one signature, which frames the primitive count.
				return false;
			}

			TMap<int32, int32> MaterialIndexPerSourceMaterialIndex;

			for (int32 PrimitiveIndex = 0; PrimitiveIndex < SourceMesh.Primitives.Num(); ++PrimitiveIndex)
			{
				if (SourceMesh.Primitives[PrimitiveIndex].IsValid() != Mesh.Primitives[PrimitiveIndex].IsValid())
				{
					return false;
				}

				if (!SourceMesh.Primitives[PrimitiveIndex].IsValid())
				{
					//FMeshFactory::FillMeshDescription gives this primitive no polygon group, so the source has no
					//slot here for Mesh to disagree about.
					continue;
				}

				const int32 SourceMaterialIndex = SourceMesh.Primitives[PrimitiveIndex].MaterialIndex;
				const int32 MaterialIndex = Mesh.Primitives[PrimitiveIndex].MaterialIndex;

				if (MaterialIndex != SourceMaterialIndex && (!Materials.IsValidIndex(MaterialIndex) || !Materials.IsValidIndex(SourceMaterialIndex)))
				{
					//Carrying a difference takes an override, and an override needs a material named at both ends:
					//one to apply, and one to replace. A slot whose material the file does not name - INDEX_NONE, or
					//an index past the end - supplies neither, so whichever of the two leaves it unnamed, the meshes
					//import separately. Equal indices need no override, which is why a slot both leave unnamed shares.
					return false;
				}

				if (MaterialIndexPerSourceMaterialIndex.FindOrAdd(SourceMaterialIndex, MaterialIndex) != MaterialIndex)
				{
					return false;
				}
			}

			return true;
		}
	}

	// Prefixes
	FString GLTFNodePrefixStaticHelper::GetScenePrefix(const FString& AssetName)
	{
		return AssetName + TEXT("_scene_");
	}

	FString GLTFNodePrefixStaticHelper::GetNodePrefix(const FString& AssetName)
	{
		return AssetName + TEXT("_node_");
	}

	FString GLTFNodePrefixStaticHelper::GetJointPrefix(const FString& AssetName)
	{
		return AssetName + TEXT("_joint_");
	}

	FString GLTFNodePrefixStaticHelper::GetTexturePrefix(const FString& AssetName)
	{
		return AssetName + TEXT("_texture_");
	}

	FString GLTFNodePrefixStaticHelper::GetCameraPrefix(const FString& AssetName)
	{
		return AssetName + TEXT("_camera_");
	}

	FString GLTFNodePrefixStaticHelper::GetLightPrefix(const FString& AssetName)
	{
		return AssetName + TEXT("_light_");
	}

	FString GLTFNodePrefixStaticHelper::GetMaterialPrefix(const FString& AssetName)
	{
		return AssetName + TEXT("_material_");
	}

	FString GLTFNodePrefixStaticHelper::GetSkinPrefix(const FString& AssetName)
	{
		return AssetName + TEXT("_skin_");
	}

	FString GLTFNodePrefixStaticHelper::GetAnimationPrefix(const FString& AssetName)
	{
		return AssetName + TEXT("_animation_");
	}

	FString GLTFNodePrefixStaticHelper::GetImagePrefix(const FString& AssetName)
	{
		return AssetName + TEXT("_image_");
	}

	FString GLTFNodePrefixStaticHelper::GetMeshPrefix(const FString& AssetName)
	{
		return AssetName + TEXT("_mesh_");
	}

	FString GLTFNodePrefixStaticHelper::GetIESPrefix(const FString& AssetName)
	{
		return AssetName + TEXT("_IES_");
	}

	const FMetadata::FExtraData* FMetadata::GetExtraData(const FString& Name) const
	{
		return Extras.FindByPredicate([&Name](const FMetadata::FExtraData& Data) { return Data.Name == Name; });
	}

	const TSet<GLTF::EExtension> FAsset::SupportedExtensions = { GLTF::EExtension::KHR_MaterialsPbrSpecularGlossiness,
																 GLTF::EExtension::KHR_MaterialsUnlit,
																 GLTF::EExtension::KHR_LightsPunctual,
																 GLTF::EExtension::KHR_MaterialsClearCoat,
																 GLTF::EExtension::KHR_MaterialsTransmission,
																 GLTF::EExtension::KHR_MaterialsSheen,
																 GLTF::EExtension::KHR_MaterialsVariants,
																 GLTF::EExtension::KHR_MaterialsSpecular,
																 GLTF::EExtension::KHR_MaterialsIOR };

	void FAsset::Clear(uint32 BinBufferKBytes, uint32 ExtraBinBufferKBytes)
	{
		Name.Empty();

		Buffers.Empty();
		BufferViews.Empty();
		Accessors.Empty();
		Meshes.Empty();

		Scenes.Empty();
		Nodes.Empty();
		Cameras.Empty();
		Lights.Empty();
		LightsIES.Empty();
		Skins.Empty();
		Animations.Empty();

		Images.Empty();
		Samplers.Empty();
		Textures.Empty();
		Materials.Empty();

		Variants.Empty();

		ProcessedExtensions.Empty((int)EExtension::Count);
		ExtensionsUsed.Empty();
		ExtensionsRequired.Empty();
		Metadata.GeneratorName.Empty();
		Metadata.Extras.Empty();

		HasAbnormalInverseBindMatrices = false;

		if (BinData.Num() > 0)
		{
			BinData.Empty(BinBufferKBytes * 1024);
		}

		if (ExtraBinData.Num() > 0)
		{
			ExtraBinData.Empty(ExtraBinBufferKBytes * 1024);
		}

		UncompressedDracoBinData.Empty();
	}

	void FAsset::GenerateNames()
	{
		{
			const FString ScenePrefix = GLTFNodePrefixStaticHelper::GetScenePrefix(Name);
			for (size_t SceneIndex = 0; SceneIndex < Scenes.Num(); SceneIndex++)
			{
				FScene& Scene = Scenes[SceneIndex];

				Scene.UniqueId = ScenePrefix + FString::FromInt(SceneIndex);

				if (Scene.Name.IsEmpty())
				{
					Scene.Name = Scene.UniqueId;
				}

				UE::Interchange::SanitizeName(Scene.Name);
			}
		}

		{
			//Nodes/Joints need to have (case ignored) unique naming,
			// as Skeletons don't accept (casen ignored) identical bone names
			//For that reason we are making sure here that the Node names are unique.

			TSet<FString> Names;

			const FString NodePrefix = GLTFNodePrefixStaticHelper::GetNodePrefix(Name);
			const FString JointPrefix = GLTFNodePrefixStaticHelper::GetJointPrefix(Name);
			for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
			{
				FNode& Node = Nodes[NodeIndex];

				bool bIsJoint = Node.Type == FNode::EType::Joint;
				Node.UniqueId = (bIsJoint ? JointPrefix : NodePrefix);

				Node.UniqueId = Node.UniqueId + FString::FromInt(NodeIndex);

				if (Node.Name.IsEmpty())
				{
					Node.Name = Node.UniqueId;
				}

				UE::Interchange::SanitizeName(Node.Name, bIsJoint);

				if (Names.Contains(Node.Name))
				{
					//to make the name unique we encode the UID into the name:
					Node.Name += TEXT("_") + FMD5::HashAnsiString(*Node.UniqueId);
				}

				Names.Add(Node.Name);
			}
		}

		{
			const FString TexPrefix = GLTFNodePrefixStaticHelper::GetTexturePrefix(Name);
			for (int32 TextureIndex = 0; TextureIndex < Textures.Num(); ++TextureIndex)
			{
				FTexture& Tex = Textures[TextureIndex];

				Tex.UniqueId = TexPrefix + FString::FromInt(TextureIndex);

				if (!Tex.Name.IsEmpty())
				{
					// keep base part of the name as it was in gltf
				}
				else if (!Tex.Source.Name.IsEmpty())
				{
					Tex.Name = Tex.Source.Name;
				}
				else if (!Tex.Source.URI.IsEmpty())
				{
					//in case texture is embedded:
					if (Tex.Source.URI.StartsWith(TEXT("data:")))
					{
						Tex.Name = Tex.UniqueId;
					}
					else
					{
						Tex.Name = FPaths::GetBaseFilename(Tex.Source.URI);
					}
				}
				else
				{
					Tex.Name = Tex.UniqueId;
				}

				UE::Interchange::SanitizeName(Tex.Name);
			}
		}

		{
			const FString CameraPrefix = GLTFNodePrefixStaticHelper::GetCameraPrefix(Name);
			for (int32 CameraIndex = 0; CameraIndex < Cameras.Num(); ++CameraIndex)
			{
				FCamera& Camera = Cameras[CameraIndex];

				Camera.UniqueId = CameraPrefix + FString::FromInt(CameraIndex);

				if (Camera.Name.IsEmpty())
				{
					if (!Camera.Node.Name.IsEmpty())
					{
						Camera.Name = Camera.Node.Name; // cant be empty
					}
					else
					{
						Camera.Name = Camera.UniqueId;
					}
				}

				UE::Interchange::SanitizeName(Camera.Name);
			}
		}

		{
			const FString LightPrefix = GLTFNodePrefixStaticHelper::GetLightPrefix(Name);
			for (int32 LightIndex = 0; LightIndex < Lights.Num(); ++LightIndex)
			{
				FLight& Light = Lights[LightIndex];

				Light.UniqueId = LightPrefix + FString::FromInt(LightIndex);

				if (Light.Name.IsEmpty())
				{
					if (Light.Node && !Light.Node->Name.IsEmpty())
					{
						Light.Name = Light.Node->Name;
					}
					else
					{
						Light.Name = Light.UniqueId;
					}
				}

				UE::Interchange::SanitizeName(Light.Name);
			}
		}

		// General pattern here is that we'll have a Prefix that will be a filename (like MyFile). 
		// The name (display label) and the UniqueId of an object has been separated.
		// UniqueId will consist of: [Prefix]+[_ElementType_]+[ElementIndex]
		// Name will be the provided GLTF object.name, if present,
		// if Name is not present the UniqueId will be used as the Name.
		GLTF::GenerateNames(GLTFNodePrefixStaticHelper::GetMaterialPrefix(Name), Materials);
		GLTF::GenerateNames(GLTFNodePrefixStaticHelper::GetSkinPrefix(Name), Skins);
		GLTF::GenerateNames(GLTFNodePrefixStaticHelper::GetAnimationPrefix(Name), Animations);
		GLTF::GenerateNames(GLTFNodePrefixStaticHelper::GetImagePrefix(Name), Images);
		GLTF::GenerateNames(GLTFNodePrefixStaticHelper::GetMeshPrefix(Name), Meshes);
		GLTF::GenerateNames(GLTFNodePrefixStaticHelper::GetIESPrefix(Name), LightsIES);

		// Validate FName criteria for Materials Textures Meshes Animations (assets)
		GLTF::ValidateFNameCriteria(TEXT("Material_"), Materials);
		GLTF::ValidateFNameCriteria(TEXT("Texture_"), Textures);
		GLTF::ValidateFNameCriteria(TEXT("Mesh_"), Meshes);
		GLTF::ValidateFNameCriteria(TEXT("Animation_"), Animations);
		GLTF::ValidateFNameCriteria(TEXT("TextureIES_"), LightsIES);

		//Generate MorphTarget Names:
		//MorphTargetNames have to be unique across meshes as well:
		TSet<FString> MorphTargetNamesUniquenessCheckAcrossMeshes;
		int32 MorphTargetCounterAcrossMeshes = 0;
		for (int32 MeshIndex = 0; MeshIndex < Meshes.Num(); MeshIndex++)
		{
			if (Meshes[MeshIndex].Primitives.Num() > 0)
			{
				TSet<FString> MorphTargetNamesUniquenessCheck; //per mesh

				for (const FString& MorphTargetName : Meshes[MeshIndex].MorphTargetNames)
				{
					MorphTargetNamesUniquenessCheckAcrossMeshes.Add(MorphTargetName);
					MorphTargetCounterAcrossMeshes++;

					//validate uniqueness of MorphTargetNames
					MorphTargetNamesUniquenessCheck.Add(MorphTargetName);
				}

				if (MorphTargetNamesUniquenessCheck.Num() != Meshes[MeshIndex].MorphTargetNames.Num())
				{
					Meshes[MeshIndex].MorphTargetNames.Empty();
				}
			}
		}
		bool bReBuildMorphTargetNames = MorphTargetNamesUniquenessCheckAcrossMeshes.Num() != MorphTargetCounterAcrossMeshes;

		for (int32 MeshIndex = 0; MeshIndex < Meshes.Num(); MeshIndex++)
		{
			if (Meshes[MeshIndex].Primitives.Num() > 0)
			{
				//at this point the NumberOfMorphTargets across primitives have been validated (they have to be equal)
				//Note: All primitives MUST have the same number of morph targets in the same order.
				
				if (bReBuildMorphTargetNames)
				{
					Meshes[MeshIndex].MorphTargetNames.Empty();
				}

				//check if number of morph targets and the number of morphtarget names:
				//NumberOfMorphTargetsPerPrimitive will return the first Primitive's MorphTarget's count,
				//		In case Primitives have varying MorphTarget counts then the ValidationCheck will report false.
				int32 NumberOfMorphTargets = Meshes[MeshIndex].NumberOfMorphTargetsPerPrimitive();
				if (NumberOfMorphTargets != Meshes[MeshIndex].MorphTargetNames.Num())
				{
					Meshes[MeshIndex].MorphTargetNames.Empty();
				}

				//if morph target names failed a criteria above, generate unique names:
				if (Meshes[MeshIndex].MorphTargetNames.IsEmpty())
				{
					for (int32 MorphTargetIndex = 0; MorphTargetIndex < NumberOfMorphTargets; MorphTargetIndex++)
					{
						Meshes[MeshIndex].MorphTargetNames.Add(Meshes[MeshIndex].UniqueId + TEXT("_") + LexToString(MorphTargetIndex) + TEXT("_MorphTarget"));
					}

					Meshes[MeshIndex].GenerateIsValidCache(false);
				}
			}
		}

		//Runs last: it reads the validity caches settled above.
		ResolveSharedMeshGeometry();
	}

	void FAsset::ResolveSharedMeshGeometry()
	{
		//Only a mesh some node instantiates takes part. Sharing puts the material difference on the instancing node,
		//so a mesh with no node to carry one has nothing to gain: it is imported in its own right either way, and
		//being in a group would only cost it its own material slot names.
		TSet<int32> InstancedMeshIndices;
		for (const FNode& Node : Nodes)
		{
			InstancedMeshIndices.Add(Node.MeshIndex);
		}

		//Keyed on the signature hash as a string, FMD5Hash cannot be a TMap key as it has no GetTypeHash.
		TMap<FString, TArray<int32>> MeshIndicesPerSignature;

		for (int32 MeshIndex = 0; MeshIndex < Meshes.Num(); ++MeshIndex)
		{
			const FMesh& Mesh = Meshes[MeshIndex];

			//A mesh carrying material variants does not take part at all. Sharing can leave a member with more
			//material slots than it would have had alone, as a coarser member takes on the source's section count,
			//and the variant capture the glTF translator emits does not name the slot it applies to: the consumer
			//resolves such a capture only while the component has exactly one slot, and silently records nothing
			//otherwise. Changing a slot count underneath one would make the variant stop applying, so these meshes
			//keep importing exactly as they do today.
			//
			//Neither does a mesh carrying morph targets. A group has one set of morph target names - the source's -
			//and an AnimSequence identifies a morph curve by name, so two instances of one group rigged to the same
			//skeleton have nowhere to put a weight animation each: the second overwrites the first and both deform
			//alike. Per member morph targets would need a mesh node per member, which is not sharing at all, so
			//there is no version of this that keeps both.
			if (!Mesh.IsValid() || !InstancedMeshIndices.Contains(MeshIndex) || HasVariantMappings(Mesh)
				|| Mesh.MorphTargetNames.Num() > 0)
			{
				continue;
			}

			//Note: skinned meshes are grouped as well. Which skin a mesh is used with is not a property of the mesh
			//and so plays no part here, it is the consumer that pairs a group with a skin: the joint influences are
			//part of the signature, so the whole group resolves the same joint indices through whichever skin
			//instantiates it.
			MeshIndicesPerSignature.FindOrAdd(LexToString(Mesh.GetSignatureHash())).Add(MeshIndex);
		}

		TArray<int32> Candidates;
		TArray<int32> SlotMaterialIndices;
		TMap<int32, int32> SlotCountPerMeshIndex;

		for (const TPair<FString, TArray<int32>>& GeometryGroup : MeshIndicesPerSignature)
		{
			//Holding the same geometry only makes these meshes candidates. Whether one of them can stand in for
			//another is up to their materials, so a bucket can yield several groups, or none at all.
			Candidates = GeometryGroup.Value;

			SlotCountPerMeshIndex.Reset();

			for (const int32 MeshIndex : Candidates)
			{
				Meshes[MeshIndex].GetSlotOrderedMaterialIndices(SlotMaterialIndices);
				SlotCountPerMeshIndex.Add(MeshIndex, SlotMaterialIndices.Num());
			}

			//Finest first: a source needs slots at least as fine as those of every member it hosts, so ordering the
			//candidates by slot count means whichever one we reach still unassigned is a mesh that nothing after it
			//can be finer than. StableSort leaves ties in the ascending mesh index the bucket was built in, so the
			//outcome never depends on the order the file happens to list its meshes in.
			//Ordering matters beyond the tie break: taken in index order a one slot mesh would be tried as a source
			//first, host nobody, and be gone before the two slot mesh that could have hosted it got its turn.
			Candidates.StableSort([&SlotCountPerMeshIndex](const int32 LeftMeshIndex, const int32 RightMeshIndex)
				{
					return SlotCountPerMeshIndex[LeftMeshIndex] > SlotCountPerMeshIndex[RightMeshIndex];
				});

			for (int32 SourceCandidateIndex = 0; SourceCandidateIndex < Candidates.Num(); ++SourceCandidateIndex)
			{
				const int32 GroupSourceMeshIndex = Candidates[SourceCandidateIndex];

				if (Meshes[GroupSourceMeshIndex].IsSharedGeometry())
				{
					//Hosted by an earlier source already, and a member is never finer than its source, so anything
					//this mesh could host that source can host too and has already been offered.
					continue;
				}

				bool bHostsAnyMember = false;

				//Only the candidates after this one, as everything before it either hosts it or was already tried
				//against it. A source that ends up hosting nobody simply shares nothing, and the candidates it could
				//not host go on to try among themselves further down this same loop.
				for (int32 MemberCandidateIndex = SourceCandidateIndex + 1; MemberCandidateIndex < Candidates.Num(); ++MemberCandidateIndex)
				{
					const int32 MeshIndex = Candidates[MemberCandidateIndex];

					if (Meshes[MeshIndex].IsSharedGeometry() || !CanShareMaterialSlots(Meshes[GroupSourceMeshIndex], Meshes[MeshIndex], Materials))
					{
						continue;
					}

					//Note: the member keeps its own morph target names, even though the group is imported as the
					//source mesh alone and so only the source's morph targets ever become nodes. Naming those nodes
					//is the consumer's business, as only the consumer knows which mesh it built a node from: it
					//reads the names off the source where it shared the geometry, and off the mesh itself where it
					//did not. Counts are equal either way, the signature covers each primitive's morph targets.
					Meshes[MeshIndex].SourceMeshIndex = GroupSourceMeshIndex;
					bHostsAnyMember = true;
				}

				if (bHostsAnyMember)
				{
					//Set on the source as well, so that IsSharedGeometry() is true for every member of the group,
					//and only once it has a member, as that is also what marks a candidate as settled here.
					Meshes[GroupSourceMeshIndex].SourceMeshIndex = GroupSourceMeshIndex;
				}
			}
		}
	}

	int32 FAsset::ResolveSourceMeshIndex(int32 MeshIndex) const
	{
		if (!Meshes.IsValidIndex(MeshIndex))
		{
			return INDEX_NONE;
		}

		const FMesh& Mesh = Meshes[MeshIndex];
		if (!Mesh.IsSharedGeometry())
		{
			return MeshIndex;
		}

		//ResolveSharedMeshGeometry only ever writes an index it has iterated, so a member naming no mesh is a
		//broken invariant of this class rather than bad input from the caller.
		if (!ensure(Meshes.IsValidIndex(Mesh.SourceMeshIndex)))
		{
			return MeshIndex;
		}

		return Mesh.SourceMeshIndex;
	}

	void FAsset::GetRootNodes(TArray<int32>& NodeIndices)
	{
		TMap<int32, uint32> VisitCount;
		VisitCount.Reserve(Nodes.Num());
		for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
		{
			for (int32 ChildIndex : Nodes[NodeIndex].Children)
			{
				uint32* Found = VisitCount.Find(ChildIndex);
				if (Found)
				{
					(*Found)++;
				}
				else
				{
					VisitCount.Add(ChildIndex) = 1;
				}
			}
		}

		NodeIndices.Empty();
		for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
		{
			if (!VisitCount.Contains(NodeIndex))
				NodeIndices.Add(NodeIndex);
			else
				ensure(VisitCount[NodeIndex] == 1);
		}
	}

	FAsset::EValidationCheck FAsset::ValidationCheck() const
	{
		int32 Res = EValidationCheck::Valid;
		if (Meshes.FindByPredicate([](const FMesh& Mesh) { return !Mesh.IsValid(); }))
		{
			Res |= InvalidMeshPresent;
		}
		
		if (Nodes.FindByPredicate([this](const FNode& Node)
			{
				if (Node.MeshIndex != INDEX_NONE)
				{
					//check Mesh index validity:
					if (!Meshes.IsValidIndex(Node.MeshIndex))
					{
						return false;
					}

					//Check Morph Target Weights:
					//	Number of MorphTargets across primitives are validated in Mesh.IsValid.
					if (Node.MorphTargetWeights.Num() > 0 && (Node.MorphTargetWeights.Num() != Meshes[Node.MeshIndex].NumberOfMorphTargetsPerPrimitive()))
					{
						return false;
					}
				}

				return !Node.Transform.IsValid();
			}))
		{
			Res |= InvalidNodePresent;
		}

		// TODO: lots more validation

		// TODO: verify if image format is PNG or JPEG

		return static_cast<EValidationCheck>(Res);
	}

	const TCHAR* ToString(EExtension Extension)
	{
		switch (Extension)
		{
			case GLTF::EExtension::KHR_MaterialsPbrSpecularGlossiness:
				return TEXT("KHR_materials_pbrSpecularGlossiness");
			case GLTF::EExtension::KHR_MaterialsUnlit:
				return TEXT("KHR_materials_unlit");
			case GLTF::EExtension::KHR_MaterialsClearCoat:
				return TEXT("KHR_materials_clearcoat");
			case GLTF::EExtension::KHR_MaterialsTransmission:
				return TEXT("KHR_materials_transmission");
			case GLTF::EExtension::KHR_MaterialsSheen:
				return TEXT("KHR_materials_sheen");
			case GLTF::EExtension::KHR_MaterialsVariants:
				return TEXT("KHR_materials_variants");
			case GLTF::EExtension::KHR_MaterialsIOR:
				return TEXT("KHR_materials_ior");
			case GLTF::EExtension::KHR_MaterialsSpecular:
				return TEXT("KHR_materials_specular");
			case GLTF::EExtension::KHR_MaterialsEmissiveStrength:
				return TEXT("KHR_materials_emissive_strength");
			case GLTF::EExtension::KHR_MaterialsIridescence:
				return TEXT("KHR_materials_iridescence");
			case GLTF::EExtension::KHR_MaterialsAnisotropy:
				return TEXT("KHR_materials_anisotropy");
			case GLTF::EExtension::KHR_MaterialsVolume:
				return TEXT("KHR_materials_volume");
			case GLTF::EExtension::KHR_TextureTransform:
				return TEXT("KHR_texture_transform");
			case GLTF::EExtension::KHR_DracoMeshCompression:
				return TEXT("KHR_draco_mesh_compression");
			case GLTF::EExtension::KHR_LightsPunctual:
				return TEXT("KHR_lights_punctual");
			case GLTF::EExtension::KHR_Lights:
				return TEXT("KHR_lights");
			case GLTF::EExtension::EXT_LightsIES:
				return TEXT("EXT_lights_ies");
			case GLTF::EExtension::KHR_Blend:
				return TEXT("KHR_blend");
			case GLTF::EExtension::MSFT_TextureDDS:
				return TEXT("MSFT_texture_dds");
			case GLTF::EExtension::MSFT_PackingNormalRoughnessMetallic:
				return TEXT("MSFT_packing_normalRoughnessMetallic");
			case GLTF::EExtension::MSFT_PackingOcclusionRoughnessMetallic:
				return TEXT("MSFT_packing_occlusionRoughnessMetallic");
			case GLTF::EExtension::KHR_MeshQuantization:
				return TEXT("KHR_mesh_quantization");
			case GLTF::EExtension::Count:
				ensure(false);
			default:
				return TEXT("UnknwonExtension");
		}
	}

	FAccessor& FAsset::CreateBuffersForAccessorIndex(uint32 AccessorIndex)
	{
		if (!Accessors.IsValidIndex(AccessorIndex))
		{
			static FAccessor EmptyAccessor;
			return EmptyAccessor;
		}

		FAccessor& Accessor = Accessors[AccessorIndex];

		uint32 NumberOfComponents = Accessor.NumberOfComponents;
		uint32 Stride = Accessor.ByteStride;
		uint32 Count = Accessor.Count;
		uint64 BufferSize = static_cast<uint64>(Stride) * Count;

		//Create Storage for Binary Data
		TArray64<uint8>& BinaryData = UncompressedDracoBinData.AddDefaulted_GetRef();
		BinaryData.Reserve(BufferSize);
		BinaryData.SetNumUninitialized(BufferSize);

		//Create Buffer
		FBuffer Buffer(BufferSize);
		Buffer.Data = BinaryData.GetData();

		//create UncompressedBufferView
		FBufferView UncompressedBufferView(Buffer, 0, BufferSize, Stride);

		//Set the new FBufferView on the FAccessor:
		Accessor.BufferView = UncompressedBufferView;

		return Accessor;
	}
}  // namespace GLTF
