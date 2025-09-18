// Copyright Epic Games, Inc. All Rights Reserved.

#include "CodeGenerator.h"


namespace UE::Mutable::Private
{
	void CodeGenerator::GenerateExternal(FExternalGenerationResult& OutResult, const FExternalGenerationOptions& Options, const Ptr<const NodeExternal>& ExtensionNode)
	{
		if (!ExtensionNode)
		{
			OutResult = FExternalGenerationResult();
			return;
		}

		// See if it was already generated
		FGeneratedExternalCacheKey Key;
		Key.Node = ExtensionNode.get();
		Key.Options = Options;
		
		FGeneratedExternalMap::ValueType* CachedResult = GeneratedExtension.Find(Key);
		if (CachedResult)
		{
			OutResult = *CachedResult;
			return;
		}
    			
		Ptr<ASTOpExternal> External = new ASTOpExternal();
		External->OperationInstancedStruct = ExtensionNode->OperationInstancedStruct;

		FMeshGenerationResult Result;
		Result.MeshOp = External;

		const int32 NumInputs = ExtensionNode->Inputs.Num();
    			
		External->Inputs.Reserve(NumInputs);
		
		for (int32 Index = 0; Index < NumInputs; ++Index)
		{
			const Ptr<Node>& Input = ExtensionNode->Inputs[Index];
    				
			if (Input->GetType()->IsA(NodeMesh::GetStaticType()))
			{
				FMeshGenerationStaticOptions MeshStaticOptions = Options.MeshStaticOptions.IsSet() ?
					Options.MeshStaticOptions.GetValue() :
					FMeshGenerationStaticOptions(0, 0);

				FMeshOptionsTask MeshDynamicOptions = Options.MeshDynamicOptions.IsSet() ?
					Options.MeshDynamicOptions.GetValue() :
					UE::Tasks::MakeCompletedTask<FMeshGenerationDynamicOptions>();
    					
				FMeshTask Task = GenerateMesh(MeshStaticOptions, MeshDynamicOptions, static_pointer_cast<NodeMesh>(Input));
				Task.Wait();

				External->Inputs.Add(ASTChild(External.get() ,Task.GetResult().MeshOp));
			}
			else if (Input->GetType()->IsA(NodeImage::GetStaticType()))
			{
				FImageGenerationOptions ImageOptions = Options.ImageOptions.IsSet() ?
					Options.ImageOptions.GetValue() :
					FImageGenerationOptions(0, 0);
    					
				FImageGenerationResult InputResult;
				GenerateImage(ImageOptions, InputResult, static_pointer_cast<NodeImage>(Input));

				External->Inputs.Add(ASTChild(External.get(), InputResult.op));
			}
			else if (Input->GetType()->IsA(NodeScalar::GetStaticType()))
			{
				FGenericGenerationOptions ScalarOptions = Options.ScalarOptions.IsSet() ?
					Options.ScalarOptions.GetValue() :
					FGenericGenerationOptions();
    					
				FScalarGenerationResult InputResult;
				GenerateScalar(InputResult, ScalarOptions, static_pointer_cast<NodeScalar>(Input));

				External->Inputs.Add(ASTChild(External.get(), InputResult.op));
			}
			else if (Input->GetType()->IsA(NodeColour::GetStaticType()))
			{
				 FGenericGenerationOptions ColourOptions = Options.ColourOptions.IsSet() ?
					Options.ColourOptions.GetValue() :
					FGenericGenerationOptions();
    					
				FColorGenerationResult InputResult;
				GenerateColor(InputResult, ColourOptions, static_pointer_cast<NodeColour>(Input));

				External->Inputs.Add(ASTChild(External.get(), InputResult.op));
			}
			else if (Input->GetType()->IsA(NodeMaterial::GetStaticType()))
			{
				FMaterialGenerationOptions MaterialOptions = Options.MaterialOptions.IsSet() ?
				   Options.MaterialOptions.GetValue() :
				   FMaterialGenerationOptions();
    					
				FMaterialGenerationResult InputResult;
				GenerateMaterial(MaterialOptions, InputResult, static_pointer_cast<NodeMaterial>(Input));

				External->Inputs.Add(ASTChild(External.get(), InputResult.op));
			}
			else if (Input->GetType()->IsA(NodeExternal::GetStaticType()))
			{
				FExternalGenerationResult InputResult;
				GenerateExternal(InputResult, Options, static_pointer_cast<NodeExternal>(Input));

				External->Inputs[Index] = InputResult.Op;
			}
			else
			{
				External->Inputs.Add(ASTChild(External.get()));
				unimplemented(); // GenerateMutableSourceExtension has compiled an input type that is not supported.
			}
		}

		OutResult.Op = External;
	}
}