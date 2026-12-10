// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "IDetailCustomization.h"
#include "PropertyInterfaceBlueprint.h"

struct FStructVariableDescription;
class FPropertyInterfaceEditor;

namespace UE::PropertyInterface::Private
{

class FPropertyInterfaceDetails : public IDetailCustomization, FSelfRegisteringEditorUndoClient
{
public:
	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<IDetailCustomization> MakeInstance(TWeakPtr<FPropertyInterfaceEditor> InPropertyInterfaceEditor);

	FPropertyInterfaceDetails(TWeakPtr<FPropertyInterfaceEditor> InPropertyInterfaceEditor);

	~FPropertyInterfaceDetails();

	UPropertyInterfaceBlueprint* GetPropertyInterface()
	{
		return PropertyInterface.Get();
	}

	struct FStructVariableDescription* FindStructureFieldByGuid(FGuid Guid);

	const TWeakPtr<FPropertyInterfaceEditor>& GetEditor() const
	{
		return Editor;
	}

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(class IDetailLayoutBuilder& DetailLayout) override;

	//~ FEditorUndoClient
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;

private:
	void OnBlueprintChanged(UBlueprint* InBlueprint);
	void RegenerateLayout();

	TWeakObjectPtr<UPropertyInterfaceBlueprint> PropertyInterface;
	TSharedPtr<class FPropertyInterfaceLayout> Layout;
	TWeakPtr<FPropertyInterfaceEditor> Editor;
	FDelegateHandle BlueprintChangedHandle;
	bool bRegenerateLayoutPending = false;
};

}