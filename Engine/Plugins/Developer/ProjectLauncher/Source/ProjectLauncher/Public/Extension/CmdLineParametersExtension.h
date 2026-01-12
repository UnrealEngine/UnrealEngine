// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Extension/LaunchExtension.h"
#include "Templates/Function.h"

#define UE_API PROJECTLAUNCHER_API

namespace ProjectLauncher
{
	/**
	 * Base for a command line extension
	 */
	class FCmdLineParametersExtension : public TSharedFromThis<FCmdLineParametersExtension>
	{
	public:
		struct FArgs
		{
			TSharedRef<FModel> Model;
			TSharedRef<FLaunchExtensionInstance> ExtensionInstance;
			FLaunchProfileTreeNode::FSetString SetCommandLine;
			FLaunchProfileTreeNode::FGetString GetCommandLine;
			FString TypeName;
		};

		UE_API FCmdLineParametersExtension( const FArgs& InArgs );
		UE_API virtual ~FCmdLineParametersExtension();

		/**
		 * Returns the parameters that this extension provides. They will be added to the submenu.
		 */
		UE_API virtual bool GetExtensionParameters( TArray<FString>& OutParameters ) const;

		/**
		 * Returns the user-facing name for the given parameter. It will default to the parameter itself.
		 */
		UE_API virtual FText GetExtensionParameterDisplayName( const FString& InParameter ) const;

		/**
		 * Creates the submenu for picking command line parameters
		 */
		UE_API void MakeCommandLineSubmenu( FMenuBuilder& MenuBuilder );

		/** 
		 * Get the extension we belong to
		 */
		inline TSharedRef<FLaunchExtension> GetExtension() const { return Extension; }

		/** 
		 * Get the extension instance that instantiated us
		 */
		inline TSharedRef<FLaunchExtensionInstance> GetExtensionInstance() const { return ExtensionInstance; }

	protected:
		/**
		 * Hook to allow the extension to extend the extension parameters menu
		 */
		virtual void CustomizeParametersSubmenu( FMenuBuilder& MenuBuilder ) {};

		/**
		 * Notification callback when the project has been changed in our profile
		 */
		virtual void OnProjectChanged() {};

		/** 
		 * Get the profile we were instantiated for
		 */
		inline ILauncherProfileRef GetProfile() const { return Profile; }
	
		/** 
		 * Get the model, for general purpose helper functions
		 */
		inline TSharedRef<FModel> GetModel() const { return Model; }

		/**
		 * Update the command line
		 */
		UE_API void SetCommandLine( const FString& InCommandLine );

		/**
		 * Get the current command line
		 */
		UE_API FString GetCommandLine() const;

	private:
		ILauncherProfileRef Profile;
		TSharedRef<FModel> Model;
		TSharedRef<FLaunchExtension> Extension;
		TSharedRef<FLaunchExtensionInstance> ExtensionInstance;
		FLaunchProfileTreeNode::FSetString SetCommandLineDelegate;
		FLaunchProfileTreeNode::FGetString GetCommandLineDelegate;
		FString TypeName;
	};


	/**
	 * Interface for creating & maintaining command line extensions
	 */
	class ICmdLineParametersExtensionFactory
	{
	public:
		virtual ~ICmdLineParametersExtensionFactory() = default;

		/**
		 * A launch extension must override this to create a command line extension
		 */
		virtual TSharedRef<FCmdLineParametersExtension> Create( const FCmdLineParametersExtension::FArgs& InArgs ) = 0;

		/**
		 * Whether the extension supports the given type. Either a custom string or one of ProjectLauncher::CmdLineType::
		 */
		virtual bool SupportsCmdLineType( const FString& Type ) const = 0;


		/**
		 * Create the command line parameters menu for the given extension
		 */
		static UE_API void MakeCmdLineParametersSubmenu(FMenuBuilder& MenuBuilder, uint64 InstanceID, const FString& TypeName, TSharedRef<FModel> Model, TSharedRef<FLaunchExtensionInstance> Instance, const FLaunchProfileTreeNode::FSetString& SetValue, const FLaunchProfileTreeNode::FGetString& GetValue );

		/**
		 * Remove any command line extensions from the given launch extension
		 */
		static UE_API void DestroyCmdLineParametersExtensions(TSharedPtr<FLaunchExtensionInstance> Instance);

		/**
		 * Helper function for interface implementers - returns True for Launch command lines (the most common case)
		 */
		static UE_API bool DefaultSupportsType( const FString& Type );
	};
};

#undef UE_API
