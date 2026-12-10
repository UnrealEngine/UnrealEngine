// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "UObject/Object.h"

#include "NNEEditorModelDataEditorToolkit.generated.h"


class UNNEModelData;

UCLASS(MinimalAPI)
class UNNEEditorEmptySelection : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY()
	TArray<int> ModelIndices;
};

namespace UE::NNEEditor::Private
{
	template<class ElementT>
	class FMultiCheckBoxBase
	{
	public:
		static constexpr int AllCheckBoxIndex = -1;

		FMultiCheckBoxBase(const TArray<UNNEModelData*>& InModels, TConstArrayView<ElementT> InAllElements)
			: Models{ InModels }, AllElements{ InAllElements }, EmptySelection{ NewObject<UNNEEditorEmptySelection>() }
		{
			EmptySelection->SetFlags(RF_Transient | RF_Transactional);
		}
		virtual ~FMultiCheckBoxBase() = default;

		EVisibility GetEmptyErrorMessageVisibility() const;
		ECheckBoxState GetCheckBoxState(const int ButtonIndex) const;
		void SetCheckBoxState(const ECheckBoxState NewState, const int ButtonIndex);

		virtual ElementT GetCurrentElement(int ButtonIndex) const;
		virtual FString GetTransactionDescription(int ButtonIndex, bool bButtonSelected) const = 0;
		virtual TConstArrayView<ElementT> GetSelectedElements(UNNEModelData* Model) const = 0;
		virtual void SetSelectedElements(UNNEModelData* Model, TConstArrayView<ElementT> Elements) const = 0;
	protected:
		TArray<UNNEModelData*> Models;
		TArray<ElementT> AllElements;
		TStrongObjectPtr<UNNEEditorEmptySelection> EmptySelection;
	};

	class FMultiCheckBoxRuntimes : public FMultiCheckBoxBase<FString>
	{
	public:
		using FMultiCheckBoxBase::FMultiCheckBoxBase;
		virtual FString GetTransactionDescription(int ButtonIndex, bool bButtonSelected) const override;
		virtual TConstArrayView<FString> GetSelectedElements(UNNEModelData* Model) const override;
		virtual void SetSelectedElements(UNNEModelData* Model, TConstArrayView<FString> Elements) const override;
	};

	class FMultiCheckBoxPlatforms : public FMultiCheckBoxBase<FGuid>
	{
	public:
		FMultiCheckBoxPlatforms(const TArray<UNNEModelData*>& InModels, TConstArrayView<FGuid> InAllElements, FString InRuntimeName)
			: FMultiCheckBoxBase(InModels, InAllElements), RuntimeName{ MoveTemp(InRuntimeName) }
		{}

		virtual FString GetTransactionDescription(int ButtonIndex, bool bButtonSelected) const override;
		virtual TConstArrayView<FGuid> GetSelectedElements(UNNEModelData* Model) const override;
		virtual void SetSelectedElements(UNNEModelData* Model, TConstArrayView<FGuid> Elements) const override;

	protected:
		FString RuntimeName;
	};

	class FModelDataEditorToolkit : public FAssetEditorToolkit
	{
	public:
		void InitEditor(const TArray<UNNEModelData*>& InModels);

		// FAssetEditorToolkit interface
		virtual void RegisterTabSpawners(const TSharedRef<class FTabManager>& TabManager) override;
		virtual void UnregisterTabSpawners(const TSharedRef<class FTabManager>& TabManager) override;
		virtual FName GetToolkitFName() const override { return FName("NNEModelDataEditor"); }
		virtual FText GetBaseToolkitName() const override { return INVTEXT("NNE Model Data Editor"); }
		virtual FText GetToolkitName() const override;
		virtual FText GetToolkitToolTipText() const override;
		virtual FString GetWorldCentricTabPrefix() const override { return TEXT("NNE Model Data Editor "); }
		virtual FLinearColor GetWorldCentricTabColorScale() const override { return {}; }
		virtual void OnClose() override;
		// End of FAssetEditorToolkit interface

	private:

		struct FSettingsIndex
		{
			const FString RuntimeName;
			const int32 ModelIndex;
			UObject* Settings;
		};

		struct FRuntimeArea
		{
			const FString Name;
			const TSharedRef<SVerticalBox> TargetPlatformsView;
			const TSharedRef<IDetailsView> DetailsView;
			bool IsVisible;
			FText ErrorMessage;
		};

		TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs&);
		void ReloadSettings();
		void ClearSettings();
		void OnRuntimePropertyChanged(const FPropertyChangedEvent& Property) const;
		EVisibility GetDetailsVisibility(const int RuntimeIndex) const;
		FText GetAreaErrorMessageText(const int RuntimeIndex) const;

		TArray<UNNEModelData*> Models;
		TArray<FRuntimeArea> Runtimes;
		TMap<uint32, const FSettingsIndex> SettingsIDToIndex;
		TSharedPtr<FMultiCheckBoxRuntimes> RuntimeCheckBoxes;
		TArray<TSharedPtr<FMultiCheckBoxPlatforms>> PlatformCheckBoxes;
		FDelegateHandle PostUndoRedoHandle;
	};
} // UE::NNEEditor::Private
