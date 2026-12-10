// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR && WITH_ENGINE
#include "TestCommon/EditorUtilities.h"
#include "TestCommon/NullEngineLoop.h"

#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CoreMisc.h"
#include "Misc/QueuedThreadPoolWrapper.h"
#include "RHI.h"
#include "Shader.h"
#include "ShaderParameterMacros.h"
#include "ShaderParameterMetadata.h"

#if WITH_COREUOBJECT
#include "Serialization/BulkDataRegistry.h"
#include "UObject/PackageResourceManager.h"
#endif

#if WITH_ENGINE
#include "EngineFontServices.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/ISlateNullRendererModule.h"
#include "Modules/ModuleManager.h"
#include "Rendering/SlateRenderer.h"
#endif

void LoadEditorModules()
{
	FModuleManager::Get().LoadModuleChecked("UnrealEd");
}

void InitEditor()
{
	GIsEditor = true;
	GEngine = GEditor = NewObject<UEditorEngine>(GetTransientPackage(), UEditorEngine::StaticClass());

	GEngine->ParseCommandline();
	GEditor->InitEditor(new FNullEngineLoop());

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::EndOfEngineInit);
}

void CleanupEditor()
{
	GEditor->PreExit();
	FEditorDelegates::OnEditorPreExit.Broadcast();

	if (FEngineFontServices::IsInitialized())
	{
		FEngineFontServices::Destroy();
	}
}

void InitSlate()
{
	FSlateApplication::Create();
#if WITH_ENGINE
	FEngineFontServices::Create();
#endif
}

void InitSlateNullRenderer()
{
	TSharedPtr<FSlateRenderer> SlateRenderer = FModuleManager::Get().LoadModuleChecked<ISlateNullRendererModule>("SlateNullRenderer").CreateSlateNullRenderer();
	TSharedRef<FSlateRenderer> SlateRendererSharedRef = SlateRenderer.ToSharedRef();
	FSlateApplication& CurrentSlateApp = FSlateApplication::Get();
	CurrentSlateApp.InitializeRenderer(SlateRendererSharedRef);
}

void CleanupSlate()
{
	FSlateApplication::Shutdown();
}

#endif // WITH_EDITOR && WITH_ENGINE
