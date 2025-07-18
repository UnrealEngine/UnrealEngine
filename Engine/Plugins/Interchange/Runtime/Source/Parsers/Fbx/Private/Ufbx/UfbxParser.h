// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InterchangeResultsContainer.h"
#include "InterchangeSceneNode.h"

#define UFBX_NO_SKINNING_EVALUATION
// also might do #define UFBX_MINIMAL and enable what's needed
#include <ufbx.h>

// todo: move IFbxParser to separate file and include IFbxParser.h instead
#include "FbxAPI.h"

#include "MeshDescription.h"

namespace UE::Interchange::Private
{
	struct FPayloadContext
	{
		enum EKind
		{
			Element,
			SkinnedMesh,
			Morph,
			AnimationSkinned,
		};

		FPayloadContext() = delete;
		FPayloadContext(const EKind InKind, const uint32 InIndex)
			: Kind(InKind)
			, Index(InIndex)
		{
		}

		EKind Kind;
		uint32 Index;
	};

	struct FMorph
	{
		uint32 MeshElement;
		uint32 BlendShapeElement;
	};

	struct FSkeletalAnimationPayloadContext
	{
		FString NodeUid;
		int32 AnimStackIndex;
		int32 BakedNodeIndex;
		ufbx_shared_ptr<ufbx_baked_anim> BakedAnim;
	};

	class FUfbxParser: public IFbxParser, public FNoncopyable
	{
	public:
		explicit FUfbxParser(TWeakObjectPtr<UInterchangeResultsContainer> InResultsContainer);
		~FUfbxParser();

		virtual const TCHAR* GetName() override { return TEXT("uFBX"); }

		virtual bool IsThreadSafe() override { return true; }

		virtual void SetResultContainer(UInterchangeResultsContainer* Result) override;
		virtual void SetConvertSettings(const bool InbConvertScene, const bool InbForceFrontXAxis, const bool InbConvertSceneUnit, const bool InbKeepFbxNamespace)  override
		{
			// todo: 
		}

		virtual bool LoadFbxFile(const FString& Filename, UInterchangeBaseNodeContainer& NodeContainer) override;

		/* Extract the fbx data from the sdk into our node container */
		virtual void FillContainerWithFbxScene(UInterchangeBaseNodeContainer& NodeContainer) override;

		/* Extract the fbx data from the sdk into our node container */
		virtual bool FetchPayloadData(const FString& PayloadKey, const FString& PayloadFilepath) override {	return false; }

		/* Extract the fbx mesh data from the sdk into our node container */
		virtual bool FetchMeshPayloadData(const FString& PayloadKey, const FTransform& MeshGlobalTransform, const FString& PayloadFilepath) override;
#if WITH_ENGINE
		virtual bool FetchMeshPayloadData(const FString& PayloadKey, const FTransform& MeshGlobalTransform, FMeshPayloadData& OutMeshPayloadData) override;
		virtual bool FetchTexturePayload(const FString& PayloadKey, TOptional<TArray64<uint8>>& OutTexturePayloadData) override;
#endif

		/* Extract the fbx data from the sdk into our node container
		* @Param PayloadQueries - Will be grouped based on their TimeDescription Hashes (so that we acquire the same timings in one iteration, avoiding cache rebuilds)
		*/
		virtual bool FetchAnimationBakeTransformPayload(const TArray<UE::Interchange::FAnimationPayloadQuery>& PayloadQueries, const FString& ResultFolder, FCriticalSection* ResultPayloadsCriticalSection, TAtomic<int64>& UniqueIdCounter, TMap<FString, FString>& ResultPayloads/*PayloadUniqueID to FilePath*/) override;

		virtual void Reset() override;

		FString SourceFilename;
		TWeakObjectPtr<UInterchangeResultsContainer> ResultsContainer;

		// todo: Messages functionality is a copy of FFbxParser's, maybe share
		/**
		 * This function is used to add the given message object directly into the results for this operation.
		 */
		template <typename T>
		T* AddMessage() const
		{
			check(ResultsContainer.IsValid());
			T* Item = ResultsContainer->Add<T>();
			Item->SourceAssetName = SourceFilename;
			return Item;
		}


		void AddMessage(UInterchangeResult* Item) const
		{
			check(ResultsContainer.IsValid());
			ResultsContainer->Add(Item);
			Item->SourceAssetName = SourceFilename;
		}

		FString GetElementName(const ufbx_element& Element, bool bIsJoint = false) const;
		FString GetMeshName(const ufbx_element& Mesh) const;
		FString GetNodeUid(const ufbx_node& Node) const;
		FString GetMeshUid(const ufbx_element& Node) const;
		FName GetMaterialName(const ufbx_material& Material) const;

		ufbx_scene* Scene = nullptr;

		struct FPayloadContexts
		{
			void Reset()
			{
				PayloadContexts.Reset();
				MorphPayloads.Reset();
			}

			void Add(const FString& PayloadKey, const FPayloadContext& Payload)
			{
				PayloadContexts.Add(PayloadKey, Payload);
			}

			void Add(const FString& MorphTargetPayLoadKey, const FMorph& Morph)
			{
				int32 MorphId = MorphPayloads.Add(Morph);
				PayloadContexts.Add(MorphTargetPayLoadKey, FPayloadContext(FPayloadContext::Morph, MorphId));
			}

			bool Contains(const FString& PayloadKey)
			{
				return PayloadContexts.Contains(PayloadKey);
			}

			FPayloadContext* Find(const FString& PayloadKey)
			{
				return PayloadContexts.Find(PayloadKey);
			}

			FMorph* GetMorph(const FPayloadContext* PayloadPtr)
			{
				if (!ensure(PayloadPtr && PayloadPtr->Kind==FPayloadContext::Morph))
				{
					return nullptr;
				}

				return &MorphPayloads[PayloadPtr->Index];
			}

			void Add(const FString& PayloadKey, const FSkeletalAnimationPayloadContext& Payload)
			{
				int32 PayloadId = SkeletalAnimations.Add(Payload);
				PayloadContexts.Add(PayloadKey, FPayloadContext(FPayloadContext::AnimationSkinned, PayloadId));
			}

			const FSkeletalAnimationPayloadContext& GetAnimation(const FPayloadContext& Payload)
			{
				return SkeletalAnimations[Payload.Index];
			}

			TMap<FString, FPayloadContext> PayloadContexts;

			// Payloads that a simple ufbx elements
			TArray<FMorph> MorphPayloads;
			TArray<FSkeletalAnimationPayloadContext> SkeletalAnimations;
			

		};

		TMap<uint32_t, UInterchangeSceneNode*> ElementIdToSceneNode;
		FPayloadContexts PayloadContexts;

	};
}
