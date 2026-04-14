// Copyright Epic Games, Inc. All Rights Reserved.

#include "Units/RigUnit_DirectMeshControl.h"

#include "Units/Execution/RigUnit_DynamicHierarchy.h"
#include "ControlRig.h"
#include "ControlRigGizmoActor.h"
#include "DirectMeshControlProxyWrapper.h"
#include "DirectMeshControlSettings.h"
#include "DirectMeshControlUtilities.h"
#include "IControlRigObjectBinding.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "OptimusDeformer.h"
#include "OptimusDeformerInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Polygroups/GroupSetAdapter.h"
#include "Polygroups/PolygroupUtil.h"
#include "Util/ColorConstants.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_DirectMeshControl)

namespace UE::DirectMeshControl::Private
{

bool GetDynamicMesh(const USkeletalMesh* InSkeletalMesh, FDynamicMesh3& OutDynaMesh)
{
	if (!InSkeletalMesh)
	{
		return false;
	}
	
	constexpr int32 LOD = 0;
	FMeshDescription* MeshDescription = InSkeletalMesh->HasMeshDescription(LOD) ? InSkeletalMesh->GetMeshDescription(LOD) : nullptr;
	if (!MeshDescription)
	{
		return false;
	}

	FMeshDescriptionToDynamicMesh Converter;
	Converter.bTransformVertexColorsLinearToSRGB = false;
	Converter.bVIDsFromNonManifoldMeshDescriptionAttr = true;
	constexpr bool bWantTangents = true;
	Converter.Convert(MeshDescription, OutDynaMesh, bWantTangents);

	return true;
}
	
}

