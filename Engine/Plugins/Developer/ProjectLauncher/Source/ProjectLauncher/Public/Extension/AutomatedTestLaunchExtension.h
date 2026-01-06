// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Extension/LaunchExtension.h"

#define UE_API PROJECTLAUNCHER_API

namespace ProjectLauncher
{




	/**
	 * Helper base class for an automated test launch extension
	 * Creates an item in the extension menu that will toggle the test on and off
	 * note: It is not necessary for an automated test extensions to use this class
	 */
	class FAutomatedTestLaunchExtensionInstance : public FLaunchExtensionInstance
	{
	public:
		UE_API FAutomatedTestLaunchExtensionInstance( FArgs& InArgs );

		/**
		 * Determine if this automated test is currently active
		 */
		UE_API bool IsTestActive() const;

	protected:
		UE_API virtual void OnAdded() override;
		UE_API virtual void OnRemoved() override;

		UE_API bool CustomizeAutomatedTestCommandLine( const ILauncherProfileAutomatedTestRef& InAutomatedTest, FString& InOutCommandLine ) override;
		virtual bool HasCustomExtensionMenu() const { return true; }

		/**
		 * Advanced hook to allow any advanced modification of the command line when this extension's automated test is launched
		 */
		virtual void CustomizeAutomatedTestCommandLine( FString& InOutCommandLine ) {}

		/**
		 * Hook to allow any modification of the automated test & profile once it has been created. At least the test name should be specified
		 */
		virtual void OnTestAdded( ILauncherProfileAutomatedTestRef AutomatedTest ) = 0;

		/**
		 * Advanced hook to allow any modification of the profile just before the automated test is removed
		 */
		virtual void OnTestRemoved( ILauncherProfileAutomatedTestRef AutomatedTest ) {}

		/**
		 * Access this extension's automated test if it has been created
		 */
		UE_API ILauncherProfileAutomatedTestPtr GetTest() const;

		/**
		 * Internal name for the automated test. Must be globally unique, so recommended to include the extension name
		 */
		virtual const FString GetTestInternalName() const = 0;

		/**
		 * Determine the ordering for this test. lower number = run earlier
		 */
		virtual int32 GetTestOrder() const { return INT32_MAX; }

		/**
		 * Internal intitialization function, called immediately after construction - don't call directly
		 */
		UE_API virtual void InternalInitialize() override;

	private:
		virtual int32 GetHeadingSortOrder() const override { return GetTestOrder(); }
	};





	class FAutomatedTestLaunchExtension : public FLaunchExtension
	{
	public:
		UE_API virtual void GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const override;

	};
};

#undef UE_API
