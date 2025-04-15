// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Marshalling/LaunchProfileTreeData.h"
#include "Model/CustomLaunchUIModel.h"
#include "ILauncherProfile.h"

namespace CustomLaunchUI
{

	/**
	 * Interface for a profile marshaller that creates FLaunchProfileTreeData from a given ILauncherProfile.
	 * 
	 * Expected to be created by an instance of ILaunchProfileMarshallerFactory, for example:
	 * 
	 *    TSharedPtr<ILaunchProfileMarshaller> FMyProfileMarshallerFactory::TryCreateMarshaller( const ILauncherProfileRef& InProfile, const TSharedRef<FModel>& InModel )
	 *    {
	 *        return MakeShared<FMyProfileMarshaller>(InProfile, InModel);
	 *    }
	 */
	class ILaunchProfileMarshaller
	{
	public:
		/**
		 * Construct the marshalling profile UI tree
		 */
		virtual void Construct() = 0;

		/**
		 * Provide access to the marshalling profile UI tree
		 * 
		 * @returns profile UI tree
		 */
		virtual FLaunchProfileTreeDataRef GetProfileTree() = 0;

		/**
		 * Debug name for this marshaller
		 * 
		 * @returns debug name of the marshaller
		 */
		virtual FString GetName() const = 0;

		/**
		 * Callback when the property tree editor has modified the profile.
		 * NOTE: Custom widgets will need to call this manually.
		 */
		virtual void OnPropertyChanged() = 0;

		/**
		 * Whether this marshaller allows extensions to add UI elements. Typically would be true without good reason.
		 */
		virtual bool AllowExtensionsUI() const = 0;
	};


	/**
	 * Interface for a factory that can create specializations of ILaunchProfileMarshaller for a given ILauncherProfile
	 * 
	 * Singleton instance is registered with this plugin during initialization as follows:
	 * 
	 *   TSharedPtr<FMyMarshallerFactory> MyMarshallar = MakeShared<FMyMarshallerFactory>();
	 *   ICustomLaunchUIModule::Get().RegisterMarshaller( MyMarshaller.ToSharedRef() );
	 */
	class ILaunchProfileMarshallerFactory
	{
	public:
		/**
		 * Create a profile marshalling class for the given profile
		 * 
		 * @param Profile the profile being edited
		 * @param Model helper class
		 * @returns new instance of a profile marshaller for the given profile, or null if it is not supported by this marshaller factory
		 */
		virtual TSharedPtr<ILaunchProfileMarshaller> TryCreateMarshaller( const ILauncherProfileRef& Profile, const TSharedRef<CustomLaunchUI::FModel>& Model ) = 0;

		/**
		 * Get the priority for this marshalling factory. Higher priority marshallers are evaluated first. 
		 * Specializations should return non-zero values
		 * 
		 * @returns priority for this marshalling factory
		 */
		virtual int GetPriority() const { return 0; }

		/**
		 * Determines whether this marshaller can support profiles of the given type
		 * 
		 * @param ProfileType the type of profile
		 * @returns true if the profile type is supported
		 */
		virtual bool IsProfileTypeSupported(CustomLaunchUI::EProfileType ProfileType ) const = 0;
	};
}


