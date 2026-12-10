// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/LightComponent.h"
#include "Engine/EngineTypes.h"
#include "UObject/StrongObjectPtr.h"

class FLightSceneInfo;
class FPrimitiveSceneInfo;
class FScene;
class UPrimitiveComponent;
class UStaticMesh;
class UStaticMeshComponent;
class UWorld;

namespace UE::Shadow::Test
{
	/**
	 * A transient world with its own renderer FScene. Components are added with their final settings, Flush() applies the scene changes
	 * on the render thread, and the render thread scene is then read on the game thread while the render thread is idle.
	 * Needs a real RHI (tests using it are NonNullRHI): the scene update uploads GPU scene light data with a compute scatter, which asserts
	 * under NullRHI (GPUScene.cpp UpdateGPULights -> RenderGraphUtils.h GetGroupCountWrapped). Run headless with -RenderOffscreen.
	 */
	class FShadowTestScene
	{
	public:
		FShadowTestScene();
		~FShadowTestScene();

		FShadowTestScene(const FShadowTestScene&) = delete;
		FShadowTestScene& operator=(const FShadowTestScene&) = delete;

		/** False when the engine cube or the renderer scene is missing; the test then reports the failure and stops. */
		bool IsValid() const
		{
			return Cube != nullptr && Scene != nullptr;
		}

		/** A registered unit cube (100 units across) scaled by Transform. */
		UStaticMeshComponent* AddPrimitive(const FTransform& Transform, EComponentMobility::Type Mobility);

		/**
		 * A registered light of the given class, owned by an actor of its own: without an owner a stationary light has no static shadowing
		 * (ULightComponentBase::HasStaticShadowing). Set its properties in Setup, which runs before registration.
		 */
		template<typename LightComponentType>
		LightComponentType* AddLight(const FTransform& Transform, EComponentMobility::Type Mobility, TFunctionRef<void(LightComponentType&)> Setup)
		{
			LightComponentType* Light = NewObject<LightComponentType>(CreateLightOwner(), NAME_None, RF_Transient);
			Light->SetMobility(Mobility);
			Light->SetWorldTransform(Transform);
			Setup(*Light);
			RegisterComponent(*Light);
			return Light;
		}

		/** Sends the components' pending updates to the scene, applies them on the render thread and waits for it. */
		void Flush();

		FScene& GetScene() const
		{
			return *Scene;
		}

		/** Render thread data: read only after Flush(), while the render thread is idle. */
		FPrimitiveSceneInfo* FindPrimitiveSceneInfo(const UPrimitiveComponent& Component) const;
		FLightSceneInfo* FindLightSceneInfo(const ULightComponent& Component) const;

	private:
		/** A new actor in the world, the outer and owner of one light. */
		UObject* CreateLightOwner();
		void RegisterComponent(USceneComponent& Component);

		TStrongObjectPtr<UWorld> World;
		FScene* Scene = nullptr;
		UStaticMesh* Cube = nullptr;
		TArray<TStrongObjectPtr<USceneComponent>> Components;
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
