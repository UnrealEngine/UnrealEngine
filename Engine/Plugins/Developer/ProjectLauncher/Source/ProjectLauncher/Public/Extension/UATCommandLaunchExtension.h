// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Extension/LaunchExtension.h"

#define UE_API PROJECTLAUNCHER_API

namespace ProjectLauncher
{
	/**
	 * Helper base class for an UAT command launch extension
	 * Creates an item in the extension menu that will toggle the UAT command on and off
	 * note: It is not necessary for a UAT command launch extension to use this class
	 */
	class FUATCommandLaunchExtensionInstance : public FLaunchExtensionInstance
	{
	public:
		UE_API FUATCommandLaunchExtensionInstance( FArgs& InArgs );

		/**
		 * Determine if this UAT Command is currently active
		 */
		UE_API bool IsUATCommandActive() const;

	protected:
		UE_API virtual void OnAdded() override;
		UE_API virtual void OnRemoved() override;


		UE_API bool CustomizeUATCommandLine( const ILauncherProfileUATCommandRef& InUATCommand, FString& InOutCommandLine ) override;
		
		/**
		 * Advanced hook to allow any advanced modification of the command line when this extension's UAT Command is launched
		 */
		virtual void CustomizeUATCommandLine( FString& InOutCommandLine ) {}

		/**
		 * Hook to allow any modification of the UAT Command & profile once it has been created. At least the UAT Command name should be specified
		 */
		virtual void OnUATCommandAdded( ILauncherProfileUATCommandRef UATCommand ) = 0;

		/**
		 * Advanced hook to allow any modification of the profile just before the UAT Command is removed
		 */
		virtual void OnUATCommandRemoved( ILauncherProfileUATCommandRef UATCommand ) {}

		/**
		 * Access this extension's UAT Command if it has been created
		 */
		UE_API ILauncherProfileUATCommandPtr GetUATCommand() const;

		/**
		 * Internal name for the UAT command. Must be globally unique, so recommended to include the extension name
		 */
		virtual const FString GetUATCommandInternalName() const = 0;

		/**
		 * Determine the order of this UAT command, negative runs before BuildCookRun, positive runs after
		 */
		UE_API virtual int32 GetUATCommandOrder() const { return INT32_MAX; }

		/**
		 * Internal intitialization function, called immediately after construction - don't call directly
		 */
		UE_API virtual void InternalInitialize() override;

	private:
		virtual int32 GetHeadingSortOrder() const override { return GetUATCommandOrder(); }
	};



	class FUATCommandLaunchExtension : public FLaunchExtension
	{
	public:
		UE_API virtual void GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const override;

	};

};

#undef UE_API