FRigUnit_SetupShapeLibraryFromLayer_Execute()
{
	using namespace UE::DirectMeshControl::Private;
	using namespace UE::Geometry;
	
	FString ErrorMessage;

	GroupNames.Reset();
	
	constexpr bool bAllowOnlyConstructionEvent = true;
	if (!FRigUnit_DynamicHierarchyBase::IsValidToRunInContext(ExecuteContext, bAllowOnlyConstructionEvent, &ErrorMessage))
	{
		if(!ErrorMessage.IsEmpty())
		{
			UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("%s"), *ErrorMessage);
		}
		return;
	}

	if (!ExecuteContext.OnAddShapeLibraryDelegate.IsBound())
	{
		UE_CONTROLRIG_RIGUNIT_REPORT_ERROR(TEXT("OnAddShapeLibraryDelegate not bound"));
		return;
	}
	
	if (LayerName == NAME_None)
	{
		return;
	}

	URigHierarchyController* Controller = ExecuteContext.Hierarchy->GetController(true);
	if (!Controller)
	{
		return;
	}
	
	USkeletalMeshComponent* SkeletalMeshComponent = ExecuteContext.UnitContext.RequestDataSource<USkeletalMeshComponent>(UControlRig::OwnerComponent);
	USkeletalMesh* SkeletalMesh = SkeletalMeshComponent ? SkeletalMeshComponent->GetSkeletalMeshAsset() : nullptr;

	FDynamicMesh3 DynaMesh;
	if (!GetDynamicMesh(SkeletalMesh, DynaMesh))
	{
		return;
	}

	FDynamicMeshTriangleLabelAttribute* DMCLabelAttr = FindTriangleLabelLayerByName(DynaMesh, LayerName);
	if (!DMCLabelAttr)
	{
		return;
	}
	
	FTriangleAttributeAdapter LabelAdapter(&DynaMesh, DMCLabelAttr);
	{
		TSet<FName> UniqueNames;
		for (const int32 TriID : DynaMesh.TriangleIndicesItr())
		{
			UniqueNames.Add(LabelAdapter.GetValue(TriID));
		}
		GroupNames = UniqueNames.Array();
	}

	if (!GroupNames.IsEmpty())
	{
		const FSoftObjectPath SkeletalMeshPath(SkeletalMesh);
		FString LibraryName(SkeletalMeshPath.GetSubPathUtf8String());
		LibraryName += LayerName.ToString();
	
		UControlRig* ControlRig = ExecuteContext.ControlRig;
		const TMap<FString, FString>& LibraryNames = ControlRig->GetShapeLibraryNameMap();
		if (!LibraryNames.Contains(LibraryName))
		{
			UObjectBase* Found = FindObjectWithOuter(SkeletalMesh, UControlRigShapeLibrary::StaticClass(), LayerName);
			if (!Found)
			{
				// replace with a dmc factory placeholder
				UControlRigShapeLibrary* NewDMCShapeLibrary = NewObject<UControlRigShapeLibrary>(SkeletalMesh, LayerName, RF_NoFlags);
				NewDMCShapeLibrary->DefaultShape.ShapeName = NAME_None;
				NewDMCShapeLibrary->Shapes.Reserve(GroupNames.Num());
				NewDMCShapeLibrary->DefaultMaterial = UE::DMC::GetMaterial();
				NewDMCShapeLibrary->XRayMaterial = UE::DMC::GetMaterial();

				const FGroupSubMeshes& GroupSubMeshes = UE::DMC::GetSubMeshes(SkeletalMesh, &DynaMesh, LayerName);
				const TArray<TObjectPtr<USkeletalMesh>>& SubMeshes = GroupSubMeshes.GetSubSkeletalMeshes();
		
				TArray<TPair<int32, int32>> GroupIdToSubMesh = GroupSubMeshes.GetGroupIdToSubMesh().Array();
				Algo::SortBy(GroupIdToSubMesh, [&LabelAdapter](const TPair<int32, int32>& In)
				{
					return LabelAdapter.GetValueFromGroup(In.Key);
				},
				FNameLexicalLess());
				
				const UDirectMeshControlSettings* DirectMeshControlSettings = GetMutableDefault<UDirectMeshControlSettings>();
				constexpr FLinearColor DefaultOverlay(0.25f, 0.25f, 0.25f, 0.25f);
				const FLinearColor& OverlayColor = DirectMeshControlSettings ? DirectMeshControlSettings->OverlayColor : DefaultOverlay;
				for (int32 Index = 0; Index < SubMeshes.Num(); ++Index)
				{
					const auto& [GroudID, SubMeshIndex] = GroupIdToSubMesh[Index];
					
					ensure(SubMeshes.IsValidIndex(SubMeshIndex));
					
					USkeletalMesh* SubSkeletalMesh = SubMeshes.IsValidIndex(SubMeshIndex) ? SubMeshes[SubMeshIndex].Get() : nullptr;
					if (ensure(SubSkeletalMesh))
					{
						FControlRigShapeDefinition& ShapeDefinition = NewDMCShapeLibrary->Shapes.Emplace_GetRef();
						ShapeDefinition.ShapeName = LabelAdapter.GetValueFromGroup(GroudID);
						// ShapeDefinition.ShapeProxy = SubSkeletalMesh;
						ShapeDefinition.ShapeProxy = NewObject<UDirectMeshControlProxy>(SubSkeletalMesh);
						ShapeDefinition.PostSetupFunction = [GroudID, OverlayColor](AControlRigShapeActor* InShape)
						{
							if (USkeletalMeshComponent* DMCComponent = InShape ? Cast<USkeletalMeshComponent>(InShape->ProxyComponent.Get()) : nullptr)
							{
								{
									// FIXME culling
									DMCComponent->bAllowCullDistanceVolume = false;
									DMCComponent->bNeverDistanceCull = true;
									DMCComponent->BoundsScale = 1000.0f;
								}
							
								// prepare source skm
								UControlRig* ControlRig = InShape->ControlRig.Get();
								const TSharedPtr<IControlRigObjectBinding>& ObjectBinding = ControlRig ? ControlRig->GetObjectBinding() : nullptr;
								USkeletalMeshComponent* BoundSkeletalMeshComponent =
										ObjectBinding ? Cast<USkeletalMeshComponent>(ObjectBinding->GetBoundObject()) : nullptr;
								if (BoundSkeletalMeshComponent)
								{
									BoundSkeletalMeshComponent->SetAlwaysUseMeshDeformer(true);
									BoundSkeletalMeshComponent->SetForcedLOD(1);
								}
								
								// add deformer
								DMCComponent->SetMeshDeformer(UE::DMC::GetDeformer());
								
								// setup material
								if (UE::DMC::UseMaterialHover())
								{
									if (UMaterialInstanceDynamic* MaterialInstance = Cast<UMaterialInstanceDynamic>(DMCComponent->GetMaterial(0)))
									{
										InShape->HoveredParameterName = TEXT("Hovered");
										MaterialInstance->SetScalarParameterValue(TEXT("Hovered"), 0.f);
										
										InShape->HoveredColorParameterName = TEXT("HoveredColor");
										InShape->SetHoveredColor(OverlayColor);
									}
								}
								else
								{
									UOptimusDeformerInstance* MeshDeformerInstance = Cast<UOptimusDeformerInstance>(DMCComponent->GetMeshDeformerInstance());
									if (ensure(MeshDeformerInstance))
									{
										FColor Color = LinearColors::SelectFColor(GroudID);
										Color.A = 64.f;
										ensure(MeshDeformerInstance->SetLinearColorVariable(UE::DMC::GetColorVarName(), FLinearColor(Color)));
									}
								}
								
								DMCComponent->SetUpdateAnimationInEditor(true);
							}
						};
					}
				}

				constexpr bool bDoNotLogResults = false;
				ExecuteContext.OnAddShapeLibraryDelegate.Execute(&ExecuteContext, LibraryName, NewDMCShapeLibrary, bDoNotLogResults);
			}
			else
			{
				UControlRigShapeLibrary* FoundDMCShapeLibrary = static_cast<UControlRigShapeLibrary*>(Found);
				constexpr bool bDoNotLogResults = false;
				ExecuteContext.OnAddShapeLibraryDelegate.Execute(&ExecuteContext, LibraryName, FoundDMCShapeLibrary, bDoNotLogResults);
			}
		}
	}
}
