// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletalMeshEditorUtils.h"

#include "ContextObjectStore.h"
#include "EditorModeManager.h"
#include "InteractiveToolsContext.h"
#include "ISkeletonEditorModule.h"
#include "SkeletalMeshModelingToolsEditorMode.h"
#include "SkeletonModifier.h"
#include "SReferenceSkeletonTree.h"
#include "Widgets/Docking/SDockTab.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SkeletalMeshEditorUtils)

bool UE::SkeletalMeshEditorUtils::RegisterEditorContextObject(UInteractiveToolsContext* ToolsContext)
{
	if (ensure(ToolsContext))
	{
		const USkeletalMeshEditorContextObject* Found = ToolsContext->ContextObjectStore->FindContext<USkeletalMeshEditorContextObject>();
		if (Found)
		{
			return true;
		}
		
		USkeletalMeshEditorContextObject* ContextObject = NewObject<USkeletalMeshEditorContextObject>(ToolsContext->ToolManager);
		if (ensure(ContextObject))
		{
			ContextObject->Register(ToolsContext->ToolManager);
			return true;
		}
	}
	return false;
}

bool UE::SkeletalMeshEditorUtils::UnregisterEditorContextObject(UInteractiveToolsContext* ToolsContext)
{
	if (ensure(ToolsContext))
	{
		USkeletalMeshEditorContextObject* Found = ToolsContext->ContextObjectStore->FindContext<USkeletalMeshEditorContextObject>();
		if (Found != nullptr)
		{
			Found->Unregister(ToolsContext->ToolManager);
			ToolsContext->ContextObjectStore->RemoveContextObject(Found);
		}
		return true;
	}
	return false;
}

USkeletalMeshEditorContextObject* UE::SkeletalMeshEditorUtils::GetEditorContextObject(UInteractiveToolsContext* ToolsContext)
{
	return ToolsContext->ContextObjectStore->FindContext<USkeletalMeshEditorContextObject>();
}

void USkeletalMeshEditorContextObject::Register(UInteractiveToolManager* InToolManager)
{
	if (ensure(!bRegistered) == false)
	{
		return;
	}

	InToolManager->GetContextObjectStore()->AddContextObject(this);
	bRegistered = true;
}

void USkeletalMeshEditorContextObject::Unregister(UInteractiveToolManager* InToolManager)
{
	ensure(bRegistered);
	
	InToolManager->GetContextObjectStore()->RemoveContextObject(this);

	EditorBindings.Reset();
	TreeBindings.Reset();
	
	bRegistered = false;
}

void USkeletalMeshEditorContextObject::Init(USkeletalMeshModelingToolsEditorMode* InEditorMode)
{
	EditorMode = InEditorMode;
	
	EditorBindings.Reset();
	TreeBindings.Reset();
}

EMeshLODIdentifier USkeletalMeshEditorContextObject::GetEditingLOD()
{
	return EditorMode->GetEditingLOD();
}

void USkeletalMeshEditorContextObject::HideSkeleton()
{
	EditorMode->HideSkeletonForTool();
}

void USkeletalMeshEditorContextObject::ShowSkeleton()
{
	EditorMode->ShowSkeletonForTool();
}

void USkeletalMeshEditorContextObject::ToggleBoneManipulation(bool bEnable)
{
	EditorMode->ToggleBoneManipulation(bEnable);
}

const TArray<FTransform>& USkeletalMeshEditorContextObject::GetComponentSpaceBoneTransforms(UToolTarget* InToolTarget)
{
	return EditorMode->GetComponentSpaceBoneTransforms();
}




void USkeletalMeshEditorContextObject::BindTo(ISkeletalMeshEditingInterface* InEditingInterface)
{
	if (!InEditingInterface)
	{
		return;
	}
	
	BindEditor(InEditingInterface);
	BindRefSkeletonTree(InEditingInterface);
}

void USkeletalMeshEditorContextObject::UnbindFrom(ISkeletalMeshEditingInterface* InEditingInterface)
{
	if (!InEditingInterface)
	{
		return;
	}

	UnbindEditor(InEditingInterface);
	UnbindRefSkeletonTree(InEditingInterface);
}

