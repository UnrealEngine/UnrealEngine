// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "IMetaSoundGraphPanelPinFactory.h"


namespace Metasound::Editor
{
	class FMetaSoundGraphPanelPinFactory : public IMetaSoundGraphPanelPinFactory
	{
	public:
		FMetaSoundGraphPanelPinFactory();
		virtual ~FMetaSoundGraphPanelPinFactory();

		// Registers pin types for data-driven data types that were not yet registered when this
		// factory built its table (CAT formats load with their schemas in a later loading phase).
		// Runs once at startup, so a format registered after that (a Game Feature plugin mounted at
		// runtime) draws with the default pin color until the editor restarts.
		void RegisterDataDrivenPinTypes();

		virtual TSharedPtr<SGraphPin> CreatePin(UEdGraphPin* InPin) const override;

		virtual const FEdGraphPinType* FindPinType(FName InDataTypeName) const override;

		// Convenience getter for returning concrete private implementation
		// from owning editor module and casting accordingly.
		static TSharedRef<FMetaSoundGraphPanelPinFactory> GetChecked();

		virtual bool GetCustomPinIcons(UEdGraphPin* InPin, const FSlateBrush*& OutConnectedIcon, const FSlateBrush*& OutDisconnectedIcon) const override;
		virtual bool GetCustomPinIcons(FName InDataType, const FSlateBrush*& OutConnectedIcon, const FSlateBrush*& OutDisconnectedIcon) const override;

		virtual FLinearColor GetPinColor(const FEdGraphPinType& InPinType) const override;

		virtual void RegisterCategoryPin(FName InPinCategory, FOnCreateMetaSoundPinWidget InDelegate) override;
		virtual void UnregisterCategoryPin(FName InPinCategory) override;

		virtual void RegisterDataTypePin(FName InDataTypeName, FOnCreateMetaSoundPinWidget InDelegate) override;
		virtual void UnregisterDataTypePin(FName InDataTypeName) override;

		virtual void RegisterPin(FName InDataTypeName, const FGraphPinParams& Params = FGraphPinParams { }) override;
		virtual void UnregisterPin(FName InDataTypeName) override;

		// Pin category constants
		static const FName PinCategoryAudio;
		static const FName PinCategoryBoolean;
		static const FName PinCategoryCat;
		static const FName PinCategoryFloat;
		static const FName PinCategoryInt32;
		static const FName PinCategoryObject;
		static const FName PinCategoryString;
		static const FName PinCategoryTime;
		static const FName PinCategoryTimeArray;
		static const FName PinCategoryTrigger;
		static const FName PinCategoryWaveTable;

		// Category of a pin whose vertex has no data type. No data type registers this category, so no pin with a data type shares its
		// color.
		static const FName PinCategoryUnset;

		// Returns whether the given name is an internally-managed MetaSound pin category
		static bool IsInternalMetaSoundPinCategory(FName InPinCategoryName);

	private:
		void RegisterCorePinTypes();

		/** Map from pin category to widget creation delegate */
		TMap<FName, FOnCreateMetaSoundPinWidget> CategoryToWidgetDelegateMap;

		/** Map from data type name to widget creation delegate (higher priority than category) */
		TMap<FName, FOnCreateMetaSoundPinWidget> DataTypeToWidgetDelegateMap;

		struct FPinConfiguration
		{
			FEdGraphPinType PinType;
			TOptional<FLinearColor> PinColor;
			const FSlateBrush* PinConnectedIcon = nullptr;
			const FSlateBrush* PinDisconnectedIcon = nullptr;
		};
		TMap<FName, FPinConfiguration> PinTypes;

		/** Cached custom pin category colors for O(1) lookup in GetPinColor */
		TMap<FName, FLinearColor> CustomCategoryColors;
	};
} // namespace Metasound::Editor
