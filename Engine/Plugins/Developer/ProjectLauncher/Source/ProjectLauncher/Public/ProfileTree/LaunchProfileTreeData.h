// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "ILauncherProfile.h"
#include <initializer_list>

#define UE_API PROJECTLAUNCHER_API


class SWidget;
struct EVisibility;
namespace ProjectLauncher
{
	class ILaunchProfileTreeBuilder;
	class FLaunchProfileTreeData;
	class FLaunchProfileTreeNode;
	class FLaunchExtensionInstance;
	class FModel;

	typedef TSharedPtr<FLaunchProfileTreeData> FLaunchProfileTreeDataPtr;
	typedef TSharedRef<FLaunchProfileTreeData> FLaunchProfileTreeDataRef;

	typedef TSharedPtr<FLaunchProfileTreeNode> FLaunchProfileTreeNodePtr;
	typedef TSharedRef<FLaunchProfileTreeNode> FLaunchProfileTreeNodeRef;

	class FValidation
	{
	public:
		FValidation() {}
		FValidation( std::initializer_list<ELauncherProfileValidationErrors::Type> InAssociatedErrors );
		FValidation( std::initializer_list<ELauncherProfileValidationErrors::Type> InAssociatedErrors, std::initializer_list<FString> InAssociatedCustomErrors );
		FValidation( std::initializer_list<FString> InAssociatedCustomErrors );

		bool IsSet() const;

		bool HasError( ILauncherProfileRef Profile ) const;
		void GetErrorText( ILauncherProfileRef Profile, TArray<FString>& ErrorLines ) const;

	private:
		bool bIsSet = false;
		TArray<ELauncherProfileValidationErrors::Type> AssociatedErrors;
		TArray<FString> AssociatedCustomErrors;
	};


	class FLaunchProfileTreeNode : public TSharedFromThis<FLaunchProfileTreeNode>
	{
	public:
		// construction
		UE_API FLaunchProfileTreeNode( FLaunchProfileTreeData* InTreeData );

		typedef TFunction<void()> FFunction;
		typedef TFunction<bool()> FGetBool;
		typedef TFunction<void(bool)> FSetBool;
		typedef TFunction<FString(void)> FGetString;
		typedef TFunction<void(FString)> FSetString;

		// node creation
		struct FCallbacks
		{
			FGetBool IsDefault = nullptr;
			FFunction SetToDefault = nullptr;
			FGetBool IsVisible = nullptr;
			FGetBool IsEnabled = nullptr;
			FValidation Validation;
		};
		UE_API FLaunchProfileTreeNode& AddWidget( FText InName, FCallbacks&& InWidgetCallbacks, TSharedRef<SWidget> InValueWidget );
		UE_API FLaunchProfileTreeNode& AddWidget( FText InName, TSharedRef<SWidget> InValueWidget );


		struct FBooleanCallbacks
		{
			FGetBool GetValue = nullptr;
			FSetBool SetValue = nullptr;
			FGetBool GetDefaultValue = nullptr;
			FGetBool IsVisible = nullptr;
			FGetBool IsEnabled = nullptr;
			FValidation Validation;
		};
		UE_API FLaunchProfileTreeNode& AddBoolean( FText InName, FBooleanCallbacks&& BooleanCallbacks );

		struct FStringCallbacks
		{
			FGetString GetValue = nullptr;
			FSetString SetValue = nullptr;
			FGetString GetDefaultValue = nullptr;
			FGetBool IsVisible = nullptr;
			FGetBool IsEnabled = nullptr;
			FValidation Validation;
		};
		UE_API FLaunchProfileTreeNode& AddString( FText InName, FStringCallbacks&& StringCallbacks );
		UE_API FLaunchProfileTreeNode& AddDirectoryString( FText InName, FStringCallbacks&& StringCallbacks );
		UE_API FLaunchProfileTreeNode& AddCommandLineString( FText InName, FStringCallbacks&& StringCallbacks );



		// member variables
		FText Name;
		TSharedPtr<SWidget> Widget;

		FCallbacks Callbacks;


		TArray<FLaunchProfileTreeNodePtr> Children;
		const FLaunchProfileTreeData* GetTreeData() const { return TreeData; }

	protected:
		FLaunchProfileTreeData* TreeData;
	};



	class FLaunchProfileTreeData : public TSharedFromThis<FLaunchProfileTreeData>
	{
	public:
		// construction/destruction
		UE_API FLaunchProfileTreeData(ILauncherProfilePtr InProfile, TSharedRef<FModel> InModel, ILaunchProfileTreeBuilder* InTreeBuilder);
		UE_API ~FLaunchProfileTreeData();

		// node creation
		UE_API FLaunchProfileTreeNode& AddHeading( FText InName );
		UE_API void CreateExtensionsUI();

		UE_API void OnPropertyChanged();
		UE_API void RequestTreeRefresh();

		// member variables
		ILauncherProfilePtr Profile;
		TSharedRef<FModel> Model;
		TArray<FLaunchProfileTreeNodePtr> Nodes;
		ILaunchProfileTreeBuilder* TreeBuilder;
		TArray<TSharedPtr<FLaunchExtensionInstance>> ExtensionInstances;
		bool bHasAnyMenuExtensions = false;
		bool bRequestTreeRefresh = false;
	};


}

#undef UE_API
