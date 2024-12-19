// Copyright Epic Games, Inc. All Rights Reserved.

#include "DeformerGroomMeshesRead.h"

#include "ComputeFramework/ShaderParamTypeDefinition.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterMetadataBuilder.h"
#include "GroomComponent.h"
#include "RenderGraphBuilder.h"
#include "GlobalRenderResources.h"
#include "DeformerGroomDomainsSource.h"
#include "DeformerGroomInterfaceUtils.h"
#include "SystemTextures.h"
#include "SkeletalRenderPublic.h"

FString UOptimusGroomMeshesReadDataInterface::GetDisplayName() const
{
	return TEXT("Groom Meshes");
}

TArray<FOptimusCDIPinDefinition> UOptimusGroomMeshesReadDataInterface::GetPinDefinitions() const
{
	static const FName MeshesBones(UOptimusGroomAssetComponentSource::FMeshesExecutionDomains::Bones);

	TArray<FOptimusCDIPinDefinition> Defs;

	// Bones buffers
	Defs.Add({ "NumMeshesBones",   "ReadNumBones", false, "NumMeshesBones" });
	Defs.Add({ "BoneTransformMatrix", "ReadBoneTransformMatrix", MeshesBones,   "ReadNumBones", true, "BoneTransformMatrix"  });

	return Defs;
}
 
TSubclassOf<UActorComponent> UOptimusGroomMeshesReadDataInterface::GetRequiredComponentClass() const
{
	return UMeshComponent::StaticClass();
}

void UOptimusGroomMeshesReadDataInterface::GetPermutations(FComputeKernelPermutationVector& OutPermutationVector) const
{}

void UOptimusGroomMeshesReadDataInterface::GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("ReadNumBones"))
		.AddReturnType(EShaderFundamentalType::Uint);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("ReadBoneTransformMatrix"))
		.AddReturnType(EShaderFundamentalType::Float, 3, 4)
		.AddParam(EShaderFundamentalType::Uint);
}

BEGIN_SHADER_PARAMETER_STRUCT(FOptimusGroomMeshesReadParameters, )
	SHADER_PARAMETER(uint32, NumBones)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, BoneTransformMatrices)
END_SHADER_PARAMETER_STRUCT()

void UOptimusGroomMeshesReadDataInterface::GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const
{
	InOutBuilder.AddNestedStruct<FOptimusGroomMeshesReadParameters>(UID);
}

TCHAR const* UOptimusGroomMeshesReadDataInterface::TemplateFilePath = TEXT("/Plugin/Runtime/HairStrands/Private/Deformers/DeformerGroomMeshesRead.ush");

TCHAR const* UOptimusGroomMeshesReadDataInterface::GetShaderVirtualPath() const
{
	return TemplateFilePath;
}

void UOptimusGroomMeshesReadDataInterface::GetShaderHash(FString& InOutKey) const
{
	GetShaderFileHash(TemplateFilePath, EShaderPlatform::SP_PCD3D_SM5).AppendString(InOutKey);
}

void UOptimusGroomMeshesReadDataInterface::GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const
{
	TMap<FString, FStringFormatArg> TemplateArgs =
	{
		{ TEXT("DataInterfaceName"), InDataInterfaceName },
	};

	FString TemplateFile;
	LoadShaderSourceFile(TemplateFilePath, EShaderPlatform::SP_PCD3D_SM5, &TemplateFile, nullptr);
	OutHLSL += FString::Format(*TemplateFile, TemplateArgs);
}

UComputeDataProvider* UOptimusGroomMeshesReadDataInterface::CreateDataProvider(TObjectPtr<UObject> InBinding, uint64 InInputMask, uint64 InOutputMask) const
{
	UOptimusGroomMeshesReadDataProvider* Provider = NewObject<UOptimusGroomMeshesReadDataProvider>();
	Provider->MeshComponent = Cast<UMeshComponent>(InBinding);
	return Provider;
}

FComputeDataProviderRenderProxy* UOptimusGroomMeshesReadDataProvider::GetRenderProxy()
{
	return new FOptimusGroomMeshesReadDataProviderProxy(MeshComponent);
}

FOptimusGroomMeshesReadDataProviderProxy::FOptimusGroomMeshesReadDataProviderProxy(UMeshComponent* MeshComponent)
{
	UE::Groom::Private::GatherGroupSkelmeshes(MeshComponent, SkeletalMeshObjects, SkeletalMeshTransforms, BonesRefToLocals);
}

