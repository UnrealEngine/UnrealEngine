// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "HAL/Platform.h"
#include "InterchangeResultsContainer.h"
#include "Math/MathFwd.h"
#include "Misc/Optional.h"
#include "Templates/Atomic.h"

#include <atomic>

namespace UE::Interchange
{
	struct FAnimationPayloadQuery;
#if WITH_ENGINE
	struct FMeshPayloadData;
#endif
}

class UInterchangeBaseNodeContainer;

#define CHECK_CANCELED() \
if (Parser.IsCancelRequested()) \
{ \
	return; \
}

namespace UE::Interchange::Private
{
	class IFbxParser
	{
	public:
		enum class ELoadResultType : uint8
		{
			Success = 0,
			Failed = 1,
			Cancelled = 2,
		};

		explicit IFbxParser(const std::atomic<bool>& bInCancelRequested)
			: bCancelRequested(bInCancelRequested)
		{
		}

		virtual ~IFbxParser() = default;

		virtual const TCHAR* GetName() = 0;

		virtual bool IsThreadSafe() { return false; }

		virtual void SetResultContainer(UInterchangeResultsContainer* Result) = 0;
		virtual void SetConvertSettings(const bool InbConvertScene, const bool InbForceFrontXAxis, const bool InbConvertSceneUnit, const bool InbKeepFbxNamespace, const bool InbConsiderClusterBeforePoseForMeshBindPose) = 0;

		/*
			* Load an fbx file into the fbx sdk
			* @return Returns:
			*      - ELoadResultType::Failed if the file could not be load.
			*      - ELoadResultType::Cancelled if load was interrupted.
			*      - ELoadResultType::Success otherwise.
			*/
		virtual ELoadResultType LoadFbxFile(const FString& Filename, UInterchangeBaseNodeContainer& NodeContainer) = 0;

		/* Extract the fbx data from the sdk into our node container */
		virtual void FillContainerWithFbxScene(UInterchangeBaseNodeContainer& NodeContainer) = 0;

		/* Extract the fbx data from the sdk into our node container */
		virtual bool FetchPayloadData(const FString& PayloadKey, const FString& PayloadFilepath) = 0;

		/* Extract the fbx mesh data from the sdk into our node container */
		virtual bool FetchMeshPayloadData(const FString& PayloadKey, const FTransform& MeshGlobalTransform, const FString& PayloadFilepath) = 0;
#if WITH_ENGINE
		virtual bool FetchMeshPayloadData(const FString& PayloadKey, const FTransform& MeshGlobalTransform, FMeshPayloadData& OutMeshPayloadData) = 0;
		virtual bool FetchTexturePayload(const FString& PayloadKey, TOptional<TArray64<uint8>>& OutTexturePayloadData) { return false; }
#endif

		/* Extract the fbx data from the sdk into our node container
		* @Param PayloadQueries - Will be grouped based on their TimeDescription Hashes (so that we acquire the same timings in one iteration, avoiding cache rebuilds)
		*/
		virtual bool FetchAnimationBakeTransformPayload(const TArray<UE::Interchange::FAnimationPayloadQuery>& PayloadQueries, const FString& ResultFolder, FCriticalSection* ResultPayloadsCriticalSection, TAtomic<int64>& UniqueIdCounter, TMap<FString, FString>& ResultPayloads/*PayloadUniqueID to FilePath*/) = 0;
		virtual void Reset() = 0;

		bool IsCancelRequested() const { return bCancelRequested.load(); }

	protected:
		const std::atomic<bool>& bCancelRequested;
	};
}//ns UE::Interchange::Private
