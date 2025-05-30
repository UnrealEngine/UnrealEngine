// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/DebugSkelMeshComponent.h"
#include "SkeletalMesh/SkeletalMeshEditionInterface.h"

#include "UObject/Object.h"
#include "UObject/WeakInterfacePtr.h"

#include "SkeletalMeshEditorUtils.generated.h"

#define UE_API SKELETALMESHMODELINGTOOLS_API

class UInteractiveToolsContext;
class UInteractiveToolManager;
class ISkeletalMeshEditor;
class USkeletalMeshEditorContextObject;
class SReferenceSkeletonTree;

namespace UE
{
	
namespace SkeletalMeshEditorUtils
{
	SKELETALMESHMODELINGTOOLS_API bool RegisterEditorContextObject(UInteractiveToolsContext* InToolsContext);
	SKELETALMESHMODELINGTOOLS_API bool UnregisterEditorContextObject(UInteractiveToolsContext* InToolsContext);

	SKELETALMESHMODELINGTOOLS_API USkeletalMeshEditorContextObject* GetEditorContextObject(UInteractiveToolsContext* InToolsContext);
}
	
}

/**
 * USkeletalMeshEditorContextObject
 */

UCLASS(MinimalAPI)
class USkeletalMeshEditorContextObject : public USkeletalMeshEditorContextObjectBase
{
	GENERATED_BODY()

public:
	UE_API void Register(UInteractiveToolManager* InToolManager);
	UE_API void Unregister(UInteractiveToolManager* InToolManager);

	UE_API void Init(const TWeakPtr<ISkeletalMeshEditor>& InEditor);

	UE_API virtual void HideSkeleton() override;
	UE_API virtual void ShowSkeleton() override;

	UE_API virtual void BindTo(ISkeletalMeshEditingInterface* InEditingInterface) override;
	UE_API virtual void UnbindFrom(ISkeletalMeshEditingInterface* InEditingInterface) override;
	
private:
	TWeakPtr<ISkeletalMeshEditor> Editor = nullptr;

	UPROPERTY()
	ESkeletonDrawMode SkeletonDrawMode = ESkeletonDrawMode::Default;

	UE_API TSharedPtr<ISkeletalMeshEditorBinding> GetBinding() const;

	struct FBindData
	{
		FDelegateHandle ToToolNotifierHandle;
		FDelegateHandle FromToolNotifierHandle;		
	};
	TMap< ISkeletalMeshEditingInterface*, FBindData > EditorBindings;
	TMap< ISkeletalMeshEditingInterface*, FBindData > TreeBindings;

	static UE_API TPair<FDelegateHandle, FDelegateHandle> BindInterfaceTo(
		ISkeletalMeshEditingInterface* InInterface,
		ISkeletalMeshNotifier& InOtherNotifier);
	
	static UE_API void UnbindInterfaceFrom(
		ISkeletalMeshEditingInterface* InInterface,
		ISkeletalMeshNotifier& InOtherNotifier,
		const FBindData& InOutBindData);

	UE_API void BindEditor(ISkeletalMeshEditingInterface* InEditingInterface);
	UE_API void UnbindEditor(ISkeletalMeshEditingInterface* InEditingInterface);

	UE_API void BindRefSkeletonTree(ISkeletalMeshEditingInterface* InEditingInterface);
	UE_API void UnbindRefSkeletonTree(ISkeletalMeshEditingInterface* InEditingInterface);

	static UE_API const FName& GetSkeletonTreeTabId();

	TSharedPtr<SWidget> RefSkeletonWidget;
	TSharedPtr<SReferenceSkeletonTree> RefSkeletonTree;
	TSharedPtr<SWidget> DefaultSkeletonWidget;
	
	bool bRegistered = false;
};

#undef UE_API
