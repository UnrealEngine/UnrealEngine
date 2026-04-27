// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WorkflowOrientedApp/WorkflowCentricApplication.h"

class IPersonaToolkit;
class UAbstractSkeletonLabelBinding;

namespace UE::UAF::Editor
{
	class SLabelSkeletonTree;
	class SLabelBinding;

	class FLabelBindingEditor : public FWorkflowCentricApplication
	{
	public:
		void InitEditor(const TArray<UObject*>& InObjects, const TSharedPtr<IToolkitHost> InToolkitHost);

		// Begin FWorkflowCentricApplication
		virtual void RegisterTabSpawners(const TSharedRef<class FTabManager>& TabManager) override;
		virtual void UnregisterTabSpawners(const TSharedRef<class FTabManager>& TabManager) override;
		virtual void CreateEditorModeManager() override;
		virtual FText GetToolkitToolTipText() const override;
		virtual FName GetToolkitFName() const override;
		virtual FText GetBaseToolkitName() const override;
		virtual FString GetWorldCentricTabPrefix() const override;
		virtual FLinearColor GetWorldCentricTabColorScale() const override { return {}; }
		// End FWorkflowCentricApplication

	private:
		void ExtendToolbar();

		TObjectPtr<UAbstractSkeletonLabelBinding> LabelBinding;

		TSharedPtr<IPersonaToolkit> PersonaToolkit;

		TSharedPtr<SLabelSkeletonTree> LabelSkeletonTreeWidget;
		
		TSharedPtr<SLabelBinding> LabelBindingWidget;
	};

}
