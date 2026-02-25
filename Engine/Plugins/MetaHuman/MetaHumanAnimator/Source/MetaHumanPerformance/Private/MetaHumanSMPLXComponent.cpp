// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanSMPLXComponent.h"

#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"



bool UMetaHumanSMPLXComponent::Init()
{
	UMaterial* Material = LoadObject<UMaterial>(this, TEXT("/Engine/BasicShapes/BasicShapeMaterial"));

	UMaterialInstanceDynamic* DynamicMaterial = UMaterialInstanceDynamic::Create(Material, this);
	SetMaterial(0, DynamicMaterial);

	return Model.Init();
}

bool UMetaHumanSMPLXComponent::SetShape(const TArray<float>& InShapeData)
{
	return Model.SetShape(InShapeData);
}

bool UMetaHumanSMPLXComponent::SetPose(const TArray<float>& InPoseData)
{
	return Model.SetPose(InPoseData);
}

void UMetaHumanSMPLXComponent::Update()
{
	FDynamicMesh3& Mesh = GetDynamicMesh()->GetMeshRef();

	Mesh.Clear();

	if (!Mesh.HasAttributes())
	{
		Mesh.EnableAttributes();
	}

	const TArray<FVector> SkinnedVerts = Model.GetSkinnedVertices();
	const TArray<TTuple<uint32, uint32, uint32>>& Faces = Model.GetFaces();
	TMap<int32, int32> VertexID;

	for (int32 Vert = 0; Vert < SkinnedVerts.Num(); ++Vert)
	{
		// Convert from SMPLX right-handed coordinate system defined in meters into UE left-handed coordinate system defined in centimeters
		VertexID.Add(Vert, Mesh.AppendVertex(FVector3d(SkinnedVerts[Vert].X * 100, SkinnedVerts[Vert].Y * 100, -SkinnedVerts[Vert].Z * 100)));
	}

	for (int32 Face = 0; Face < Faces.Num(); ++Face)
	{
		const TTuple<uint32, uint32, uint32>& FaceVertices = Faces[Face];
		Mesh.AppendTriangle(VertexID[FaceVertices.Get<0>()], VertexID[FaceVertices.Get<1>()], VertexID[FaceVertices.Get<2>()]);
	}

	UE::Geometry::FDynamicMeshNormalOverlay* NormalOverlay = Mesh.Attributes()->PrimaryNormals();
	UE::Geometry::FMeshNormals::InitializeOverlayToPerVertexNormals(NormalOverlay);

	NotifyMeshUpdated();
}
