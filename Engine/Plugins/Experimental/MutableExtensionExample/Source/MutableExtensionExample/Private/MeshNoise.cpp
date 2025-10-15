// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshNoise.h"

#include "MuR/External/FloatAdapter.h"
#include "MuR/External/MeshAdapter.h"


const FName FMeshNoise::NameInputMesh = TEXT("Mesh");

const FName FMeshNoise::NameInputFactor = TEXT("Factor");


FName FMeshNoise::GetName() const
{
	return TEXT("Mesh Noise");
}


TArray<TPair<FName, const UScriptStruct*>> FMeshNoise::GetInputs() const
{
	TArray<TPair<FName, const UScriptStruct*>> Inputs;

	Inputs.Emplace(NameInputMesh, UE::Mutable::FMeshAdapter::StaticStruct());
	Inputs.Emplace(NameInputFactor, UE::Mutable::FFloatAdapter::StaticStruct());
	
	return Inputs;
}


TPair<FName, const UScriptStruct*> FMeshNoise::GetOutput() const
{
	return MakeTuple(TEXT("Mesh"), UE::Mutable::FMeshAdapter::StaticStruct());
}


void FMeshNoise::Evaluate(UE::Mutable::FContext& Context) const
{
	// Since we are going to edit the Mesh input, we need to make it non-constant using the CopyOrMove.
	UE::Mutable::FValue Input = UE::Mutable::CopyOrMove(Context.GetInput(NameInputMesh));

	// Cast the input to a Mesh Adapter.
	UE::Mutable::FMeshAdapter& Mesh = Input.Get<UE::Mutable::FMeshAdapter>();

	// Get the Factor input
	const float Factor = Context.GetInput(NameInputFactor).Get<UE::Mutable::FFloatAdapter>().GetValue();
	
	// Move each vertex some random noise. This random is allowed since it is deterministic.
	FRandomStream Random(Seed);
	
	for (int32 Index = 0; Index < Mesh.GetNumVertices(); ++Index)
	{
		FVector3f Vertex = Mesh.GetVertex(Index);
		
		Vertex += static_cast<FVector3f>(Random.GetUnitVector()) * Factor;
		
		Mesh.SetVertex(Index, Vertex);
	}
	
	// Output the modified Mesh Adapter.
	Context.SetOutput(MoveTemp(Input));
}
