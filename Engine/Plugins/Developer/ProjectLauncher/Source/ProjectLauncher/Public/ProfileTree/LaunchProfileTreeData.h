// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Math/Interval.h"
#include "Widgets/Input/SSpinBox.h"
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
		UE_API FValidation( std::initializer_list<ELauncherProfileValidationErrors::Type> InAssociatedErrors );
		UE_API FValidation( std::initializer_list<ELauncherProfileValidationErrors::Type> InAssociatedErrors, std::initializer_list<FString> InAssociatedCustomErrors );
		UE_API FValidation( std::initializer_list<FString> InAssociatedCustomErrors );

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
		typedef TFunction<int32()> FGetInt;
		typedef TFunction<void(int32)> FSetInt;
		typedef TFunction<float()> FGetFloat;
		typedef TFunction<void(float)> FSetFloat;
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
		UE_API FLaunchProfileTreeNode& AddDirectoryString(FText InName, FStringCallbacks&& StringCallbacks);
		UE_API FLaunchProfileTreeNode& AddFileString(FText InName, FStringCallbacks&& StringCallbacks, FString FileFilter = TEXT("All files (*.*)|*.*"));
		UE_API FLaunchProfileTreeNode& AddCommandLineString( FText InName, FStringCallbacks&& StringCallbacks );


		template<typename T>
		struct TTypeCallbacks
		{
			TFunction<T()> GetValue = nullptr;
			TFunction<void(T)> SetValue = nullptr;
			TFunction<T()> GetDefaultValue = nullptr;
			FGetBool IsVisible = nullptr;
			FGetBool IsEnabled = nullptr;
			FValidation Validation;
		};
		template<typename T>
		FLaunchProfileTreeNode& AddValue( FText InName, TTypeCallbacks<T>&& TypeCallbacks, TInterval<T> Range = TInterval<T>(), bool bShowSpinner = false );


		UE_API FLaunchProfileTreeNode& AddInteger( FText InName, TTypeCallbacks<int32>&& TypeCallbacks, FInt32Interval Range = FInt32Interval(), bool bShowSpinner = false );
		UE_API FLaunchProfileTreeNode& AddFloat( FText InName, TTypeCallbacks<float>&& TypeCallbacks, FFloatInterval Range = FFloatInterval(), bool bShowSpinner = false );



		// member variables
		FText Name;
		TSharedPtr<SWidget> Widget;

		FCallbacks Callbacks;


		TArray<FLaunchProfileTreeNodePtr> Children;
		const FLaunchProfileTreeData* GetTreeData() const { return TreeData; }

	protected:
		UE_API void OnPropertyChanged();

		FLaunchProfileTreeData* TreeData;
	};



	class FLaunchProfileTreeData : public TSharedFromThis<FLaunchProfileTreeData>
	{
	public:
		// construction/destruction
		UE_API FLaunchProfileTreeData(ILauncherProfilePtr InProfile, TSharedRef<FModel> InModel, ILaunchProfileTreeBuilder* InTreeBuilder);
		UE_API ~FLaunchProfileTreeData();

		// node creation
		UE_API FLaunchProfileTreeNode& AddHeading( const TCHAR* InName, FText InDisplayName );
		UE_API FLaunchProfileTreeNode& GetHeading( const TCHAR* InName ) const;
		UE_API void CreateExtensionsUI();

		UE_API void OnPropertyChanged();
		UE_API void RequestTreeRefresh();

		// member variables
		ILauncherProfilePtr Profile;
		TSharedRef<FModel> Model;
		TArray<FLaunchProfileTreeNodePtr> Nodes;
		TMap<FString,FLaunchProfileTreeNodePtr> HeadingNodes;
		ILaunchProfileTreeBuilder* TreeBuilder;
		TArray<TSharedPtr<FLaunchExtensionInstance>> ExtensionInstances;
		bool bHasAnyMenuExtensions = false;
		bool bRequestTreeRefresh = false;
	};




	template<typename T>
	FLaunchProfileTreeNode& FLaunchProfileTreeNode::AddValue( FText InName, TTypeCallbacks<T>&& TypeCallbacks, TInterval<T> Range, bool bShowSpinner )
	{
		check(TypeCallbacks.GetValue);
		check(TypeCallbacks.SetValue);

		FCallbacks WidgetCallbacks
		{
			.IsVisible = TypeCallbacks.IsVisible,
			.IsEnabled = TypeCallbacks.IsEnabled,
			.Validation = TypeCallbacks.Validation,
		};
		if (TypeCallbacks.GetDefaultValue != nullptr)
		{
			WidgetCallbacks.IsDefault = [TypeCallbacks]()
			{
				return TypeCallbacks.GetValue() == TypeCallbacks.GetDefaultValue();
			};

			WidgetCallbacks.SetToDefault = [TypeCallbacks]()
			{
				TypeCallbacks.SetValue(TypeCallbacks.GetDefaultValue());
				// nb. OnPropertyChanged is called via SCustomLaunchWidgetTableRow's set to default
			};
		};

		auto SetImmediateValue = [this, Range, TypeCallbacks]( T Value )
		{
			if (Range.IsValid())
			{
				TypeCallbacks.SetValue( FMath::Clamp( Value, Range.Min, Range.Max) );
			}
			else
			{
				TypeCallbacks.SetValue( Value );
			}
		};

		auto SetValue = [this, SetImmediateValue]( T Value, ETextCommit::Type )
		{
			SetImmediateValue(Value);
			OnPropertyChanged();
		};

		auto GetValue = [TypeCallbacks]()
		{
			return TypeCallbacks.GetValue();
		};

		if (Range.IsValid())
		{
			return AddWidget( InName,
				MoveTemp(WidgetCallbacks),
				SNew(SSpinBox<T>)
				.Value_Lambda(GetValue)
				.OnValueChanged_Lambda(SetImmediateValue)
				.OnValueCommitted_Lambda(SetValue)
				.MinValue(Range.Min)
				.MaxValue(Range.Max)
				.EnableSlider(bShowSpinner)
			);
		}
		else
		{
			return AddWidget( InName,
				MoveTemp(WidgetCallbacks),
				SNew(SSpinBox<T>)
				.Value_Lambda(GetValue)
				.OnValueCommitted_Lambda(SetValue)
				.EnableSlider(false)
			);
		}
	}
}

#undef UE_API
