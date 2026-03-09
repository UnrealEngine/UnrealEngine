// Copyright Epic Games, Inc. All Rights Reserved.

#include "CodeGenerator.h"
#include "Image/ImageBuilder.h"
#include "MuR/External/FloatAdapter.h"
#include "MuR/External/MaterialAdapter.h"
#include "MuR/External/MeshAdapter.h"
#include "MuR/External/Operation.h"
#include "MuR/External/TextureAdapter.h"
#include "MuR/External/VectorAdapter.h"
#include "MuT/NodeExternalOperation.h"
#include "MuT/NodeExternalParameter.h"
#include "MuT/NodeExternalSwitch.h"


namespace UE::Mutable::Private
{
	void CodeGenerator::GenerateExternal(FExternalGenerationResult& OutResult, const FExternalGenerationOptions& Options, const Ptr<const NodeExternal>& ExternalNode)
	{
		if (!ExternalNode)
		{
			OutResult = FExternalGenerationResult();
			return;
		}

		// See if it was already generated
		FGeneratedExternalCacheKey Key;
		Key.Node = ExternalNode.get();
		Key.Options = Options;
		
		{
			UE::TUniqueLock Lock(GeneratedExternal.Mutex);
			if (FGeneratedExternalMap::ValueType* Found = GeneratedExternal.Map.Find(Key))
			{
				OutResult = *Found;
				return;
			}
		}
		
		// Generate for each different type of node
		FMeshTask Result;
		switch (ExternalNode->GetType()->Type)
		{
		case Node::EType::ExternalOperation:
			{
				Ptr<const NodeExternalOperation> Operation = static_pointer_cast<const NodeExternalOperation>(ExternalNode);
				GenerateExternal_Operation(OutResult, Options, Operation);
				break;	
			}
			
		case Node::EType::ExternalParameter:
			{
				Ptr<const NodeExternalParameter> Parameter = static_pointer_cast<const NodeExternalParameter>(ExternalNode);
				GenerateExternal_Parameter(OutResult, Options, Parameter);
				break;
			}
			
		case Node::EType::ExternalSwitch:
			{
				Ptr<const NodeExternalSwitch> Parameter = static_pointer_cast<const NodeExternalSwitch>(ExternalNode);
				GenerateExternal_Switch(OutResult, Options, Parameter);
				break;
			}
			
		default:
			unimplemented();
		}
	
		// Cache the result
		{
			UE::TUniqueLock Lock(GeneratedExternal.Mutex);
			GeneratedExternal.Map.Add(Key, OutResult);
		}
	}


	void CodeGenerator::GenerateExternal_Operation(FExternalGenerationResult& OutResult, const FExternalGenerationOptions& Options, const Ptr<const NodeExternalOperation>& ExternalNode)
	{
		Ptr<ASTOpExternal> External = new ASTOpExternal();
		External->OperationInstancedStruct = ExternalNode->OperationInstancedStruct;

		const UScriptStruct* OutputType = ExternalNode->OperationInstancedStruct.GetPtr<FExternalOperation>()->GetOutput().Value;
		
		if (OutputType == FMeshAdapter::StaticStruct())
		{
			External->Type = EOpType::ME_EXTERNAL;
		}
		else if (OutputType == FTextureAdapter::StaticStruct())
		{
			External->Type = EOpType::IM_EXTERNAL;
		}
		else if (OutputType == FFloatAdapter::StaticStruct())
		{
			External->Type = EOpType::SC_EXTERNAL;
		}
		else if (OutputType == FVectorAdapter::StaticStruct())
		{
			External->Type = EOpType::CO_EXTERNAL;
		}
		else if (OutputType == FMaterialAdapter::StaticStruct())
		{
			External->Type = EOpType::MI_EXTERNAL;
		}
		else
		{
			External->Type = EOpType::IS_EXTERNAL;
		}
		
		const int32 NumInputs = ExternalNode->Inputs.Num();
    			
		External->Inputs.Reserve(NumInputs);
		
		for (int32 Index = 0; Index < NumInputs; ++Index)
		{
			const Ptr<Node>& Input = ExternalNode->Inputs[Index];
    				
			if (Input->GetType()->IsA(NodeMesh::GetStaticType()))
			{
				FMeshGenerationStaticOptions MeshStaticOptions = Options.MeshStaticOptions.IsSet() ?
					Options.MeshStaticOptions.GetValue() :
					FMeshGenerationStaticOptions(0, 0);

				FMeshOptionsTask MeshDynamicOptions = Options.MeshDynamicOptions.IsSet() ?
					Options.MeshDynamicOptions.GetValue() :
					UE::Tasks::MakeCompletedTask<FMeshGenerationDynamicOptions>();
    					
				FMeshTask Task = GenerateMesh(MeshStaticOptions, MeshDynamicOptions, static_pointer_cast<NodeMesh>(Input));
				
				if (WaitCallback.IsSet())
				{
					while (!Task.IsCompleted())
					{
						WaitCallback();
					}
				}
				
				FMeshGenerationResult MeshResult = Task.GetResult();

				External->Inputs.Add(ASTChild(External.get(), MeshResult.MeshOp));
				
				if (!OutResult.MeshGenerationResult.IsSet())
				{
					OutResult.MeshGenerationResult = FMeshGenerationResult();
				}
				
				// Merge all generation results from all inputs.
				OutResult.MeshGenerationResult->GeneratedLayouts.Append(MeshResult.GeneratedLayouts);
				OutResult.MeshGenerationResult->LayoutOps.Append(MeshResult.LayoutOps);
				OutResult.MeshGenerationResult->ExtraMeshLayouts.Append(MeshResult.ExtraMeshLayouts);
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

				External->Inputs.Add(ASTChild(External.get(), InputResult.Op));
			}
			else
			{
				External->Inputs.Add(ASTChild(External.get()));
				unimplemented(); // GenerateMutableSourceExtension has compiled an input type that is not supported.
			}
		}
		
		if (OutResult.MeshGenerationResult.IsSet())
		{
			OutResult.MeshGenerationResult->MeshOp = External;	
			OutResult.MeshGenerationResult->BaseMeshOp = External;			
		}
		
		OutResult.Op = External;
	}


