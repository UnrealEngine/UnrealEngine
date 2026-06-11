// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "IDetailCustomization.h"
#include "PropertyInterfaceBlueprint.h"

struct FStructVariableDescription;
class FPropertyInterfaceEditor;

namespace UE::PropertyInterface::Private
{

class FPropertyInterfaceDetails : public IDetailCustomization, FSelfRegisteringEditorUndoClient//TODOYO, FStructureEditorUtils::INotifyOnStructChanged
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

	/** FStructureEditorUtils::INotifyOnStructChanged */
//TODOYO	virtual void PreChange(const class UUserDefinedStruct* Struct, FStructureEditorUtils::EStructureEditorChangeInfo Info) override {}
//TODOYO	virtual void PostChange(const class UUserDefinedStruct* Struct, FStructureEditorUtils::EStructureEditorChangeInfo Info) override;

private:
	TWeakObjectPtr<UPropertyInterfaceBlueprint> PropertyInterface;
	TSharedPtr<class FPropertyInterfaceLayout> Layout;
	TWeakPtr<FPropertyInterfaceEditor> Editor;
};

}