// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshNoise.h"

#include "MuR/External/FloatAdapter.h"
#include "MuR/External/MeshAdapter.h"


const FName FMeshNoise::InputMesh = TEXT("Mesh");

const FName FMeshNoise::InputFactor = TEXT("Factor");


FName FMeshNoise::GetName() const
{
	return TEXT("Mesh Noise");
}


TArray<TPair<FName, const UScriptStruct*>> FMeshNoise::GetInputs() const
{
	TArray<TPair<FName, const UScriptStruct*>> Inputs;

	Inputs.Emplace(InputMesh, UE::Mutable::FMeshAdapter::StaticStruct());
	Inputs.Emplace(InputFactor, UE::Mutable::FFloatAdapter::StaticStruct());
	
	return Inputs;
}


TPair<FName, const UScriptStruct*> FMeshNoise::GetOutput() const
{
	return MakeTuple(TEXT("Mesh"), UE::Mutable::FMeshAdapter::StaticStruct());
}


void FMeshNoise::Evaluate(UE::Mutable::FContext& Context) const
{
	// Since we are going to edit the Mesh input, we need to make it non-constant using the CopyOrMove.
	TSharedPtr<FInstancedStruct> Input = UE::Mutable::CopyOrMove(Context.GetInput(InputMesh));

	// Cast the input to a Mesh Adapter.
	UE::Mutable::FMeshAdapter& Mesh = Input->GetMutable<UE::Mutable::FMeshAdapter>();

	// Get the Factor input
	const float Factor = Context.GetInput(InputFactor)->Get<UE::Mutable::FFloatAdapter>().GetValue();
	
	// Move each vertex some random noise.
	FRandomStream Random(Seed);
	
	for (int32 Index = 0; Index < Mesh.GetNumVertices(); ++Index)
	{
		FVector3f Vertex = Mesh.GetVertex(Index);
		
		Vertex += static_cast<FVector3f>(Random.GetUnitVector()) * Factor;
		
		Mesh.SetVertex(Index, Vertex);
	}
	
	// Output the modified Mesh Adapter.
	Context.GetOutput() = Input;
}