	void CodeGenerator::GenerateExternal_Parameter(FExternalGenerationResult& OutResult, const FExternalGenerationOptions& Options,	const Ptr<const NodeExternalParameter>& ExternalNode)
	{
		Ptr<ASTOpParameter> Op;

		Ptr<ASTOpParameter>* Found = nullptr;
		{
			UE::TUniqueLock Lock(FirstPass.ParameterNodes.Mutex);
			Found = FirstPass.ParameterNodes.GenericParametersCache.Find(ExternalNode.get());
			if (!Found)
			{
				FParameterDesc Param;
				Param.Name = ExternalNode->Name;
				bool bParseOk = FGuid::Parse(ExternalNode->UID, Param.UID);
				check(bParseOk);
				Param.Type = EParameterType::InstancedStruct;
				Param.DefaultValue.Set<FParamInstancedStructType>(ExternalNode->DefaultValue);

				Op = new ASTOpParameter();
				Op->Type = EOpType::IS_PARAMETER;
				Op->Parameter = Param;

				FirstPass.ParameterNodes.GenericParametersCache.Add(ExternalNode.get(), Op);
			}
			else
			{
				Op = *Found;
			}
		}

		if (!Found)
		{
			// Generate the code for the ranges
			for (int32 RangeIndex = 0; RangeIndex < ExternalNode->Ranges.Num(); ++RangeIndex)
			{
				FGenericGenerationOptions GenericOptions;

				if (Options.MeshStaticOptions.IsSet())
				{
					GenericOptions = static_cast<FGenericGenerationOptions>(Options.MeshStaticOptions.GetValue());
				}
				else if (Options.ColourOptions.IsSet())
				{
					GenericOptions = static_cast<FGenericGenerationOptions>(Options.ColourOptions.GetValue());
				}
				else if (Options.ImageOptions.IsSet())
				{
					GenericOptions = static_cast<FGenericGenerationOptions>(Options.ImageOptions.GetValue());
				}
				else if (Options.MaterialOptions.IsSet())
				{
					GenericOptions = static_cast<FGenericGenerationOptions>(Options.MaterialOptions.GetValue());
				}
				else if (Options.ScalarOptions.IsSet())
				{
					GenericOptions = static_cast<FGenericGenerationOptions>(Options.ScalarOptions.GetValue());
				}
				
				FRangeGenerationResult rangeResult;
				GenerateRange(rangeResult, GenericOptions, ExternalNode->Ranges[RangeIndex]);
				Op->Ranges.Emplace(Op.get(), rangeResult.sizeOp, rangeResult.rangeName, rangeResult.rangeUID);
			}
		}

		OutResult.Op = Op;
	}


	void CodeGenerator::GenerateExternal_Switch(FExternalGenerationResult& OutResult, const FExternalGenerationOptions& Options, const Ptr<const NodeExternalSwitch>& ExternalNode)
	{
		if (ExternalNode->Options.Num() == 0)
		{
			// No options in the switch!
			Ptr<ASTOp> MissingOp = GenerateMissingExternalCode(TEXT("Switch option"),
				ExternalNode->GetMessageContext());
			
			OutResult.Op = MissingOp;
			return;
		}

		Ptr<ASTOpSwitch> Op = new ASTOpSwitch();
		Op->Type = EOpType::IS_SWITCH;

		// Variable value
		if (ExternalNode->Parameter)
		{
			FScalarGenerationResult ParamResult;
			GenerateScalar(ParamResult, Options.GetGenericOptions(), ExternalNode->Parameter.get());
			Op->Variable = ParamResult.op;
		}
		else
		{
			// This argument is required
			Op->Variable = GenerateMissingScalarCode(TEXT("Switch variable"), 0.0f, ExternalNode->GetMessageContext());
		}

		// Options
		for (int32 OptionIndex = 0; OptionIndex < ExternalNode->Options.Num(); ++OptionIndex)
		{
			Ptr<ASTOp> Branch;
			if (ExternalNode->Options[OptionIndex])
			{
				FExternalGenerationResult ChildResult;
				GenerateExternal(ChildResult, Options, ExternalNode->Options[OptionIndex].get());
				Branch = ChildResult.Op;
			}
			else
			{
				// This argument is required
				Branch = GenerateMissingExternalCode(TEXT("Switch option"), ExternalNode->GetMessageContext());
			}
			
			Op->Cases.Emplace(static_cast<int16_t>(OptionIndex), Op, Branch);
		}

		OutResult.Op = Op;
	}
	
	
	Ptr<ASTOp> CodeGenerator::GenerateMissingExternalCode(const TCHAR* StrWhere, const void* ErrorContext)
	{
		// Log a warning
		const FString Msg = FString::Printf(TEXT("Required connection not found: %s"), StrWhere);
		ErrorLog->Add(Msg, ELMT_ERROR, ErrorContext);
		
		return {};
	}
}