TPair<FDelegateHandle, FDelegateHandle> USkeletalMeshEditorContextObject::BindInterfaceTo(
	ISkeletalMeshEditingInterface* InInterface,
	ISkeletalMeshNotifier& InOtherNotifier)
{
	// connect external interface to tool (ie skeletal mesh editor -> tool)
	FDelegateHandle ToToolNotifierHandle = InOtherNotifier.Delegate().AddLambda(
	[InInterface](const TArray<FName>& BoneNames, const ESkeletalMeshNotifyType InNotifyType)
	{
		InInterface->GetNotifier().HandleNotification(BoneNames, InNotifyType);
	});

	// connect tool to external interface (ie tool -> skeletal mesh editor)
	FDelegateHandle FromToolNotifierHandle = InInterface->GetNotifier().Delegate().AddLambda(
		[&InOtherNotifier](const TArray<FName>& BoneNames, const ESkeletalMeshNotifyType InNotifyType)
	{
		InOtherNotifier.HandleNotification(BoneNames, InNotifyType);
	});

	return {ToToolNotifierHandle, FromToolNotifierHandle};
}

void USkeletalMeshEditorContextObject::UnbindInterfaceFrom(
	ISkeletalMeshEditingInterface* InInterface,
	ISkeletalMeshNotifier& InOtherNotifier,
	const FBindData& InOutBindData)
{
	if (InOutBindData.ToToolNotifierHandle.IsValid())
	{
		InOtherNotifier.Delegate().Remove(InOutBindData.ToToolNotifierHandle);
	}

	if (InOutBindData.FromToolNotifierHandle.IsValid())
	{
		InInterface->GetNotifier().Delegate().Remove(InOutBindData.FromToolNotifierHandle);
	}
}

void USkeletalMeshEditorContextObject::BindEditor(ISkeletalMeshEditingInterface* InEditingInterface)
{
	if (!InEditingInterface || !EditorMode.IsValid())
	{
		return;
	}
	
	if (EditorBindings.Contains(InEditingInterface))
	{
		return;
	}

	TSharedPtr<ISkeletalMeshEditorBinding> Binding = EditorMode.Pin()->GetEditorBinding();
	if (!Binding.IsValid())
	{
		return;
	}

	InEditingInterface->BindTo(Binding);

	FBindData BindData;
	Tie(BindData.ToToolNotifierHandle, BindData.FromToolNotifierHandle) = BindInterfaceTo(InEditingInterface, Binding->GetNotifier());
	EditorBindings.Emplace(InEditingInterface, BindData);

	InEditingInterface->GetNotifier().HandleNotification(Binding->GetSelectedBones(), ESkeletalMeshNotifyType::BonesSelected);
}

void USkeletalMeshEditorContextObject::UnbindEditor(ISkeletalMeshEditingInterface* InEditingInterface)
{
	if (const FBindData* BindData = EditorBindings.Find(InEditingInterface))
	{
		if (BindData->FromToolNotifierHandle.IsValid())
		{
			InEditingInterface->Unbind();
		}

		if (EditorMode.IsValid())
		{
			const TSharedPtr<ISkeletalMeshEditorBinding> Binding = EditorMode.Pin()->GetEditorBinding();
			UnbindInterfaceFrom(InEditingInterface, Binding->GetNotifier(), *BindData);
		}
	
		EditorBindings.Remove(InEditingInterface);
	}
}

