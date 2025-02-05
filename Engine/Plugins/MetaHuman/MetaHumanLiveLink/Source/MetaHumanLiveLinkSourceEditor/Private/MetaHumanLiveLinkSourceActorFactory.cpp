// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLiveLinkSourceActorFactory.h"
#include "MetaHumanLiveLinkSourceActor.h"

#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "MaterialDomain.h"

#define LOCTEXT_NAMESPACE "MetaHumanLiveLinkSourceActorFactory"



UMetaHumanLiveLinkSourceActorFactory::UMetaHumanLiveLinkSourceActorFactory(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
{
	DisplayName = LOCTEXT("MetaHumanLiveLinkSourceActorDisplayName", "MetaHuman LiveLink Source");

	NewActorClass = AMetaHumanLiveLinkSourceActor::StaticClass();
}

static void SetupExpression(UMaterialExpressionTextureObjectParameter* InExpression, const FName& InName, bool bInUseExternalSampler)
{
	InExpression->ParameterName = InName;
	InExpression->SetDefaultTexture();

	if (bInUseExternalSampler)
	{
		InExpression->SamplerType = EMaterialSamplerType::SAMPLERTYPE_External;
	}
}

static void SetupExpression(UMaterialExpression* InExpression, const FName& InName, bool bInUseExternalSampler)
{
}

template<typename T>
static void AddInput(const FName& InName, UMaterial* InMaterial, UMaterialExpressionCustom* InCustomNode, bool bInUseExternalSampler = false)
{
	T* Expression = NewObject<T>(InMaterial);

	SetupExpression(Expression, InName, bInUseExternalSampler);

	InMaterial->GetExpressionCollection().AddExpression(Expression);

	FCustomInput CustomInput;
	CustomInput.InputName = InName;
	CustomInput.Input.Expression = Expression;
	InCustomNode->Inputs.Add(CustomInput);
}

static UMaterialInstanceDynamic* CreateVideoMaterial(const FName& InName, bool bInUseExternalSampler, UObject* Outer)
{
	// Material for clip
	UMaterial* ClipMaterial = NewObject<UMaterial>(Outer, UMaterial::StaticClass(), InName);

	UMaterialExpressionCustom* ClipCustomNode = NewObject<UMaterialExpressionCustom>(ClipMaterial);

	AddInput<UMaterialExpressionTextureObjectParameter>("Movie", ClipMaterial, ClipCustomNode, bInUseExternalSampler);
	AddInput<UMaterialExpressionTextureCoordinate>("TexCoord", ClipMaterial, ClipCustomNode);

	const FString ClipCode = R"|(

// Sample movie
float4 MovieSample = Movie.SampleLevel(MovieSampler, TexCoord, 0);

return MovieSample;

	)|";

	ClipCustomNode->Code = ClipCode;
	ClipMaterial->SetShadingModel(EMaterialShadingModel::MSM_Unlit);

	UMaterialEditorOnlyData* ClipMaterialEditorOnly = ClipMaterial->GetEditorOnlyData();
	ClipMaterial->GetExpressionCollection().AddExpression(ClipCustomNode);
	ClipMaterialEditorOnly->EmissiveColor.Expression = ClipCustomNode;

	ClipMaterial->MaterialDomain = EMaterialDomain::MD_UI;

	ClipMaterial->PreEditChange(nullptr);
	ClipMaterial->PostEditChange();

	UMaterialInstanceDynamic* ClipMaterialInstance = UMaterialInstanceDynamic::Create(ClipMaterial, Outer);

	return ClipMaterialInstance;
}

void UMetaHumanLiveLinkSourceActorFactory::PostSpawnActor(UObject* InAsset, AActor* InNewActor)
{
	Super::PostSpawnActor(InAsset,InNewActor);

	AMetaHumanLiveLinkSourceActor* MetaHumanLiveLinkSourceActor = CastChecked<AMetaHumanLiveLinkSourceActor>(InNewActor);

	UStaticMesh* VideoPlaneMesh = Cast<UStaticMesh>(StaticLoadObject(UStaticMesh::StaticClass(), NULL, TEXT("/Engine/BasicShapes/Plane")));
	MetaHumanLiveLinkSourceActor->GetStaticMeshComponent()->SetStaticMesh(VideoPlaneMesh);

	UMaterialInstanceDynamic* VideoMaterialInstance = CreateVideoMaterial(TEXT("VideoMaterialInstance"), false, MetaHumanLiveLinkSourceActor);
	MetaHumanLiveLinkSourceActor->GetStaticMeshComponent()->SetMaterial(0, VideoMaterialInstance);
}

#undef LOCTEXT_NAMESPACE
