// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaStreamModule.h"

#include "MediaStreamObjectHandlerManager.h"
#include "MediaStreamSchemeHandlerManager.h"
#include "Modules/ModuleManager.h"
#include "ObjectHandlers/MediaStreamMediaPlaylistHandler.h"
#include "ObjectHandlers/MediaStreamMediaSourceHandler.h"
#include "ObjectHandlers/MediaStreamMediaStreamHandler.h"
#include "SchemeHandlers/MediaStreamAssetSchemeHandler.h"
#include "SchemeHandlers/MediaStreamFileSchemeHandler.h"
#include "SchemeHandlers/MediaStreamManagedSchemeHandler.h"
#include "SchemeHandlers/MediaStreamSubobjectSchemeHandler.h"
#include "UObject/UObjectBase.h"

DEFINE_LOG_CATEGORY(LogMediaStream);

FMediaStreamModule& FMediaStreamModule::Get()
{
	return FModuleManager::Get().GetModuleChecked<FMediaStreamModule>(UE_MODULE_NAME);
}

bool FMediaStreamModule::CanOpenSourceOnLoad()
{
#if WITH_EDITOR
	return !GIsEditor;
#else
	return true;
#endif
}

bool FMediaStreamModule::CanAutoplay() const
{
	return !GIsEditor;
}

void FMediaStreamModule::StartupModule()
{
	FMediaStreamSchemeHandlerManager& SchemeHandlerManager = FMediaStreamSchemeHandlerManager::Get();
	SchemeHandlerManager.RegisterSchemeHandler<FMediaStreamFileSchemeHandler>();
	SchemeHandlerManager.RegisterSchemeHandler<FMediaStreamAssetSchemeHandler>();
	SchemeHandlerManager.RegisterSchemeHandler<FMediaStreamManagedSchemeHandler>();
	SchemeHandlerManager.RegisterSchemeHandler<FMediaStreamSubobjectSchemeHandler>();

	FMediaStreamObjectHandlerManager& ObjectHandlerManager = FMediaStreamObjectHandlerManager::Get();
	ObjectHandlerManager.RegisterObjectHandler<FMediaStreamMediaPlaylistHandler>();
	ObjectHandlerManager.RegisterObjectHandler<FMediaStreamMediaSourceHandler>();
	ObjectHandlerManager.RegisterObjectHandler<FMediaStreamMediaStreamHandler>();
}

void FMediaStreamModule::ShutdownModule()
{
	if (!UObjectInitialized())
	{
		return;
	}

	FMediaStreamSchemeHandlerManager& SchemeHandlerManager = FMediaStreamSchemeHandlerManager::Get();
	SchemeHandlerManager.UnregisterSchemeHandler<FMediaStreamAssetSchemeHandler>();
	SchemeHandlerManager.UnregisterSchemeHandler<FMediaStreamFileSchemeHandler>();
	SchemeHandlerManager.UnregisterSchemeHandler<FMediaStreamManagedSchemeHandler>();
	SchemeHandlerManager.UnregisterSchemeHandler<FMediaStreamSubobjectSchemeHandler>();

	FMediaStreamObjectHandlerManager& ObjectHandlerManager = FMediaStreamObjectHandlerManager::Get();
	ObjectHandlerManager.UnregisterObjectHandler<FMediaStreamMediaPlaylistHandler>();
	ObjectHandlerManager.UnregisterObjectHandler<FMediaStreamMediaSourceHandler>();
	ObjectHandlerManager.UnregisterObjectHandler<FMediaStreamMediaStreamHandler>();
}

IMPLEMENT_MODULE(FMediaStreamModule, MediaStream);
