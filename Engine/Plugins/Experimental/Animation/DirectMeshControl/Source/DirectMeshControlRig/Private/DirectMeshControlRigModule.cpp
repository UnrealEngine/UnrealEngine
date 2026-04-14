// Copyright Epic Games, Inc. All Rights Reserved.

#include "DirectMeshControlRigModule.h"

#include "ControlRigGizmoLibrary.h"
#include "DirectMeshControlComponent.h"
#include "DirectMeshControlProxyWrapper.h"
#include "Engine/SkeletalMesh.h"

#define LOCTEXT_NAMESPACE "FDirectMeshControlRigModule"

void FDirectMeshControlRigModule::StartupModule()
{
	FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FDirectMeshControlRigModule::OnPostEngineInit);
}

void FDirectMeshControlRigModule::ShutdownModule()
{
	FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);
}

void FDirectMeshControlRigModule::OnPostEngineInit() const
{
	UE_LOGF(LogTemp, Warning, "FDirectMeshControlRigModule::OnPostEngineInit");
	
	FShapeProxyComponentProviderRegistry& Registry = FShapeProxyComponentProviderRegistry::Get();
	Registry.RegisterProvider<UDirectMeshControlProxy, UDirectMeshControlComponent>(
		[](UObject* Proxy, UObject* Outer) -> UPrimitiveComponent*
		{
			UDirectMeshControlProxy* DMCProxy = Cast<UDirectMeshControlProxy>(Proxy);
			if (USkeletalMesh* SkeletalMesh = DMCProxy ? DMCProxy->GetTypedOuter<USkeletalMesh>() : nullptr)
			{
				UE_LOGF(LogTemp, Warning, "new proxy for %ls", *SkeletalMesh->GetName());
				
				const FName UniqueName = MakeUniqueObjectName(Outer, UDirectMeshControlComponent::StaticClass(), TEXT("DirectMeshControlComponent_CtrlProxy"));
				UDirectMeshControlComponent* DMCComponent = NewObject<UDirectMeshControlComponent>(Outer, UniqueName);
				DMCComponent->SetSkeletalMesh(SkeletalMesh);
				return DMCComponent;
			}
			return nullptr; 
		},
		[](UObject* Proxy, UObject* Component)
		{
			UDirectMeshControlProxy* DMCProxy = Cast<UDirectMeshControlProxy>(Proxy);
			USkeletalMesh* SkeletalMesh = DMCProxy ? DMCProxy->GetTypedOuter<USkeletalMesh>() : nullptr;
			UDirectMeshControlComponent* DMCComponent = Cast<UDirectMeshControlComponent>(Component);
			if (SkeletalMesh && DMCComponent && DMCComponent->GetSkeletalMeshAsset() != SkeletalMesh)
			{
				UE_LOGF(LogTemp, Warning, "update component with %ls", *SkeletalMesh->GetName());
				
				DMCComponent->SetSkeletalMesh(SkeletalMesh);
				return true;
			}
			return false;
		});
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FDirectMeshControlRigModule, DirectMeshControlRig)