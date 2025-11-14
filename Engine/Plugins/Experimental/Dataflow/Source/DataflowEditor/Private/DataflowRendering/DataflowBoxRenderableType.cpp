// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataflowRendering/DataflowBoxRenderableType.h"

#include "Components/BoxComponent.h"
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

	class FBoxSurfaceRenderableType : public IRenderableType
	{
		UE_DATAFLOW_IRENDERABLE_PRIMARY_TYPE(FBox, Box);
		UE_DATAFLOW_IRENDERABLE_RENDER_GROUP(Surface);
		UE_DATAFLOW_IRENDERABLE_VIEW_MODE(FDataflowConstruction3DViewMode);

		virtual void GetPrimitiveComponents(const FRenderableTypeInstance& Instance, FRenderableComponents& OutComponents) const override
		{
			const FBox Box = GetBox(Instance, {});

			static const FName BoxComponentName = TEXT("Box");

			if (UBoxComponent* Component = OutComponents.AddNewComponent<UBoxComponent>(BoxComponentName))
			{
				Component->SetWorldLocation(Box.GetCenter());
				Component->SetBoxExtent(Box.GetExtent());
			}
		}
	};

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	class FBoxArraySurfaceRenderableType : public IRenderableType
	{
		UE_DATAFLOW_IRENDERABLE_PRIMARY_TYPE(TArray<FBox>, BoxArray);
		UE_DATAFLOW_IRENDERABLE_RENDER_GROUP(Surface);
		UE_DATAFLOW_IRENDERABLE_VIEW_MODE(FDataflowConstruction3DViewMode);

		virtual void GetPrimitiveComponents(const FRenderableTypeInstance& Instance, FRenderableComponents& OutComponents) const override
		{
			UStaticMesh* BoxMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			if (BoxMesh)
			{
				const TArray<FBox>& BoxArray = GetBoxArray(Instance, {});

				static const FName BoxArrayComponentName = TEXT("BoxArray");

				const int32 NumBoxes = BoxArray.Num();

				UInstancedStaticMeshComponent* ISMComponent = OutComponents.AddNewComponent<UInstancedStaticMeshComponent>(BoxArrayComponentName);
				ISMComponent->PreAllocateInstancesMemory(NumBoxes);
				ISMComponent->SetStaticMesh(BoxMesh);

				//for (int32 Idx = 0; Idx < NumBoxes; ++Idx)
				//{
				//	const FBox& Box = BoxArray[Idx];

				//	FTransform BoxTransform;
				//	BoxTransform.SetTranslation(Box.GetCenter());
				//	BoxTransform.SetScale3D(Box.GetExtent() / 50.f);

				//	ISMComponent->instance
				//}
				for (const FBox& Box : BoxArray)
				{
					FTransform BoxTransform;
					BoxTransform.SetTranslation(Box.GetCenter());
					BoxTransform.SetScale3D(Box.GetExtent() / 50.f);

					ISMComponent->AddInstance(BoxTransform);
				}
			}
		}
	};

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	void RegisterBoxRenderableTypes()
	{
		UE_DATAFLOW_REGISTER_RENDERABLE_TYPE(FBoxSurfaceRenderableType);
		UE_DATAFLOW_REGISTER_RENDERABLE_TYPE(FBoxArraySurfaceRenderableType);
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

}