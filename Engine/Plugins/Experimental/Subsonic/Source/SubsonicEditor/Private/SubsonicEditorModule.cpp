// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SubsonicEventCollectionViews.h"
#include "SubsonicGeneratorSourceContextCustomization.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicParameterStore.h"
#include "SubsonicParameterStoreCustomization.h"
#include "SubsonicSlateStyle.h"


#define LOCTEXT_NAMESPACE "SubsonicEditor"

namespace UE::Subsonic::Editor
{
	class FModule : public IModuleInterface
	{
		struct ICollectionViewEntryBase { virtual ~ICollectionViewEntryBase() = default; };
		using FViewEntryPtr = TUniquePtr<ICollectionViewEntryBase>;

		template <typename TViewClass, typename TCustomizationClass>
		class FCollectionViewEntry : public ICollectionViewEntryBase
		{
			FName ClassName;

			FCollectionViewEntry(FPropertyEditorModule& PropertyModule)
			{
				UClass* ViewClass = TViewClass::StaticClass();
				check(ViewClass);
				ClassName = ViewClass->GetFName();
				PropertyModule.RegisterCustomClassLayout(
					ClassName,
					FOnGetDetailCustomizationInstance::CreateLambda([]() { return MakeShared<TCustomizationClass>(); }));
			}

		public:
			~FCollectionViewEntry()
			{
				if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
				{
					PropertyModule->UnregisterCustomClassLayout(ClassName);
				}
			}

			static FViewEntryPtr Register(FPropertyEditorModule& PropertyModule)
			{
				return FViewEntryPtr(new FCollectionViewEntry<TViewClass, TCustomizationClass>(PropertyModule));
			}
		};

		TArray<FViewEntryPtr> CollectionViewEntries;

	public:
		virtual void StartupModule() override
		{
			FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

			// Register Custom Collection Class Views
			CollectionViewEntries.Add(FCollectionViewEntry<USubsonicEventTreeDetailsView, FEventTreeSelectionDetailCustomization>::Register(PropertyModule));
			CollectionViewEntries.Add(FCollectionViewEntry<USubsonicCollectionParametersView, FCollectionParametersDetailCustomization>::Register(PropertyModule));

			// Register Property Type Customizations
			PropertyModule.RegisterCustomPropertyTypeLayout(
				FSubsonicParameterStore::StaticStruct()->GetFName(),
				FOnGetPropertyTypeCustomizationInstance::CreateStatic(
					&FSubsonicParameterStoreCustomization::MakeInstance));

			PropertyModule.RegisterCustomPropertyTypeLayout(
				FGeneratorSourceContext::StaticStruct()->GetFName(),
				FOnGetPropertyTypeCustomizationInstance::CreateStatic(
					&FGeneratorSourceContextCustomization::MakeInstance));

			StyleSet = MakeShared<FSlateStyle>();
		}

		virtual void ShutdownModule() override
		{
			if (FModuleManager::Get().IsModuleLoaded("PropertyEditor") && UObjectInitialized() && !IsEngineExitRequested())
			{
				FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
				PropertyModule.UnregisterCustomPropertyTypeLayout(
					FSubsonicParameterStore::StaticStruct()->GetFName());
				PropertyModule.UnregisterCustomPropertyTypeLayout(
					FGeneratorSourceContext::StaticStruct()->GetFName());
			}

			CollectionViewEntries.Reset();
			StyleSet.Reset();
		}

		TSharedPtr<FSlateStyleSet> StyleSet;
	};
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(UE::Subsonic::Editor::FModule, SubsonicEditor);
