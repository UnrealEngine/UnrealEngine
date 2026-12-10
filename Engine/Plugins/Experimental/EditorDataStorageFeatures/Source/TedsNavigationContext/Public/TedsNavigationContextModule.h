// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"
#include "TedsNavigationTargetProvider.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::Editor::DataStorage::NavigationContext
{
	class FTedsNavigationContextModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override;
		virtual void ShutdownModule() override;

		TEDSNAVIGATIONCONTEXT_API static FTedsNavigationContextModule* Get();
		TEDSNAVIGATIONCONTEXT_API static FTedsNavigationContextModule& GetChecked();

		/** Adds a provider that gets a shot at resolving navigation paths. Providers are asked in registration order. */
		TEDSNAVIGATIONCONTEXT_API void RegisterTargetProvider(TSharedRef<ITargetProvider> Provider);
		TEDSNAVIGATIONCONTEXT_API void UnregisterTargetProvider(const TSharedRef<ITargetProvider>& Provider);

		/** Use @see UE::Editor::DataStorage::NavigationContext::ResolveTarget() for resolving a path in a given context. */
		RowHandle ResolveTargetPath(ICoreProvider* DataStorage, const FPathInfo& Info) const;

	private:
		/** Registers the module's UToolMenus menus once the tool menu system is ready. */
		void RegisterMenus();

		TArray<TSharedRef<ITargetProvider>> TargetProviders;
	};
} // namespace UE::Editor::DataStorage::NavigationContext
