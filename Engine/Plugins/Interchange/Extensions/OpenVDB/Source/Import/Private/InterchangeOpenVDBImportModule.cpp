// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeOpenVDBImportModule.h"

#include "InterchangeOpenVDBImportLog.h"
#include "InterchangeOpenVDBTranslator.h"

#include "Engine/Engine.h"
#include "InterchangeManager.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogInterchangeOpenVDBImport);

void FInterchangeOpenVDBImportModule::StartupModule()
{
	using namespace UE::Interchange;

	auto RegisterItems = [this]()
	{
		UInterchangeManager& InterchangeManager = UInterchangeManager::GetInterchangeManager();

		// Volumes
#if WITH_EDITOR && OPENVDB_AVAILABLE
		// Editor and OpenVDB-only because we use GetOpenVDBGridInfo and ConvertOpenVDBToSparseVolumeTexture
		// which use OpenVDB and are in an Editor-only module
		InterchangeManager.RegisterTranslator(UInterchangeOpenVDBTranslator::StaticClass());
#endif
	};

	if (GEngine)
	{
		RegisterItems();
	}
	else
	{
		FCoreDelegates::OnPostEngineInit.AddLambda(RegisterItems);
	}
}

void FInterchangeOpenVDBImportModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FInterchangeOpenVDBImportModule, InterchangeOpenVDBImport)
