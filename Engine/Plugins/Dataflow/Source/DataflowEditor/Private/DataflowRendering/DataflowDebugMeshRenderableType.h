// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataflowRendering/DataflowRenderableTypeSettings.h"
#include "Debug/DebugDrawComponent.h"
#include "Curves/LinearColorRamp.h"
#include "UObject/ObjectPtr.h"

#include "DataflowDebugMeshRenderableType.generated.h"

USTRUCT()
struct FDataflowDebugMeshRenderElementSettings
{
	GENERATED_BODY()

	/** Show Ids */
	UPROPERTY(EditAnywhere, Category = "IDs", meta = (InlineEditConditionToggle))
	bool bShowIDs = false;

	/** Color of the IDs text */
	UPROPERTY(EditAnywhere, Category = "IDs", meta = (EditCondition = bShowIDs))
	FColor IDsColor = FColor::Blue;

	/** Show normals */
	UPROPERTY(EditAnywhere, Category = "Normals")
	bool bShowNormals = false;

	/** Length of the normals */
	UPROPERTY(EditAnywhere, Category = "Normals", meta = (EditCondition = bShowNormals, Units = cm))
	float NormalsLength = 2.0f;

	/** Thickness of the normals */
	UPROPERTY(EditAnywhere, Category = "Normals", meta = (EditCondition = bShowNormals))
	float NormalsThickness = 1.f;

	/** Color of the Normals */
	UPROPERTY(EditAnywhere, Category = "Normals", meta = (EditCondition = bShowNormals))
	FColor NormalsColor = FColor::Blue;
};

UCLASS(MinimalAPI, AutoExpandCategories = "MeshDebug")
class UDataflowDebugMeshRenderSettings : public UDataflowRenderableTypeSettings
{
	GENERATED_BODY()

	UDataflowDebugMeshRenderSettings(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

public:
	UPROPERTY(EditAnywhere, Category = "MeshDebug")
	FDataflowDebugMeshRenderElementSettings VertexSettings;

	UPROPERTY(EditAnywhere, Category = "MeshDebug")
	FDataflowDebugMeshRenderElementSettings FaceSettings;
};

UCLASS(MinimalAPI, Hidden)
class UDataflowDebugMeshComponent : public UDebugDrawComponent
{
	GENERATED_BODY()

public:
	using FText3d = FDebugRenderSceneProxy::FText3d;
	using FLine = FDebugRenderSceneProxy::FDebugLine;

	TArray<FText3d> IDs;
	TArray<FLine> Normals;

private:
	virtual FDebugRenderSceneProxy* CreateDebugSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
};

namespace UE::Dataflow
{
	struct FRenderableComponents;

	namespace Private
	{
		void AddDebugComponents(FRenderableComponents& OutComponents, const UDataflowDebugMeshRenderSettings& Settings);
	}
}
