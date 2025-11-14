// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataflowRendering/DataflowSphereRenderableType.h"

#include "Components/SphereComponent.h"
#include "Components/InstancedStaticMeshComponent.h"

#include "Dataflow/DataflowRenderingViewMode.h"

#include "DataflowRendering/DataflowRenderableComponents.h"
#include "DataflowRendering/DataflowRenderableType.h"
#include "DataflowRendering/DataflowRenderableTypeInstance.h"
#include "DataflowRendering/DataflowRenderableTypeRegistry.h"
#include "DataflowRendering/DataflowRenderableTypeUtils.h"

#include "Engine/StaticMesh.h"

#include "UObject/ObjectPtr.h"

namespace UE::Dataflow::Private
{
	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	class FSphereSurfaceRenderableType : public IRenderableType
	{
		UE_DATAFLOW_IRENDERABLE_PRIMARY_TYPE(FSphere, Sphere);
		UE_DATAFLOW_IRENDERABLE_RENDER_GROUP(Surface);
		UE_DATAFLOW_IRENDERABLE_VIEW_MODE(FDataflowConstruction3DViewMode);

		virtual void GetPrimitiveComponents(const FRenderableTypeInstance& Instance, FRenderableComponents& OutComponents) const override
		{
			const FSphere Sphere = GetSphere(Instance, {});

			static const FName SphereComponentName = TEXT("Sphere");

			if (USphereComponent* Component = OutComponents.AddNewComponent<USphereComponent>(SphereComponentName))
			{
				Component->SetWorldLocation(Sphere.Center);
				Component->SetSphereRadius(Sphere.W);
			}
		}
	};

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	class FSphereArraySurfaceRenderableType : public IRenderableType
	{
		UE_DATAFLOW_IRENDERABLE_PRIMARY_TYPE(TArray<FSphere>, SphereArray);
		UE_DATAFLOW_IRENDERABLE_RENDER_GROUP(Surface);
		UE_DATAFLOW_IRENDERABLE_VIEW_MODE(FDataflowConstruction3DViewMode);

		virtual void GetPrimitiveComponents(const FRenderableTypeInstance& Instance, FRenderableComponents& OutComponents) const override
		{
			UStaticMesh* SphereMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
			if (SphereMesh)
			{
				const TArray<FSphere>& SphereArray = GetSphereArray(Instance, {});

				static const FName SphereArrayComponentName = TEXT("SphereArray");

				const int32 NumSpheres = SphereArray.Num();

				UInstancedStaticMeshComponent* ISMComponent = OutComponents.AddNewComponent<UInstancedStaticMeshComponent>(SphereArrayComponentName);
				ISMComponent->PreAllocateInstancesMemory(NumSpheres);
				ISMComponent->SetStaticMesh(SphereMesh);

				for (const FSphere& Sphere : SphereArray)
				{
					FTransform SphereTransform;
					SphereTransform.SetTranslation(Sphere.Center);
					SphereTransform.SetScale3D(FVector(Sphere.W / 50.f));

					ISMComponent->AddInstance(SphereTransform);
				}
			}
		}
	};

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	void RegisterSphereRenderableTypes()
	{
		UE_DATAFLOW_REGISTER_RENDERABLE_TYPE(FSphereSurfaceRenderableType);
		UE_DATAFLOW_REGISTER_RENDERABLE_TYPE(FSphereArraySurfaceRenderableType);
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

}