// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MaterialBakingStructures.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"

/** Two UV islands with gutters, authored in memory so cooking cannot strip the fixture's source mesh. */
struct FMaterialBakingTestMesh
{
	FMaterialBakingTestMesh()
	{
		FStaticMeshAttributes Attributes(MeshDescription);
		Attributes.Register();
		TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
		TVertexInstanceAttributesRef<float> BinormalSigns = Attributes.GetVertexInstanceBinormalSigns();
		TVertexInstanceAttributesRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
		TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
		UVs.SetNumChannels(2);

		const FPolygonGroupID Group = MeshDescription.CreatePolygonGroup();
		const FVector2f Corners[] = { FVector2f(0, 0), FVector2f(1, 0), FVector2f(1, 1), FVector2f(0, 1) };
		for (int32 Island = 0; Island < 2; ++Island)
		{
			FVertexInstanceID Instances[4];
			for (int32 Corner = 0; Corner < 4; ++Corner)
			{
				const FVertexID Vertex = MeshDescription.CreateVertex();
				Positions[Vertex] = FVector3f(Corners[Corner].X + Island * 2.0f, Corners[Corner].Y, 0);
				const FVertexInstanceID Instance = MeshDescription.CreateVertexInstance(Vertex);
				Instances[Corner] = Instance;
				Normals[Instance] = FVector3f(0, 0, 1);
				Tangents[Instance] = FVector3f(1, 0, 0);
				BinormalSigns[Instance] = 1.0f;
				Colors[Instance] = FVector4f(1, 1, 1, 1);
				UVs.Set(Instance, 0, Corners[Corner]);
				UVs.Set(Instance, 1, FVector2f(0.125f + Island * 0.5f + Corners[Corner].X * 0.25f, 0.25f + Corners[Corner].Y * 0.5f));
			}
			const FVertexInstanceID FirstTriangle[] = { Instances[0], Instances[2], Instances[1] };
			const FVertexInstanceID SecondTriangle[] = { Instances[0], Instances[3], Instances[2] };
			MeshDescription.CreateTriangle(Group, FirstTriangle);
			MeshDescription.CreateTriangle(Group, SecondTriangle);
		}

		MeshData.MeshDescription = &MeshDescription;
		MeshData.TextureCoordinateIndex = 1;
		MeshData.MaterialIndices.Add(Group.GetValue());
	}

	UE_NONCOPYABLE(FMaterialBakingTestMesh);

	FMeshDescription MeshDescription;
	FMeshData MeshData;
};
