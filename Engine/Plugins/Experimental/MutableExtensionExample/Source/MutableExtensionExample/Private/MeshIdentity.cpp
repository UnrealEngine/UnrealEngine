// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshIdentity.h"

#include "MuR/External/MeshAdapter.h"


const FName FMeshIdentity::NameInputMesh = TEXT("Mesh");


FName FMeshIdentity::GetName() const
{
	return TEXT("Mesh Identity");
}


TArray<TPair<FName, const UScriptStruct*>> FMeshIdentity::GetInputs() const
{
	TArray<TPair<FName, const UScriptStruct*>> Inputs;

	Inputs.Emplace(NameInputMesh, UE::Mutable::FMeshAdapter::StaticStruct());
	
	return Inputs;
}


TPair<FName, const UScriptStruct*> FMeshIdentity::GetOutput() const
{
	return MakeTuple(TEXT("Mesh"), UE::Mutable::FMeshAdapter::StaticStruct());
}


void FMeshIdentity::Evaluate(UE::Mutable::FContext& Context) const
{
	Context.SetOutput(Context.GetInput(NameInputMesh));
}
