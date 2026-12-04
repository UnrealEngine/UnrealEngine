// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/ParameterCollectionHost.h"

namespace UE::Materials
{

// Safe no-op host for processes running without Engine.
static struct FDefaultParameterCollectionHost final : IParameterCollectionHost
{
	virtual FMaterialParameterCollectionInstanceResource* CreateDefaultResource() override { return nullptr; }
	virtual void UpdateDefaultResource(FMaterialParameterCollectionInstanceResource&, const FGuid&, const TArray<FVector4f>&, FName, bool) override {}
	virtual void DestroyDefaultResource(FMaterialParameterCollectionInstanceResource&) override {}
	virtual void AddCollectionToWorlds(UMaterialParameterCollection&) override {}

#if WITH_EDITOR
	virtual void UpdateUsersOfEditedCollection(UMaterialParameterCollection&, bool, TFunctionRef<void()> UpdateDefaultResources) override
	{
		UpdateDefaultResources();
	}
#endif
} GDefaultParameterCollectionHost;

static IParameterCollectionHost* GParameterCollectionHost = &GDefaultParameterCollectionHost;

void SetParameterCollectionHost(IParameterCollectionHost* Host)
{
	GParameterCollectionHost = Host ? Host : &GDefaultParameterCollectionHost;
}

IParameterCollectionHost& GetParameterCollectionHost()
{
	return *GParameterCollectionHost;
}

} // namespace UE::Materials
