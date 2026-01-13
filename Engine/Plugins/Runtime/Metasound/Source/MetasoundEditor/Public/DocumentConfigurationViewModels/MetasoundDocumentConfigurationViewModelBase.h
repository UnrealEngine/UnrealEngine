// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Blueprint/UserWidget.h"
#include "Delegates/IDelegateInstance.h"
#include "DocumentConfigurations/MetasoundFrontendDocumentConfiguration.h"
#include "MetasoundBuilderBase.h"
#include "MetasoundFrontendDocumentModifyDelegates.h"
#include "MVVMViewModelBase.h"
#include "StructUtils/StructView.h"
#include "UObject/Class.h"

#include "MetasoundDocumentConfigurationViewModelBase.generated.h"

// Forward Declarations
class UUserWidget;

#define UE_API METASOUNDEDITOR_API


UCLASS(MinimalAPI, Blueprintable, Abstract, DisplayName = "MetaSound Configuration ViewModel Base")
class UMetaSoundDocumentConfigurationViewModelBase : public UMVVMViewModelBase
{
	GENERATED_BODY()

public:
	// Constructs a view model
	static void ConstructWidgetViewModel(
		UUserWidget* UserWidget,
		UMetaSoundBuilderBase& InBuilder,
		TConstStructView<FMetaSoundFrontendDocumentConfiguration> Config,
		TSubclassOf<UMetaSoundDocumentConfigurationViewModelBase> VMClass);

	UE_API virtual bool IsSupportedConfiguration(const UScriptStruct& InStruct) const;

protected:
	template <typename ConfigType>
	const ConfigType* GetConstConfiguration() const
	{
		if (Builder)
		{
			return Builder->GetConstBuilder().GetConstDocumentConfigurationAs<ConfigType>();
		}
		return nullptr;
	}

	// Enables responding to the builder reloading or the model view requiring a full
	// resynchronization of configuration properties to view (i.e. when user transactions
	// are applied that require a full resync of the view such as undo, redo, etc.)
	UE_API virtual void Reload();

	UPROPERTY(Transient)
	TObjectPtr<UMetaSoundBuilderBase> Builder;

private:
	void Initialize(UMetaSoundBuilderBase* InBuilder);

	class FBuilderListener : public Metasound::Frontend::IDocumentBuilderTransactionListener
	{
		TWeakObjectPtr<UMetaSoundDocumentConfigurationViewModelBase> Parent;

	public:
		FBuilderListener() = default;
		FBuilderListener(UMetaSoundDocumentConfigurationViewModelBase* InParent)
			: Parent(InParent)
		{
		}

		virtual ~FBuilderListener() = default;

	private:
		virtual void OnBuilderReloaded(Metasound::Frontend::FDocumentModifyDelegates& OutDelegates) override;
		void OnConfigChanged(const Metasound::Frontend::FDocumentConfigChangedArgs& Args);

		FDelegateHandle ConfigChangeDelegateHandle;
	};
	TSharedPtr<FBuilderListener> BuilderListener;
};
#undef UE_API