// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MetaHumanConformPreview.h"

#include "ContextObjectStore.h"
#include "Engine/World.h"
#include "Tools/MetaHumanConformPreviewAppearance.h"
#include "Tools/MetaHumanConformPreviewProperties.h"
#include "Tools/MetaHumanConformTargetScene.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanConformPreview)

void UMetaHumanConformPreview::Initialize(UWorld* World, UContextObjectStore* ContextStore, UMetaHumanConformPreviewProperties* InProperties,
	UCharacterMaterialEditTool* MaterialTool, FName GrayAppearanceName, FSimpleDelegate OnPropertiesChanged)
{
	check(!Appearance && !Scene && !Loader);
	Properties = InProperties;
	Appearance = NewObject<UMetaHumanConformPreviewAppearance>(this);
	Appearance->Initialize(InProperties, MaterialTool, GrayAppearanceName, MoveTemp(OnPropertiesChanged));
	if (!IsValid(World) || !IsValid(ContextStore))
	{
		return;
	}

	Scene = NewObject<UMetaHumanConformTargetScene>(this);
	Scene->Initialize(World);
	Appearance->SetTargetScene(Scene);
	UMetaHumanTargetPreviewCache* Cache = ContextStore->FindContext<UMetaHumanTargetPreviewCache>();
	if (!Cache)
	{
		Cache = NewObject<UMetaHumanTargetPreviewCache>(ContextStore);
		ContextStore->AddContextObject(Cache);
	}
	Loader = NewObject<UMetaHumanTargetPreviewLoader>(this);
	Loader->Initialize(Cache);
	Loader->OnRemoved.AddUObject(this, &ThisClass::HandleRemoved);
	Loader->OnReady.AddUObject(this, &ThisClass::HandleReady);
	UpdatePlacement();
}

void UMetaHumanConformPreview::Tick()
{
	if (Loader)
	{
		Loader->Tick();
	}
}

void UMetaHumanConformPreview::SetSelections(TArray<FMetaHumanTargetPreviewSelection> Selections)
{
	++Revision;
	if (Loader)
	{
		Loader->SetSelections(MoveTemp(Selections));
	}
	UpdatePlacement();
}

void UMetaHumanConformPreview::Cancel()
{
	++Revision;
	if (Loader)
	{
		Loader->Cancel();
	}
}

void UMetaHumanConformPreview::StopLoading()
{
	++Revision;
	if (Loader)
	{
		Loader->Shutdown();
		Loader = nullptr;
	}
}

void UMetaHumanConformPreview::Shutdown()
{
	StopLoading();
	PrepareTarget.Unbind();
	OnTargetInstalled.Clear();
	OnTargetRemoving.Clear();
	if (Appearance)
	{
		Appearance->Shutdown();
		Appearance = nullptr;
	}
	if (Scene)
	{
		Scene->Shutdown();
		Scene = nullptr;
	}
	Properties.Reset();
}

bool UMetaHumanConformPreview::IsBusy() const
{
	return Loader && Loader->IsBusy();
}

FText UMetaHumanConformPreview::GetStatus() const
{
	return Loader ? Loader->GetStatus() : FText::GetEmpty();
}

UMetaHumanConformTargetScene* UMetaHumanConformPreview::GetScene() const
{
	return Scene;
}

bool UMetaHumanConformPreview::HandlePropertyModified(FName PropertyName)
{
	return Appearance && Appearance->HandlePropertyModified(PropertyName);
}

void UMetaHumanConformPreview::UpdatePlacement()
{
	if (Scene && Properties.IsValid())
	{
		Scene->SetMeshLocation(Properties->TargetMeshOffset);
		Appearance->UpdateTargetAppearance();
	}
}

void UMetaHumanConformPreview::HandleReady(FName Slot, UObject* Asset, UMaterialInterface* Material, UMetaHumanTargetPreviewLoader::FResultPtr Result)
{
	if (!Loader || !Scene || !Properties.IsValid() || !IsValid(Asset) || !Result)
	{
		return;
	}
	const uint64 InstallRevision = Revision;
	if (PrepareTarget.IsBound() && !PrepareTarget.Execute(Slot, Asset))
	{
		return;
	}
	// Owner callbacks can cancel or close the tool while terminating an active interaction.
	if (Revision != InstallRevision || !Loader || !Scene || !Properties.IsValid())
	{
		return;
	}
	Scene->ReplaceSlot(Slot, Asset, Material, *Result);
	UpdatePlacement();
	OnTargetInstalled.Broadcast(Slot, Asset);
}

void UMetaHumanConformPreview::HandleRemoved(FName Slot)
{
	OnTargetRemoving.Broadcast(Slot);
	if (Scene)
	{
		Scene->RemoveSlot(Slot);
	}
}
