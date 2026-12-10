// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Framework/Application/SlateApplication.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/ScopeExit.h"
#include "Rendering/SlateRenderer.h"
#include "Rendering/SlateResourceHandle.h"
#include "SlateMaterialBrush.h"
#include "Textures/SlateShaderResource.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

// Widgets such as SMeshWidget draw with a Slate handle acquired once and never re-validated (only FSlateBrush re-checks
// FSlateShaderResource::IsResourceValid), so a MID's handle must refer to the MID's own render proxy from the start, or lazy
// MID proxy creation (r.Material.MIDRenderProxyCreationMode) leaves the widget drawing the parent's parameter values.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateMaterialResourceMIDRenderProxyTest,
		"System.Engine.UserInterface.SlateMaterialResource.MIDHandleCachesOwnRenderProxy",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FSlateMaterialResourceMIDRenderProxyTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Skipped: no Slate application."));
		return true;
	}

	TStrongObjectPtr<UMaterialInstanceDynamic> MID(UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_UI), GetTransientPackage()));
	if (MID->GetInstanceRenderProxy())
	{
		AddInfo(TEXT("Skipped: MID render proxies are created eagerly (r.Material.MIDRenderProxyCreationMode 0)."));
		return true;
	}

	FSlateMaterialBrush Brush(*MID, FVector2f(64.0f, 64.0f));
	FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer();
	const FSlateResourceHandle Handle = Renderer->GetResourceHandle(Brush);
	ON_SCOPE_EXIT
	{
		Renderer->ReleaseDynamicResource(Brush);
	};
	if (!Handle.IsValid())
	{
		AddInfo(TEXT("Skipped: the Slate renderer creates no material resources (null RHI)."));
		return true;
	}

	UTEST_NOT_NULL(TEXT("Acquiring the handle materialized the MID's own render proxy"), MID->GetInstanceRenderProxy());

	MID->SetScalarParameterValue(TEXT("SlateMaterialResourceTestParameter"), 1.0f);
	UTEST_TRUE(TEXT("The handle still matches the MID's render proxy after a parameter set"), Handle.GetResourceProxy()->Resource->IsResourceValid());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
