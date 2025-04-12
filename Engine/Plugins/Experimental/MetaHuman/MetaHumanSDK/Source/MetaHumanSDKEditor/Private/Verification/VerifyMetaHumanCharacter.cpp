// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verification/VerifyMetaHumanCharacter.h"

#include "MetaHumanAssetReport.h"
#include "ProjectUtilities/MetaHumanAssetManager.h"

#include "Animation/AnimInstance.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/SkeletalMeshComponent.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Engine/SkeletalMesh.h"
#include "K2Node_CallFunction.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Misc/RuntimeErrors.h"

#define LOCTEXT_NAMESPACE "VerifyMetaHumanCharacter"

void UVerifyMetaHumanCharacter::Verify_Implementation(const UObject* ToVerify, UMetaHumanAssetReport* Report, const FMetaHumansVerificationOptions& Options) const
{
	if (!ensureAsRuntimeWarning(ToVerify) || !ensureAsRuntimeWarning(Report))
	{
		return;
	}

	// 1000	Rig Logic Node present	No Rig logig Node detected
	FFormatNamedArguments Args;
	Args.Add(TEXT("AssetName"), FText::FromString(ToVerify->GetName()));

	// 1001	MH Actor Blueprint	No MH Actor BP detected
	const UBlueprint* MainBP = Cast<UBlueprint>(ToVerify);
	if (!MainBP)
	{
		Report->AddError({FText::Format(LOCTEXT("MissingBlueprint", "The Asset {AssetName} is not a MetaHuman Blueprint"), Args), ToVerify});
		return;
	}

	// 1002	MH Actor Blueprint	Skeletal Components	No skeletal mesh components detected, you need at least a Body and Face component - redundant

	USkeletalMeshComponent* BodyComponent = Cast<USkeletalMeshComponent>(MainBP->FindTemplateByName(TEXT("Body")));
	if (USCS_Node* Node = MainBP->SimpleConstructionScript->FindSCSNode("Body"))
	{
		BodyComponent = Cast<USkeletalMeshComponent>(Node->GetActualComponentTemplate(Cast<UBlueprintGeneratedClass>(MainBP->GeneratedClass)));
	}
	if (BodyComponent != nullptr)
	{
		if (BodyComponent->GetPhysicsAsset() == nullptr)
		{
			// 1007	Body Physics Asset	Physics Asset	No Body physics asset detected
			Report->AddWarning({FText::Format(LOCTEXT("MissingBodyPhysics", "The Asset {AssetName} has no physics asset assigned for the Body component"), Args), ToVerify});
		}
		// 1006	Ragdoll Physics  Asset	Physics Asset	No Ragdoll physics asset detected ???

		if (USkeletalMesh* BodySkelMesh = BodyComponent->GetSkeletalMeshAsset())
		{
			Args.Add(TEXT("BodySkelMeshName"), FText::FromString(BodySkelMesh->GetName()));
			if (USkeleton* BodySkeleton = BodySkelMesh->GetSkeleton())
			{
				Args.Add(TEXT("SkeletonName"), FText::FromString(BodySkeleton->GetName()));
				if (BodySkeleton->GetName() != "metahuman_base_skel")
				{
					// 1009	Body Skeleton Compatible	Asset exists	Can't find skeletal asset "metahuman_base_skel"
					Report->AddWarning({FText::Format(LOCTEXT("BadBodySkeletonName", "The Skeleton {SkeletonName} should be called \"metahuman_base_skel\""), Args), ToVerify});
				}

				// 1010	Body Skeleton Compatible	Bone Names	Bone names don't match original "metahuman_base_skel" skeleton
				if (!UMetaHumanAssetManager::IsMetaHumanBodyCompatibleSkeleton(BodySkeleton))
				{
					Report->AddError({FText::Format(LOCTEXT("BadBodySkeleton", "The Skeleton {SkeletonName} is not compatible with the MetaHuman Body skeleton"), Args), ToVerify});
				}
			}
			else
			{
				// 1009	Body Skeleton Compatible	Asset exists	Can't find skeletal asset "metahuman_base_skel"
				Report->AddError({FText::Format(LOCTEXT("MissingBodySkeleton", "The SkelMesh {BodySkelMeshName} does not have a skeleton assigned"), Args), ToVerify});
			}

			if (!BodySkelMesh->GetPostProcessAnimBlueprint())
			{
				// 1017	Body post process animBP	Asset exists	No body post process animBP
				Report->AddError({FText::Format(LOCTEXT("MissingBodyAnimBP", "The SkelMesh {BodySkelMeshName} does not have a post-process AnimBP and will not animate correctly"), Args), ToVerify});
			}
		}
		else
		{
			Report->AddError({FText::Format(LOCTEXT("MissingBodySkelMesh", "The Asset {AssetName} has no skeletal mesh assigned to the Body component"), Args), ToVerify});
		}
	}
	else
	{
		// 1003	MH Actor Blueprint	Skeletal Components Names	Skeletal Mesh Components don't contain the base name of "Body"
		Report->AddError({FText::Format(LOCTEXT("MissingBodyComponent", "The Asset {AssetName} has no skeletal mesh component named \"Body\""), Args), ToVerify});
	}

	USkeletalMeshComponent* FaceComponent = Cast<USkeletalMeshComponent>(MainBP->FindTemplateByName(TEXT("Face")));
	if (USCS_Node* Node = MainBP->SimpleConstructionScript->FindSCSNode("Face"))
	{
		FaceComponent = Cast<USkeletalMeshComponent>(Node->GetActualComponentTemplate(Cast<UBlueprintGeneratedClass>(MainBP->GeneratedClass)));
	}
	if (FaceComponent != nullptr)
	{
		if (FaceComponent->GetPhysicsAsset() == nullptr)
		{
			// 1008	Face Physics Asset	Physics Asset	No Head physics asset detected
			Report->AddWarning({FText::Format(LOCTEXT("MissingFacePhysics", "The Asset {AssetName} has no physics asset assigned for the Face component"), Args), ToVerify});
		}

		if (USkeletalMesh* FaceSkelMesh = FaceComponent->GetSkeletalMeshAsset())
		{
			Args.Add(TEXT("FaceSkelMeshName"), FText::FromString(FaceSkelMesh->GetName()));
			if (USkeleton* FaceSkeleton = FaceSkelMesh->GetSkeleton())
			{
				Args.Add(TEXT("SkeletonName"), FText::FromString(FaceSkeleton->GetName()));
				if (FaceSkeleton->GetName() != "Face_Archetype_skel")
				{
					// 1011	Face Skeleton Compatible	Asset exists	Can't find skeletal asset "Face_Archetype_skel"
					Report->AddWarning({FText::Format(LOCTEXT("BadFaceSkeletonName", "The Skeleton {SkeletonName} should be called \"Face_Archetype_skel\""), Args), ToVerify});
				}

				// 1012	Face Skeleton Compatible	Bone Names	Bone names don't match original "Face_Archetype_skel" skeleton
				if (!UMetaHumanAssetManager::IsMetaHumanFaceCompatibleSkeleton(FaceSkeleton))
				{
					Report->AddError({FText::Format(LOCTEXT("BadFaceSkeleton", "The Skeleton {SkeletonName} is not compatible with the MetaHuman Face skeleton"), Args), ToVerify});
				}
			}
			else
			{
				// 1011	Face Skeleton Compatible	Asset exists	Can't find skeletal asset "Face_Archetype_skel"
				Report->AddError({FText::Format(LOCTEXT("MissingFaceSkeleton", "The SkelMesh {FaceSkelMeshName} does not have a skeleton assigned"), Args), ToVerify});
			}

			if (!FaceSkelMesh->GetPostProcessAnimBlueprint())
			{
				// 1018	Face animBP	Asset exists	No face animBP, face wont work
				Report->AddError({FText::Format(LOCTEXT("MissingFaceAnimBP", "The SkelMesh {FaceSkelMeshName} does not have a post-process AnimBP and will not animate correctly"), Args), ToVerify});
			}
		}
		else
		{
			Report->AddError({FText::Format(LOCTEXT("MissingFaceSkelMesh", "The Asset {AssetName} has no skeletal mesh assigned to the Face component"), Args), ToVerify});
		}
	}
	else
	{
		// 1004	MH Actor Blueprint	Skeletal Components Names	Skeletal Mesh Components don't contain the base name of "Face"
		Report->AddError({FText::Format(LOCTEXT("MissingFaceComponent", "The Asset {AssetName} has no skeletal mesh component named \"Face\""), Args), ToVerify});
	}

	// 1005	MH Actor Blueprint	Construction Script	No leader pose construction script detected, body and head might not be bound together during animation
	bool bCallsSetLeaderPose = false;
	const FName LeaderPoseFunctionName = GET_FUNCTION_NAME_CHECKED(USkeletalMeshComponent, SetLeaderPoseComponent);
	for (const TObjectPtr<UEdGraph>& Graph : MainBP->FunctionGraphs)
	{
		for (const TObjectPtr<UEdGraphNode>& Node : Graph->Nodes)
		{
			if (UK2Node_CallFunction* CallNode = Cast<UK2Node_CallFunction>(Node))
			{
				if (CallNode->GetFunctionName() == LeaderPoseFunctionName)
				{
					bCallsSetLeaderPose = true;
					break;
				}
			}
		}
		if (bCallsSetLeaderPose)
		{
			break;
		}
	}
	if (!bCallsSetLeaderPose)
	{
		Report->AddWarning({FText::Format(LOCTEXT("NoLeaderPoseConstruction", "The Asset {AssetName} does not have a construction script that calls SetLeaderPoseComponent. The Face and Body components may not move together when animated."), Args), ToVerify});
	}

	// 1013	Control Rig Face Board	Asset exists	No Face board detected, animation will have to be baked to face bones
	// 1014	Head IK Control Rig
	// 1015	Body Control RIg	Asset exists	No body control rig detected
	// 1016	MH Procedural Control RIg
	// 1019	LOD Sync component
	// 1020	MH Component
	// 1021	Live Link setup
	// 1022	AR Kit Setup
	// 1023	Rig Logic Node
	// 1024	All parts/assets within correct folder
	// 1025	Editable or Assembly	Is it an assembly or is it an editable MetaHuman
	// 1026	Contains Clothing	Asset contains clothing- if so can we trigger clothing tests?
	// 1027	Contains Groom	Asset contains groom- if so can we trigger groom tests?
	// 1028	If Assembly:  Which Variants Contained	Does it contain Cinematic?  Optimized?  Both?
}

#undef LOCTEXT_NAMESPACE
