// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"

struct FSolBuildResults;

namespace UE::Editor::DataStorage::TypeInfo
{
	class FTedsTypeInfoModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override;
		virtual void ShutdownModule() override;

		TEDSTYPEINFO_API static FTedsTypeInfoModule* Get();
		TEDSTYPEINFO_API static FTedsTypeInfoModule& GetChecked();

		TEDSTYPEINFO_API void EnableTedsTypeInfoIntegration();
		TEDSTYPEINFO_API void DisableTedsTypeInfoIntegration();
		TEDSTYPEINFO_API bool IsTedsTypeInfoIntegrationEnabled();

		TEDSTYPEINFO_API void RefreshTypeInfo();
		TEDSTYPEINFO_API void FlushTypeInfo();

		void SetTypeInfoFactoryEnabled() { bTypeInfoFactoryEnabled = true; }

	private:

		void OnVerseBuildComplete(const TSharedRef<FSolBuildResults>& BuildResults);

		bool bTypeInfoFactoryEnabled = false;
		bool bDataStorageFeaturesEnabled = false;
	};
}