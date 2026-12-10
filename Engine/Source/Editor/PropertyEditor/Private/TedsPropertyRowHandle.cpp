// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsPropertyRowHandle.h"

#include "Containers/Ticker.h"
#include "Delegates/IDelegateInstance.h"
#include "IPropertyUtilities.h"
#include "ObjectPropertyNode.h"
#include "PropertyEditorHelpers.h"
#include "PropertyNode.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace UE::Editor::PropertyEditor::Private
{
	// Minimal IPropertyUtilities so FPropertyHandleBase::CreatePropertyValueWidget and anything else that
	// unconditionally does GetPropertyUtilities().ToSharedRef()) doesn't crash on a null
	class FTedsPropertyRowHandleUtilities : public IPropertyUtilities
	{
	public:
		explicit FTedsPropertyRowHandleUtilities(TSharedPtr<FSimpleDelegate> InOnRequestRefresh)
			: OnRequestRefresh(MoveTemp(InOnRequestRefresh))
		{
		}

		virtual ~FTedsPropertyRowHandleUtilities() override
		{
			if (ObjectPropertyChangedHandle.IsValid())
			{
				FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ObjectPropertyChangedHandle);
			}
		}

		virtual FNotifyHook* GetNotifyHook() const override { return nullptr; }
		virtual bool AreFavoritesEnabled() const override { return false; }
		virtual void ToggleFavorite(const TSharedRef<FPropertyEditor>& PropertyEditor) const override {}
		virtual void CreateColorPickerWindow(const TSharedRef<FPropertyEditor>& PropertyEditor, bool bUseAlpha) const override {}
		virtual void EnqueueDeferredAction(FSimpleDelegate DeferredAction) override
		{
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([DeferredAction](float) { DeferredAction.ExecuteIfBound(); return false; }), 0.0f);
		}
		virtual bool IsPropertyEditingEnabled() const override { return true; }
		virtual void ForceRefresh() override { if (OnRequestRefresh) { OnRequestRefresh->ExecuteIfBound(); } }
		virtual void RequestRefresh() override { if (OnRequestRefresh) { OnRequestRefresh->ExecuteIfBound(); } }
		virtual void RequestForceRefresh() override { if (OnRequestRefresh) { OnRequestRefresh->ExecuteIfBound(); } }
		virtual TSharedPtr<FAssetThumbnailPool> GetThumbnailPool() const override { return nullptr; }
		virtual void NotifyStartedChangingProperties(const FPropertyChangedEvent& PropertyChangedEvent) override {}
		virtual void NotifyFinishedChangingProperties(const FPropertyChangedEvent& PropertyChangedEvent) override
		{
			if (OnRequestRefresh && OnRequestRefresh->IsBound())
			{
				TSharedPtr<FSimpleDelegate> Callback = OnRequestRefresh;
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Callback](float) { Callback->ExecuteIfBound(); return false; }), 0.0f);
			}
		}
		virtual bool HasClassDefaultObject() const override { return false; }
		virtual const TArray<TWeakObjectPtr<UObject>>& GetSelectedObjects() const override
		{
			static TArray<TWeakObjectPtr<UObject>> Empty;
			return Empty;
		}
		virtual bool DontUpdateValueWhileEditing() const override { return false; }
		virtual const TArray<TSharedRef<IClassViewerFilter>>& GetClassViewerFilters() const override
		{
			static TArray<TSharedRef<IClassViewerFilter>> Empty;
			return Empty;
		}

		// Watches FCoreUObjectDelegates::OnObjectPropertyChanged for edits made through other editor UI
		FDelegateHandle ObjectPropertyChangedHandle;

	private:
		TSharedPtr<FSimpleDelegate> OnRequestRefresh;
	};
}

UE::Editor::DataStorage::RowHandle UE::Editor::PropertyEditor::FTedsPropertyNode::GetRowHandle() const
{
	return LeafNode ? LeafNode->GetRowHandle() : UE::Editor::DataStorage::InvalidRowHandle;
}

UE::Editor::PropertyEditor::FTedsPropertyNode UE::Editor::PropertyEditor::BuildTedsPropertyNode(UObject* Object, 
	TConstArrayView<FName> PropertyPath, const FSimpleDelegate& OnRequestRefresh)
{
	FTedsPropertyNode Result;
	if (Object && !PropertyPath.IsEmpty())
	{
		const TSharedRef<FObjectPropertyNode> RootObjectNode = MakeShared<FObjectPropertyNode>();
		RootObjectNode->AddObject(Object);

		FPropertyNodeInitParams RootParams;
		RootParams.bCreateCategoryNodes = false;
		RootParams.bAllowChildren = false;
		RootObjectNode->InitNode(RootParams);

		TSharedPtr<FPropertyNode> ValueNode = RootObjectNode->GenerateSingleChild(PropertyPath[0]);
		for (int32 Index = 1; ValueNode && Index < PropertyPath.Num(); ++Index)
		{
			ValueNode->RebuildChildren();
			ValueNode = ValueNode->FindChildPropertyNode(PropertyPath[Index]);
		}

		if (ValueNode)
		{
			ValueNode->RebuildChildren();

			Result.RootNode = RootObjectNode;
			Result.LeafNode = ValueNode;
			if (OnRequestRefresh.IsBound())
			{
				Result.OnRequestRefresh = MakeShared<FSimpleDelegate>(OnRequestRefresh);
			}

			const TSharedRef<Private::FTedsPropertyRowHandleUtilities> Utilities = 
				MakeShared<Private::FTedsPropertyRowHandleUtilities>(Result.OnRequestRefresh);
			Result.Handle = PropertyEditorHelpers::GetPropertyHandle(ValueNode.ToSharedRef(), /*NotifyHook*/ nullptr, Utilities);
			Result.Utilities = Utilities;

			if (Result.OnRequestRefresh)
			{
				Utilities->ObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddLambda(
					[WeakObject = TWeakObjectPtr<UObject>(Object), RefreshDelegate = Result.OnRequestRefresh](UObject* ChangedObject, FPropertyChangedEvent&)
					{
						if (WeakObject.Get() == ChangedObject)
						{
							FTSTicker::GetCoreTicker().AddTicker(
								FTickerDelegate::CreateLambda([RefreshDelegate](float) { RefreshDelegate->ExecuteIfBound(); return false; }), 0.0f);
						}
					});
			}
		}
	}
	return Result;
}
