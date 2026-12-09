// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetDefinition_MeshPaintVirtualTexture.h"

#include "ToolMenus.h"
#include "Framework/MultiBox/ToolMenuBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDefinition_MeshPaintVirtualTexture)

namespace MenuExtension_MeshPaintVirtualTexture
{
	static FDelayedAutoRegisterHelper DelayedAutoRegister(EDelayedRegisterRunPhase::EndOfEngineInit, UE_MODULE_NAME, []
	{
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda([]()
		{
			// Restrict the tool menu access to UMeshPaintVirtualTexture since we expect them to be managed by the mesh paint tool.
			FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);
			const FName MenuName(*FString::Printf(TEXT("ContentBrowser.AssetContextMenu.%s"), *UMeshPaintVirtualTexture::StaticClass()->GetName()));
			FCustomizedToolMenu* Customization = UToolMenus::Get()->AddRuntimeMenuCustomization(MenuName);
			Customization->AddSection(TEXT("GetAssetActions"))->Visibility = ECustomizedToolMenuVisibility::Hidden;
		}));
	});
}
