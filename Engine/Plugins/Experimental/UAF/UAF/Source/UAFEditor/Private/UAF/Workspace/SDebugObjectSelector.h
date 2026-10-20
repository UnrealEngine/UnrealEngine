// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"
#include "UAF/Workspace/IDebugObjectSelector.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::UAF::Editor
{

	class SDebugObjectSelector : public SCompoundWidget, public IDebugObjectSelector
	{
	public:
		DECLARE_DELEGATE_OneParam(FGetDebugObjects, TArray<FDebugObjectIdentifier>&)
		
		SLATE_BEGIN_ARGS(SDebugObjectSelector)
		{}
			SLATE_EVENT(FGetDebugObjects, GetDebugObjects)
		SLATE_END_ARGS()
    
		void Construct(const FArguments& InArgs);

		// IDebugObjectSelector
    	virtual FDebugObjectIdentifier GetDebugObject() const override;
		virtual void SetDebugObject(const FDebugObjectIdentifier& InDebugObject) override;
		virtual FDelegateHandle RegisterOnDebugObjectChanged(FOnDebugObjectChanged::FDelegate InDelegate) override;
		virtual bool UnregisterOnDebugObjectChanged(const FDelegateHandle InHandle) override;
    		
	private:
		TSharedRef<SWidget> ComboBox_OnGenerateWidget(TSharedPtr<FDebugObjectIdentifier> InItem);
		void ComboBox_OnSelectionChanged(TSharedPtr<FDebugObjectIdentifier> NewSelection, ESelectInfo::Type SelectInfo);
		void ComboBox_OnComboBoxOpening();
		
		void RegenerateDebugObjects();

		FOnDebugObjectChanged OnDebugObjectChangedDelegate;
		FGetDebugObjects GetDebugObjectsDelegate;
		
		TArray<TSharedPtr<FDebugObjectIdentifier>> DebugObjects;
		TSharedPtr<FDebugObjectIdentifier> Selected;

		// Sentinel option listed first in the combo that clears the selection when picked
		TSharedPtr<FDebugObjectIdentifier> ClearDebugObjectItem;
	};
}