void USkeletalMeshEditorContextObject::BindRefSkeletonTree(ISkeletalMeshEditingInterface* InEditingInterface)
{
	if (!InEditingInterface || !EditorMode.IsValid())
	{
		return;
	}
	
	const TWeakObjectPtr<USkeletonModifier> Modifier = InEditingInterface->GetModifier();
	if (!Modifier.IsValid())
	{
		return;
	}
	
	const TSharedPtr<FTabManager> TabManager = EditorMode->GetAssociatedTabManager();
	TSharedPtr<SDockTab> SkeletonTab = TabManager->FindExistingLiveTab(GetSkeletonTreeTabId());
	if (SkeletonTab.IsValid())
	{
		DefaultSkeletonWidget = SkeletonTab->GetContent();
	}
	else
	{
		SkeletonTab = TabManager->TryInvokeTab(GetSkeletonTreeTabId());
	}

	check(SkeletonTab.IsValid());

	SAssignNew(RefSkeletonWidget, SBorder)
		.Padding(4.f)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
	[
		SAssignNew(RefSkeletonTree, SReferenceSkeletonTree)
			.Modifier(Modifier)
	];

	// switch between SSkeletonTree and SReferenceSkeletonTree
	SkeletonTab->SetContent(RefSkeletonWidget.ToSharedRef());

	FBindData BindData;
	Tie(BindData.ToToolNotifierHandle, BindData.FromToolNotifierHandle) = BindInterfaceTo(InEditingInterface, RefSkeletonTree->GetNotifier());
	TreeBindings.Emplace(InEditingInterface, BindData);

	// unbind notifications on the initial SSkeletonTree to avoid useless notifications
	if(const TSharedPtr<ISkeletalMeshEditorBinding> Binding = EditorMode->GetEditorBinding())
	{
		const TArray<FName> SelectedBones = Binding->GetSelectedBones();
		
		if (const FBindData* EditorBindData = EditorBindings.Find(InEditingInterface))
		{
			UnbindInterfaceFrom(InEditingInterface, Binding->GetNotifier(), *EditorBindData);
			Binding->GetNotifier().HandleNotification({}, ESkeletalMeshNotifyType::BonesSelected);
		}

		RefSkeletonTree->GetNotifier().HandleNotification(SelectedBones, ESkeletalMeshNotifyType::BonesSelected);
	}
}

void USkeletalMeshEditorContextObject::UnbindRefSkeletonTree(ISkeletalMeshEditingInterface* InEditingInterface)
{
	if (const FBindData* BindData = TreeBindings.Find(InEditingInterface))
	{
		TArray<FName> SelectedBones;
		if (RefSkeletonTree.IsValid())
		{
			RefSkeletonTree->GetSelectedBoneNames(SelectedBones);
			UnbindInterfaceFrom(InEditingInterface, RefSkeletonTree->GetNotifier(), *BindData);
		}

		if (EditorMode.IsValid())
		{
			const TSharedPtr<FTabManager> TabManager = EditorMode->GetAssociatedTabManager();
			if (TabManager.IsValid())
			{
				const TSharedPtr<SDockTab> SkeletonTab = TabManager->FindExistingLiveTab(GetSkeletonTreeTabId());
				if (SkeletonTab.IsValid())
				{
					if (SkeletonTab->GetContent() == RefSkeletonWidget)
					{
						SkeletonTab->SetContent(DefaultSkeletonWidget.IsValid() ? DefaultSkeletonWidget.ToSharedRef() : SNullWidget::NullWidget);
					}
				}	
			}

			// update the SSkeletonTree with the new RefSkeleton and set current selection 
			if (const TSharedPtr<ISkeletalMeshEditorBinding> Binding = EditorMode->GetEditorBinding())
			{
				ISkeletalMeshNotifier& Notifier = Binding->GetNotifier();
				Notifier.HandleNotification(SelectedBones, ESkeletalMeshNotifyType::HierarchyChanged);
				Notifier.HandleNotification(SelectedBones, ESkeletalMeshNotifyType::BonesSelected);
			}
		}
		
		RefSkeletonTree.Reset();
		RefSkeletonWidget.Reset();
		
		TreeBindings.Remove(InEditingInterface);
	}
}

const FName& USkeletalMeshEditorContextObject::GetSkeletonTreeTabId()
{
	static const FName SkeletonTreeId(TEXT("SkeletonTreeView"));
	return SkeletonTreeId;
}

TSharedPtr<ISkeletalMeshEditorBinding> USkeletalMeshEditorContextObject::GetBinding() const
{
	return EditorMode.IsValid() ? EditorMode->GetEditorBinding() : nullptr;
}
