// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "FbxAPI.h"
#include "FbxInclude.h"
#include "HAL/CriticalSection.h"
#include "InterchangeResultsContainer.h"


#define FBX_METADATA_PREFIX TEXT("FBX.")
#define INVALID_UNIQUE_ID 0xFFFFFFFFFFFFFFFF

namespace UE::Interchange
{
	struct FAnimationPayloadData;
	struct FImportImage;
	namespace Private
	{
		class FPayloadContextBase;
		struct FFbxHelper;
	}
}

namespace UE::Interchange::Private
{
	class FFbxParser : public IFbxParser
	{
	public:
		explicit FFbxParser(TWeakObjectPtr<UInterchangeResultsContainer> InResultsContainer, const std::atomic<bool>& bInCancelRequested)
			: IFbxParser(bInCancelRequested)
			, ResultsContainer(InResultsContainer)
		{
		}

		virtual const TCHAR* GetName() override
		{
			return TEXT("FBXSDK");
		}

		virtual ~FFbxParser();

		virtual void Reset() override;

		virtual void SetResultContainer(UInterchangeResultsContainer* Result) override
		{
			ResultsContainer = Result;
		}

		virtual void SetConvertSettings(const bool InbConvertScene, const bool InbForceFrontXAxis, const bool InbConvertSceneUnit, const bool InbKeepFbxNamespace, const bool InbConsiderClusterBeforePoseForMeshBindPose) override
		{
			bConvertScene = InbConvertScene;
			bForceFrontXAxis = InbForceFrontXAxis;
			bConvertSceneUnit = InbConvertSceneUnit;
			bKeepFbxNamespace = InbKeepFbxNamespace;
			bConsiderClusterBeforePoseForMeshBindPose = InbConsiderClusterBeforePoseForMeshBindPose;
		}

		//return the fbx helper for this parser
		const TSharedPtr<FFbxHelper> GetFbxHelper();

		/* Load an fbx file into the fbx sdk. See IFbxParser::LoadFbxFile for the meaning of the result. */
		virtual ELoadResultType LoadFbxFile(const FString& Filename, UInterchangeBaseNodeContainer& NodeContainer) override;

		/* Extract the fbx data from the sdk into our node container */
		virtual void FillContainerWithFbxScene(UInterchangeBaseNodeContainer& NodeContainer) override;

		/* Extract the fbx data from the sdk into our node container */
		virtual bool FetchPayloadData(const FString& PayloadKey, const FString& PayloadFilepath) override;

		/* Extract the fbx mesh data from the sdk into our node container */
		virtual bool FetchMeshPayloadData(const FString& PayloadKey, const FTransform& MeshGlobalTransform, const FString& PayloadFilepath) override;
#if WITH_ENGINE
		virtual bool FetchMeshPayloadData(const FString& PayloadKey, const FTransform& MeshGlobalTransform, FMeshPayloadData& OutMeshPayloadData) override;
#endif

		/* Extract the fbx data from the sdk into our node container
		* @Param PayloadQueries - Will be grouped based on their TimeDescription Hashes (so that we acquire the same timings in one iteration, avoiding cache rebuilds)
		*/
		virtual bool FetchAnimationBakeTransformPayload(const TArray<UE::Interchange::FAnimationPayloadQuery>& PayloadQueries, const FString& ResultFolder, FCriticalSection* ResultPayloadsCriticalSection, TAtomic<int64>& UniqueIdCounter, TMap<FString, FString>& ResultPayloads/*PayloadUniqueID to FilePath*/) override;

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

		FbxScene* GetSDKScene() { return SDKScene; }

		double GetFrameRate() { return FrameRate; }

		bool IsCreatorBlender() { return bCreatorIsBlender; }

		const FString& GetSourceFilename() const { return SourceFilename; }

		bool GetUseFbxClustersForBindPoseMatrices() const { return bConsiderClusterBeforePoseForMeshBindPose; }

		FbxAMatrix JointOrientationMatrix;

		/** Gets the Root Joint Node aka the Skeleton node. */
		FbxNode* GetSkeletonNode(FbxNode* Link);

		/**
			* Critical section to avoid getting multiple payload in same time.
			* The FBX evaluator use a cache mechanism for evaluating global transform that is not thread safe.
			* There si other stuff in the sdk which are not thread safe, so all fbx payload should be fetch one by one
			*/
		FCriticalSection PayloadCriticalSection;

		static bool FbxProgressCallback(void* Arguments, float Percentage, const char* Status);

	private:

		void EnsureNodeNameAreValid(const FString& BaseFilename);
		void CleanupFbxData();
		void ProcessExtraInformation(UInterchangeBaseNodeContainer& NodeContainer);

		/**
			* Independently parses Filename with ufbx (never writes embedded content to disk, keeps it
			* in memory) purely to check every embedded file ufbx reports for this file, including the
			* "Embedding"/"File" manifest entries the Autodesk SDK extracts to disk but that are not
			* attached to any object or property: neither the Autodesk SDK's own FbxEmbeddedFileCallback
			* nor FbxEmbeddedFilesAccumulator ever see those entries (both are scoped to object-attached
			* content), so they cannot be observed or intercepted from outside the SDK's own extraction.
			* Returns false if any embedded filename would resolve outside the file's own directory, so
			* the caller can refuse to hand the file to the Autodesk SDK importer at all.
			*/
		bool HasNoOutOfBoundsEmbeddedFile(const FString& Filename) const;

		TWeakObjectPtr<UInterchangeResultsContainer> ResultsContainer;
		FbxManager* SDKManager = nullptr;
		FbxScene* SDKScene = nullptr;
		FbxImporter* SDKImporter = nullptr;
		FbxGeometryConverter* SDKGeometryConverter = nullptr;
		FbxIOSettings* SDKIoSettings = nullptr;
		FString SourceFilename;
		TMap<FString, TSharedPtr<FPayloadContextBase>> PayloadContexts;
		TSharedPtr<FFbxHelper> FbxHelper;

		//For PivotReset and Animation Conversion:
		double FrameRate = 30.0;

		//Convert settings
		bool bConvertScene = true;
		bool bForceFrontXAxis = false;
		bool bConvertSceneUnit = true;
		bool bKeepFbxNamespace = false;
		bool bCreatorIsBlender = false;
		bool bConsiderClusterBeforePoseForMeshBindPose = false;

		struct FileDetails
		{
			FString FbxFileVersion;
			FString FbxFileCreator;
			FString ApplicationName;
			FString ApplicationVersion;
			FString ApplicationVendor;
			FString UnitSystem;
			FString AxisDirection;
			FString FrameRate;
		} FileDetails;

	};
}//ns UE::Interchange::Private
