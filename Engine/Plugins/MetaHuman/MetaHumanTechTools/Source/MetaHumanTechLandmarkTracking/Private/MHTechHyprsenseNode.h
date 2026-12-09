// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "MHTechHyprsenseNodeBase.h"

#define UE_API METAHUMANTECHLANDMARKTRACKING_API

namespace UE::MetaHuman::Pipeline
{
	class FMHTechHyprsenseNode : public FMHTechHyprsenseNodeBase
	{
	public:
		UE_API FMHTechHyprsenseNode(const FString& InName);

		UE_API virtual bool Start(const TSharedPtr<FPipelineData>& InPipelineData) override;
		UE_API virtual bool Process(const TSharedPtr<FPipelineData>& InPipelineData) override;

		UE_DEPRECATED(5.8, "SetTrackers with GPU interface is deprecated. Use SetTrackers with RunSync interface instead.")
		UE_API bool SetTrackers(const TSharedPtr<UE::NNE::IModelInstanceGPU>& InFaceTracker, const TSharedPtr<UE::NNE::IModelInstanceGPU>& InFaceDetector,
			const TSharedPtr<UE::NNE::IModelInstanceGPU>& InEyebrowTracker, const TSharedPtr<UE::NNE::IModelInstanceGPU>& InEyeTracker,
			const TSharedPtr<UE::NNE::IModelInstanceGPU>& InLipsTracker, const TSharedPtr<UE::NNE::IModelInstanceGPU>& InLipZipTracker,
			const TSharedPtr<UE::NNE::IModelInstanceGPU>& InNasolabialNoseTracker, const TSharedPtr<UE::NNE::IModelInstanceGPU>& InChinTracker,
			const TSharedPtr<UE::NNE::IModelInstanceGPU>& InTeethTracker, const TSharedPtr<UE::NNE::IModelInstanceGPU>& InTeethConfidenceTracker);

		UE_API bool SetTrackers(const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InFaceTracker,
			const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InFaceDetector, const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InEyebrowTracker,
			const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InEyeTracker, const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InLipsTracker,
			const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InLipZipTracker, const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InNasolabialNoseTracker,
			const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InChinTracker, const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InTeethTracker,
			const TSharedPtr<UE::NNE::IModelInstanceRunSync>& InTeethConfidenceTracker);

		bool bAddSparseTrackerResultsToOutput = true;
	};

}

#undef UE_API