bool FOptimusGroomMeshesReadDataProviderProxy::IsValid(FValidationData const& InValidationData) const
{
	if (InValidationData.ParameterStructSize != sizeof(FParameters))
	{
		return false;
	}
	if (InValidationData.NumInvocations != SkeletalMeshObjects.Num())
	{
		return false;
	}
	
	return true;
}

FORCEINLINE void CreateBonesBuffers(const FSkeletalMeshObject* SkeletalMeshObject, const FMatrix44f& SkeletalMeshTransform, const TArray<FMatrix44f>& BoneRefToLocals, FRDGBuilder& GraphBuilder,
	TArray<FRDGBufferRef>& BonesMatricesBuffers, TArray<FRDGBufferSRVRef>& BoneMatricesResources)
{
	if(SkeletalMeshObject)
	{
		//const TArray<FMatrix44f>& BoneRefToLocals = SkeletalMeshObject->GetReferenceToLocalMatrices();
		const int32 NumBones = BoneRefToLocals.Num();
		
		TArray<FVector4f> BoneVectors;
		BoneVectors.Init(FVector4f::Zero(), NumBones * 3);

		int32 VectorIndex = 0;
		FMatrix3x4 BoneMatrix;
		for(int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
		{
			const FMatrix44f LocalMatrix = BoneRefToLocals[BoneIndex] * SkeletalMeshTransform;
			LocalMatrix.To3x4MatrixTranspose(static_cast<float*>(&BoneMatrix.M[0][0]));
			
			BoneVectors[VectorIndex++] = FVector4f(BoneMatrix.M[0][0], BoneMatrix.M[0][1], BoneMatrix.M[0][2], BoneMatrix.M[0][3]);
			BoneVectors[VectorIndex++] = FVector4f(BoneMatrix.M[1][0], BoneMatrix.M[1][1], BoneMatrix.M[1][2], BoneMatrix.M[1][3]);
			BoneVectors[VectorIndex++] = FVector4f(BoneMatrix.M[2][0], BoneMatrix.M[2][1], BoneMatrix.M[2][2], BoneMatrix.M[2][3]);
		}

		FRDGBufferRef& BonesBuffer = BonesMatricesBuffers.Add_GetRef( GraphBuilder.CreateBuffer(
			FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), BoneVectors.Num()), TEXT("Hair.Deformer.BoneTransformMatrices")));
		GraphBuilder.QueueBufferUpload(BonesBuffer, BoneVectors.GetData(), sizeof(FVector4f) * BoneVectors.Num(), ERDGInitialDataFlags::None);

		BoneMatricesResources.Add(GraphBuilder.CreateSRV(BonesBuffer));
	}
}

void FOptimusGroomMeshesReadDataProviderProxy::AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData)
{
	if (!FallbackStructuredSRV) { FallbackStructuredSRV  = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, 16u)); }

	BoneMatricesResources.Reset();
	BoneMatricesBuffers.Reset();

	int32 SkelIndex = 0;
	for (const FSkeletalMeshObject* SkeletalMeshObject : SkeletalMeshObjects)
	{
		CreateBonesBuffers(SkeletalMeshObject, SkeletalMeshTransforms[SkelIndex], BonesRefToLocals[SkelIndex], GraphBuilder, BoneMatricesBuffers, BoneMatricesResources);
		++SkelIndex;
	}
}

void FOptimusGroomMeshesReadDataProviderProxy::GatherDispatchData(FDispatchData const& InDispatchData)
{
	check(InDispatchData.NumInvocations == SkeletalMeshObjects.Num());
	const TStridedView<FParameters> ParameterArray = MakeStridedParameterView<FParameters>(InDispatchData);
	
	for (int32 InvocationIndex = 0; InvocationIndex < ParameterArray.Num(); ++InvocationIndex)
	{
		FParameters& Parameters = ParameterArray[InvocationIndex];
		if (const FSkeletalMeshObject* SkeletalMeshObject = SkeletalMeshObjects[InvocationIndex])
		{
			Parameters.NumBones = BonesRefToLocals[InvocationIndex].Num();
			Parameters.BoneTransformMatrices = BoneMatricesResources[InvocationIndex];
		}
		else
		{
			Parameters.NumBones = 0;
			Parameters.BoneTransformMatrices = FallbackStructuredSRV;
		}
	}
}