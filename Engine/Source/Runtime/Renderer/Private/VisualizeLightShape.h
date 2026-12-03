// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FRDGBuilder;
class FViewInfo;
struct FSceneTextures;
struct FSeparateTranslucencyDimensions;
struct FTranslucencyPassResourcesMap;

namespace VisualizeLightShape
{
	struct FLightInfo
	{
		uint16 ForwardLightIndex;
		uint16 LightType;
	};

	struct FSortKey
	{
		union
		{
			struct 
			{
				FLightInfo LightData;
				float Distance;
			};
			uint64 Packed;
		};

		bool operator<(const FSortKey& Other) const
		{
			return Packed < Other.Packed;
		}
	};

	class FViewState
	{
	public:
		double LastToggleTime = 0.0;
	};

	void Shutdown();

	bool UpdateLastToggleTime(FViewInfo& View);

	void Render(
		FRDGBuilder& GraphBuilder,
		TArrayView<const FViewInfo> Views,
		const FSceneTextures& SceneTextures,
		const FTranslucencyPassResourcesMap& TranslucencyResourceMap,
		const FSeparateTranslucencyDimensions& SeparateTranslucencyDimensions);
}