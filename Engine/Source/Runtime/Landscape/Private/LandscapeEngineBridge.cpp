// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Landscape/LandscapeEngineBridge.h"

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "EngineUtils.h"
#include "LandscapeGizmoActor.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "LandscapeProxy.h"

#if WITH_EDITOR
#include "LandscapeComponent.h"
#include "LandscapeSplineActor.h"
#include "LandscapeSplinesComponent.h"
#include "UObject/UObjectIterator.h"
#endif // WITH_EDITOR

namespace UE::Landscape::Private
{
	/** Landscape-side implementation of the Engine-defined ILandscapeEngineBridge interface. */
	class FLandscapeEngineBridge : public ILandscapeEngineBridge
	{
	public:
		virtual int32 CountGrassOverlappingSphere(UWorld* World, const UStaticMesh* Mesh, const FVector& Center, float Radius) const override
		{
			int32 Count = 0;
			if (World)
			{
				const FSphere Sphere(Center, Radius);

				// check every landscape
				for (TActorIterator<ALandscapeProxy> It(World); It; ++It)
				{
					ALandscapeProxy* L = *It;
					if (L)
					{
						for (UHierarchicalInstancedStaticMeshComponent const* HComp : L->FoliageComponents)
						{
							if (HComp && (HComp->GetStaticMesh() == Mesh))
							{
								Count += HComp->GetOverlappingSphereCount(Sphere);
							}
						}
					}
				}
			}
			return Count;
		}

		virtual bool IsLandscapeHeightfieldCollisionComponent(const UPrimitiveComponent* Component) const override
		{
			return Component && Component->IsA<ULandscapeHeightfieldCollisionComponent>();
		}

		virtual bool IsLandscapeProxyClass(const UClass* ActorClass) const override
		{
			return ActorClass && ActorClass->IsChildOf<ALandscapeProxy>();
		}

		virtual bool IsLandscapeGizmoActor(const AActor* Actor) const override
		{
			return Actor && Actor->IsA<ALandscapeGizmoActor>();
		}

#if WITH_EDITOR
		virtual bool IsSplineEditorMesh(const UStaticMesh* Mesh) const override
		{
			return Mesh == GetDefault<ULandscapeSplinesComponent>()->SplineEditorMesh;
		}

		virtual bool OwnerHasGeneratedSplineMeshesActors(const AActor* Owner) const override
		{
			const ALandscapeSplineActor* SplineActor = Cast<ALandscapeSplineActor>(Owner);
			return SplineActor && SplineActor->HasGeneratedLandscapeSplineMeshesActors();
		}

		virtual void RefreshLandscapeComponentsRenderState(TFunctionRef<bool(const FGuid&)> ShouldRefresh) const override
		{
			for (TObjectIterator<ULandscapeComponent> It; It; ++It)
			{
				if (It->IsRenderStateCreated() && It->SceneProxy != nullptr)
				{
					if (ShouldRefresh(It->MapBuildDataId))
					{
						It->MarkRenderStateDirty();
					}
				}
			}
		}
#endif // WITH_EDITOR
	};

	static FLandscapeEngineBridge GLandscapeEngineBridge;
}

void RegisterLandscapeEngineBridge()
{
	SetLandscapeEngineBridge(&UE::Landscape::Private::GLandscapeEngineBridge);
}

void UnregisterLandscapeEngineBridge()
{
	SetLandscapeEngineBridge(nullptr);
}
