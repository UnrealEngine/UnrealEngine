// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "Colors/VerseColor.h"
#include "GameFramework/Actor.h"
#include "SpatialMath/Vector3.h"
#include "UpdateConnector.h"
#include "Engine/Scene.h"

#include "Misc/NotNull.h"
#include "UObject/ObjectPtr.h"

#include "SceneGraph.RenderSettings.render_settings_volume_component.gen.h"

#define UE_API COMPONENT_API

class UPostProcessComponent;
class UWorld;

namespace verse 
{
class transform_component;
class mesh_component;

class render_settings_volume_component : public component
{
	RENDER_SETTINGS_VOLUME_COMPONENT_DEF();

public:

	// Implement component interface
	UE_API virtual void OnInitializedInternal() override;
	UE_API virtual void OnUninitializingInternal() override;
	UE_API virtual void OnAddedToSceneInternal() override;
	UE_API virtual void OnRemovingFromSceneInternal() override;

	// Implement enableable interface
	UE_API void Enable();
	UE_API void Disable();
	UE_API TOptional<EVerseTrue> IsEnabled();

	// Properties

	/* Priority */
public:
	UE_API FVerseRational GetPriority(Eaccessor);
	UE_API void SetPriority(Eaccessor, FVerseRational InValue);
private: 
	UE_API void OnRep__Priority();
	void UpdatePriority(FPostProcessSettings& PostProcessSettings, FVerseRational const& InValue);
	verse::TPtr<FVerseRational> _Priority;

	/* BlendRadius */
public:
	UE_API double GetBlendRadius(Eaccessor);
	UE_API void SetBlendRadius(Eaccessor, double InValue);
private:
	UE_API void OnRep__BlendRadius();
	void UpdateBlendRadius(FPostProcessSettings& PostProcessSettings, double const& InValue);
	verse::TPtr<double> _BlendRadius;

	/* BlendWeight */
public:
	UE_API double GetBlendWeight(Eaccessor);
	UE_API void SetBlendWeight(Eaccessor, double InValue);
private:
	UE_API void OnRep__BlendWeight();
	void UpdateBlendWeight(FPostProcessSettings& PostProcessSettings, double const& InValue);
	verse::TPtr<double> _BlendWeight;

	// C++ API
public:
	FPostProcessSettings* GetPostProcessSettings();

private:
	template<typename TLambda>
	void AccessPostProcessSettings(TLambda Lambda)
	{
		FPostProcessSettings* Settings = GetPostProcessSettings();
		if (Settings)
			Lambda(*Settings);
	}

	/** Cache pointer of this entity transform component */
	TWeakObjectPtr<transform_component> TransformComponent {};
	void UpdateTransform(float DeltaTime);

	FUpdateConnector UpdateTransformConnector;

	TObjectPtr<UPostProcessComponent> PostProcessComponent = nullptr;
	UPostProcessComponent* SpawnPostProcessActor(TNotNull<UWorld*> World);

	verse::TPtr<bool> _IsEnabled;
	void UpdateEnabled();

	void UpdateBounds();

	void UpdateAllProperties();

	void RefreshPPVOrder();
};

} // verse

#undef UE_API
