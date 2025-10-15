// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshClipSphere.h"

#include "PrimitiveSphere.h"
#include "MuR/External/MeshAdapter.h"


const FName FMeshClipSphere::NameInputMesh = TEXT("Mesh");

const FName FMeshClipSphere::NameInputPrimitiveSphere = TEXT("Sphere");


FName FMeshClipSphere::GetName() const
{
	return TEXT("Mesh Clip With Sphere");
}


TArray<TPair<FName, const UScriptStruct*>> FMeshClipSphere::GetInputs() const
{
	TArray<TPair<FName, const UScriptStruct*>> Inputs;

	Inputs.Emplace(NameInputMesh, UE::Mutable::FMeshAdapter::StaticStruct());
	Inputs.Emplace(NameInputPrimitiveSphere, FPrimitiveSphere::StaticStruct());
	
	return Inputs;
}


TPair<FName, const UScriptStruct*> FMeshClipSphere::GetOutput() const
{
	return MakeTuple(TEXT("Mesh"), UE::Mutable::FMeshAdapter::StaticStruct());
}


void FMeshClipSphere::Evaluate(UE::Mutable::FContext& Context) const
{
	// Since we are going to edit the Mesh input, we need to make it non-constant using the CopyOrMove.
	UE::Mutable::FValue InputMesh = UE::Mutable::CopyOrMove(Context.GetInput(NameInputMesh));

	// Cast the input to a Mesh Adapter.
	UE::Mutable::FMeshAdapter& Mesh = InputMesh.Get<UE::Mutable::FMeshAdapter>();

	// Get the Primitive input
	UE::Mutable::FValueConst InputSphere = Context.GetInput(NameInputPrimitiveSphere);
	const FPrimitiveSphere& PrimitiveSphere = InputSphere.Get<FPrimitiveSphere>();
	
	TBitArray<> VerticesToClip;
	VerticesToClip.Init(false, Mesh.GetNumVertices());

	for (int32 Index = 0; Index < Mesh.GetNumVertices(); ++Index)
	{
		FVector3f Vertex = Mesh.GetVertex(Index);

		if (PrimitiveSphere.Sphere.IsInside(static_cast<FVector>(Vertex)))
		{
			VerticesToClip[Index] = true;
		}
	}

	Mesh.RemoveVertices(VerticesToClip);
	
	// Output the modified Mesh Adapter.
	Context.SetOutput(MoveTemp(InputMesh));
}
